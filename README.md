# neXt-Ray RT

Hardware ray tracing for **S.T.A.L.K.E.R. Anomaly / [G.A.M.M.A.](https://github.com/Grokitach/Stalker_GAMMA)**, built
into the DX12 renderer of the [neXt-Ray engine](https://github.com/Ozicom23/next-ray-engine). The raster frame of the
game (and of GAMMA's shader mods: Screen Space Shaders, Atmospherics) stays as it is; ray traced passes replace the
effects that screen-space and shadow-map techniques can't do well.

> **Version:** `rt-0.4.0`, based on neXt-Ray 0.2.2 ([changelog](CHANGELOG.md)). The game log and crash reports show it
> (`neXt-Ray RT 0.4.0 (based on neXt-Ray 0.2.2)`).
>
> **Status: work in progress.** No binary release yet. Expect visual issues and changing defaults. RT is on by default on GPUs with
> DXR 1.1 (`rt_enable 0` turns it off). Only the DX12 exe (`AnomalyDX12AVX.exe`) has it.

> [!WARNING]
> **Tested only with G.A.M.M.A. 0.9.5.** The RT passes read the G-buffer of GAMMA's shader mods (Screen Space Shaders
> and Atmospherics) and patch their `combine_1` / `hmodel.h` / sun shaders when they load. Plain S.T.A.L.K.E.R. Anomaly
> or other modpacks with different shaders are **not supported** in this state: with RT enabled expect wrong lighting,
> shader patch failures or errors.

## What is ray traced

All passes use DXR 1.1 inline ray queries in compute shaders (`cs_6_6`); no ray tracing pipeline objects.

| Effect | Command | Notes |
|---|---|---|
| Scene | `rt_trees`, `rt_grass`, `rt_dyn` | Level geometry, trees with SSS wind (BLAS refit), grass instances with wind shear, dynamic objects, GPU-skinned NPCs and mutants |
| Sun shadows | `rt_sun`, `rt_sun_soft` | 1 ray per pixel with the sun's cone, denoised by NVIDIA NRD SIGMA; the shadow cascades are not drawn |
| Local light shadows | `rt_lights` | Shadows of spot and point lights instead of their shadow maps, soft with history |
| Hands and weapon | `rt_hud_shadows` | The first-person models are in the RT scene for their own shadow rays only: hands and weapon shadow themselves from the sun and lamps. Screen Space Shaders' screen-space shadows step aside while RT shadows run |
| Ambient occlusion | `rt_ao` | Replaces SSS AO |
| Reflections | `rt_refl`, `rt_refl_water` | Glossy world/weapon reflections and water, replacing SSR |
| Indirect diffuse | `rt_gi`, `rt_gi_pixel` | One ray per pixel (half resolution with the NRD denoisers, render resolution under DLSS Ray Reconstruction) shaded from an NVIDIA SHaRC world-space radiance cache, denoised by NVIDIA NRD REBLUR. DDGI probes (two camera cascades) as fallback and for reflection hits. Misses read the visible sky; colour bleeding, bounce strength and contrast are adjustable |
| Foliage | `rt_foliage_trans` | Leaves and grass let part of the sun through (canopy shadows are not solid) |
| Fog and sun shafts | `rt_fog`, `rt_sun_vol`, `rt_fog_lights` | The weather's fog lit by the sun through a ray traced visibility grid, by the visible sky and by lamps, fires and the torch; own density from the weather's visibility |
| Direct light | `rt_restir_di`, `rt_emissive` | Lamps through a GPU light grid and ReSTIR DI; glowing surfaces act as area lights; lamps without shadow maps get RT shadows (`rt_lights_unshadowed`) |
| Materials | `rt_mat_classes`, `rt_mat_metal` | Roughness and metal per surface for reflections, GI and GAMMA highlights, approximated without new textures; F8 editor (`rt_mat_edit`) to adjust them per texture |
| Particles and rain | `rt_particles`, `rt_rain` | Smoke, particles and rain lit by the RT sun, sky, GI and lamps; RT rain exposure instead of the rain shadow map |
| Lighting studio | `rt_ls` | Colour grading (exposure, GAMMA/AgX/PBR Neutral, contrast, saturation, white balance); in-game panel on Numpad 9, presets per weather and hour |

**Denoising:** with DLSS as the upscaler, **DLSS Ray Reconstruction** (`rt_rr 1`) denoises and upscales the lit
frame in one pass: the RT passes hand it raw, independent per-pixel samples at the render resolution (as NVIDIA's
DLSS-RR integration guide requires) together with guide buffers from the G-buffer. Without RR (other upscalers or
`rt_rr 0`) the NVIDIA NRD denoisers and the passes' own filters run.

**Frame generation and latency (DX12, NVIDIA):** `r4_framegen dlss` turns on **NVIDIA DLSS Frame Generation**
through NVIDIA Streamline, up to 5 generated frames per rendered one on RTX 50 (`r4_dlssg_frames 1..5`, x2..x6) or
dynamic (`r4_dlssg_dynamic 1`). **NVIDIA Reflex** (`r4_reflex off/on/boost`, on by default) runs with it and on its own
without frame generation; `r__framelimit` then runs in Reflex's limiter. Both are in the game's video options. Turning
Streamline on or off (DLSS frame generation, Reflex off/on) takes a restart of the game. FSR and XeSS frame generation
are unchanged.

Useful commands: `rt_stats` (scene and GPU time of every pass to the log), `rt_debug_view <n>` (debug views),
`rt_reload_shaders` (recompile the RT shaders without restarting), `rt_gi_pixel_half 0/1`, `rt_gi_pixel_denoiser 0/1`.
All `rt_*` commands are listed in `src/Layers/xrRender/xrRender_console.cpp`.

**In-game settings:** with MCM (Mod Configuration Menu, part of G.A.M.M.A.) the main menu's MCM page has a
"Ray tracing (RT)" section with the main settings; hovering over a setting shows what it does, its default and its
console command (English and Russian). Changes apply at once and are saved in `user.ltx`.

Requirements: G.A.M.M.A. 0.9.5 (see the warning above), a GPU with DXR 1.1, Shader Model 6.6 and native 16-bit types, Windows 10/11. DLSS Ray Reconstruction, DLSS Frame Generation and Reflex need an NVIDIA RTX GPU (frame
generation: RTX 40/50 and Hardware-accelerated GPU scheduling). Developed and tested on an NVIDIA RTX 5060 (8 GB) only.

## Building

1. Clone with submodules: `git clone --recursive <this repo>` (NVIDIA NRD and SHaRC are submodules in `sdk/`).
2. Build NVIDIA NRD as a static library (CMake, Visual Studio 2022):
   ```
   cmake -S sdk/NRD -B _build/nrd -G "Visual Studio 17 2022" -A x64 -DNRD_STATIC_LIBRARY=ON -DNRD_NRI=OFF ^
         -DNRD_EMBEDS_DXIL_SHADERS=ON -DNRD_EMBEDS_SPIRV_SHADERS=OFF -DNRD_EMBEDS_DXBC_SHADERS=OFF ^
         -DNRD_NORMAL_ENCODING=2 -DNRD_ROUGHNESS_ENCODING=1 -DNRD_SUPPORTS_CHECKERBOARD=OFF
   cmake --build _build/nrd --config Release --target NRD
   ```
3. Build `src/engine-vs2022.sln`, configuration `DX11-AVX`, project `xrEngineDX12` (VS 2022, toolset v143,
   Windows SDK 10.0.26100). Output: `_build/_game/bin_dbg/AnomalyDX12AVX.exe`.

## Installing a build

On top of a working neXt-Ray install (see below):

- `AnomalyDX12AVX.exe` into `Anomaly\bin`.
- The RT shaders are compiled at run time. Copy into `Anomaly\bin\rtx`:
  `src/Layers/xrRenderPC_R4/rtx/*.hlsl*`, `sdk/NRD/Shaders/NRD.hlsli` and `NRDConfig.hlsli` (generated by the NRD
  CMake step), `sdk/SHARC/include/*.h`.
- `dxcompiler.dll` and `dxil.dll` from the [DirectX Shader Compiler](https://github.com/microsoft/DirectXShaderCompiler)
  into `Anomaly\bin`.
- `gamedata/scripts/rtx_settings_mcm.script` and `gamedata/configs/text/{eng,rus}/ui_st_rtx_settings.xml` into
  `Anomaly\gamedata` (or a mod folder) for the in-game settings page; `gamedata/scripts/ui_options_modded_exes.script`
  and `gamedata/configs/text/{eng,rus}/ui_mm_modded_exes.xml` for the frame generation and Reflex rows of the video
  options.
- DLSS Ray Reconstruction: `nvngx_dlssd.dll` (NVIDIA-signed, from the
  [NVIDIA DLSS SDK](https://github.com/NVIDIA/DLSS) release) into `Anomaly\bin`.
- DLSS Frame Generation and Reflex: `sl.interposer.dll`, `sl.common.dll`, `sl.dlss_g.dll`, `sl.reflex.dll`,
  `sl.pcl.dll` and `nvngx_dlssg.dll` from the production `bin/x64` of the
  [NVIDIA Streamline](https://github.com/NVIDIA-RTX/Streamline/releases) 2.14.16 release into `Anomaly\bin`. The engine
  loads `sl.interposer.dll` only after checking its NVIDIA signature.

## Credits and sources

This is a fork chain; every link keeps the work of the ones before it:

1. **X-Ray Engine** by GSC Game World (S.T.A.L.K.E.R.).
2. **S.T.A.L.K.E.R. Anomaly** engine by the Anomaly team.
3. **[Modded Exes / xray-monolith](https://github.com/themrdemonized/xray-monolith)** by themrdemonized, the engine
   G.A.M.M.A. ships with.
4. **[neXt-Ray](https://github.com/Ozicom23/next-ray-engine)** by Ozicom23: native DX12 renderer, upscalers, frame
   generation and much more (its own README follows below). This fork is based on neXt-Ray **v0.2.2**.
5. **neXt-Ray RT** (this repository): the ray tracing.

The RT code is written for the shaders of
Screen Space Shaders by Ascii1457 and Atmospherics (as shipped in
G.A.M.M.A.): it reads their G-buffer and patches their combine shaders at load time.

Third-party SDKs and references:

- [NVIDIA NRD](https://github.com/NVIDIA-RTX/NRD) (SIGMA, REBLUR) and [NVIDIA SHaRC](https://github.com/NVIDIA-RTX/SHARC),
  under the NVIDIA RTX SDKs license (submodules, not copied into this repository).
- Majercik et al., *Scaling Probe-Based Real-Time Dynamic Global Illumination for Production* (JCGT 2021) for the DDGI
  probes.
- NVIDIA's SHaRC integration guide and *Real-Time Path Tracing in Games* whitepaper for the radiance cache setup.
- [NVIDIA DLSS SDK](https://github.com/NVIDIA/DLSS) (Ray Reconstruction) and its DLSS-RR integration guide.
- [NVIDIA Streamline](https://github.com/NVIDIA-RTX/Streamline) 2.14.16 (DLSS Frame Generation, Reflex, PC Latency):
  headers in `src/3rd party/NVIDIA-Streamline` under the MIT license; the runtime is NVIDIA's.

## License

The X-Ray engine source is GSC Game World's, under its [license](License.txt): **non-commercial use only**. This fork
follows the same terms. Third-party code keeps its own license (`src/3rd party`, `sdk/NRD`, `sdk/SHARC`;
NVIDIA Streamline headers: MIT).

This software contains source code provided by NVIDIA Corporation.

---

<p align="center"><img src="docs/splash.png" width="500" alt="neXt-Ray x64 / DX12"></p>

<p align="center"><a href="https://ko-fi.com/ozicom23"><img src="https://ko-fi.com/img/githubbutton_sm.svg" alt="Support me on Ko-fi"></a></p>

# neXt-Ray Engine (base engine, upstream README)

neXt-Ray is a new engine for S.T.A.L.K.E.R. Anomaly and [G.A.M.M.A.](https://github.com/Grokitach/Stalker_GAMMA)
It replaces the game's exes and leaves your modlist as it is. You get more fps, fewer stutters, faster loading and
lower memory use.

It is built on [Modded Exes](https://github.com/themrdemonized/xray-monolith) by themrdemonized, the engine GAMMA
ships with, so everything Modded Exes has is still here. The fork point is Modded Exes MT-TEST 2026.5.15, the engine
of GAMMA 0.9.5 (branch `all-in-one-vs2022-wpo-mt`, commit
[`3d4dcca5`](https://github.com/themrdemonized/xray-monolith/commit/3d4dcca52f842c797099da3e6206e53dab7e7d79)).

## Compatibility

- **Mods** (scripts, configs, textures, shaders): anything that works with GAMMA should work with neXt-Ray, since it
  is the same game with a different engine.
- **Mods that ship their own exes** (for example xrRazom co-op): these won't work. They need their own engine, and
  installing them would replace neXt-Ray.

## Install

neXt-Ray needs GAMMA 0.9.5 as the GAMMA launcher installs it. On the Steam Deck, follow the
[Steam Deck guide](docs/steam-deck/README.md) instead (GAMMA and neXt-Ray from scratch).

1. Download the latest zip from [Releases](https://github.com/Ozicom23/next-ray-engine/releases).
2. Move two things out of your `Anomaly` folder into a backup folder outside it: `bin\AnomalyDX11AVX.exe` and the
   `gamedata` folder. GAMMA keeps its engine's scripts and shaders loose in `gamedata`, and loose files override
   neXt-Ray's.
3. Extract the zip into your `Anomaly` folder. It adds `bin\AnomalyDX11AVX.exe`, `bin\AnomalyDX12AVX.exe`, the DLSS
   and XeSS DLLs and the engine's gamedata (`db\mods\00_modded_exes_gamedata.db0`).
4. Add the DX12 exe to Mod Organizer: the executables list (the gears icon) > Add > Title `Anomaly (DX12-AVX)`,
   Binary `Anomaly\bin\AnomalyDX12AVX.exe`.
5. Start `Anomaly (DX12-AVX)` from Mod Organizer. DX11 is `Anomaly (DX11-AVX)`, as before.

Your saves, settings and modlist stay as they are. Only AVX exes are included.

**After a GAMMA update:** it can put GAMMA's own engine and its `gamedata` folder back and remove the DX12 entry from
Mod Organizer. Delete the new `gamedata` folder and do steps 3 and 4 again.

**Uninstall:** delete `bin\AnomalyDX12AVX.exe` and `db\mods\00_modded_exes_gamedata.db0`, then put the backed-up
exe and `gamedata` folder back.

neXt-Ray is not part of GAMMA: please don't report its problems to GAMMA's support, open an issue here instead.

## Features

### DirectX 12
<!-- screenshot -->
A new DX12 renderer with HDR. It is the main renderer: new features are made for it first. DX11 is still included
for older PCs and gets some of the updates, but not all of them (no frame generation or XeSS, for example).

### Upscaling
<!-- screenshot -->
NVIDIA DLSS 4, AMD FSR 3.1 and Intel XeSS.

**DLSS on Linux (Proton):** add `PROTON_ENABLE_NVAPI=1` to the game's Steam launch options
(`PROTON_ENABLE_NVAPI=1 %command%`). Without it DLSS option isn't offered in game.

### Frame generation
<!-- screenshot -->
FSR and XeSS frame generation.

### Texture streaming
<!-- screenshot -->
Textures load when they are needed instead of all at once. At full texture quality the game uses about 2.5x less
video memory; how much depends on the location (9.89 GB against 3.63 GB in the comparison below).

### General optimization
<p align="center"><img src="docs/img/engine_comparison.png" width="900" alt="The same place on GAMMA's engine and on neXt-Ray, with the performance overlay of each"></p>

The same place with the same settings (1728x1080, no upscaler, no frame generation) on GAMMA's engine and on
neXt-Ray's DX12 renderer:

| | GAMMA engine | neXt-Ray | |
|---|---|---|---|
| FPS | 93 | 114 | +23% |
| 1% low FPS | 50 | 63 | +26% |
| CPU time per frame | 9.74 ms | 6.74 ms | -31% |
| Draw calls | 4904 | 2431 | -50% |
| Triangles | 3.51 M | 2.31 M | -34% |
| VRAM | 9.89 GB | 3.63 GB | -63% |

For the same picture neXt-Ray needs half the draw calls (hidden objects are skipped), a third less CPU time per
frame and about a third of the video memory.

GPU occlusion culling, tree batching, cached shadows, multithreaded culling, background Lua garbage collection, a
faster LuaJIT and A-Life work spread over several frames. The heaviest scripts and shaders of GAMMA's mods run
cheaper versions, without touching the mods' files. The image stays the same.

### Faster game startup, level transitions (fade to black) and loading
<p align="center"><a href="docs/img/transition_comparison.mp4"><img src="docs/img/transition_comparison.gif" width="720" alt="The same level transition on GAMMA's engine (28.7 s) and on neXt-Ray (12.8 s)"></a></p>

Up to ~2.5x faster loading on level transitions, with no loading screen. Above: the same transition on GAMMA's
engine (28.7 s) and on neXt-Ray (12.8 s), from the fade to black to the new level on screen.

Starting the game is about 2x faster too: from launch to a loaded save takes ~150 s on GAMMA's engine and ~76 s on
neXt-Ray on the same machine (launch to the main menu 107 s against 56 s, loading the save 42 s against 20 s).

### Performance overlay
<p align="center"><img src="docs/img/performance_overlay.png" width="720" alt="The detailed performance overlay on a Steam Deck: FPS, frame times, CPU, GPU and memory on the left with the GPU passes below, the Lua time of each mod and script loading times on the right"></p>

A built-in overlay with FPS, frame times, CPU and GPU time and video memory (`perf_overlay compact`, `graph` or
`detailed` in the console). `perf_overlay_mods` adds the Lua time of each mod per frame and how long each took to load.

### Steam Deck preset
<p align="center"><a href="https://www.youtube.com/watch?v=iWOeuRe3ifY"><img src="docs/img/steam_deck_video.jpg" width="720" alt="Video: STALKER GAMMA with neXt-Ray on a Steam Deck (opens on YouTube)"></a></p>

<p align="center"><sub>Actual performance and quality are higher: Steam's recording takes a hit on both.</sub></p>

One switch for the Steam Deck (Options > Video > Advanced) that lowers the settings whose loss is hard to see on its
800p screen: smaller shadow maps, ambient occlusion and reflections at half resolution, fewer shadow and indirect
light samples, 8x anisotropic filtering. Turning it off puts your previous values back.

### Gamepad (in progress)
Every button can be rebound in Options > Modded Exes > Controls > Gamepad.

<p align="center"><img src="docs/img/gamepad_wheel.png" width="720" alt="The radial wheel in game: weapon and device slots around the ring, mod actions on the buttons listed beside it"></p>

<p align="center"><img src="docs/img/gamepad_controls.png" width="900" alt="The default gamepad layout: what each button does pressed, held, tapped twice and with LT held, and the controls in menus"></p>

## More
- [Features](docs/FEATURES.md): the full list, with console commands and defaults

## Remote console

For scripted tests: start the game with `-dbg -remote_console`. It runs the commands written to
`appdata/remote_cmd.txt` (one per line) and writes its state to `appdata/remote_status.txt`. Extra commands:
`rc_wait <s>`, `rc_wait_level <s>`, `rc_clear`, `rc_silent_level_changers 1`. `tools/remote_console.sh` wraps it
(launch, load a save, send commands, time a level transition).

## License

The X-Ray engine source is GSC Game World's, under its [license](License.txt): non-commercial use only. Third-party
code keeps its own license (`src/3rd party`).
