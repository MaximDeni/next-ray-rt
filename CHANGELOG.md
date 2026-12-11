# Changelog

neXt-Ray RT has its own version (`rt-X.Y.Z` tags); every release also names the neXt-Ray version it is based on and the
modpack it was tested with. 0.x: work in progress, settings and defaults may change between versions.

## rt-0.4.1 — based on neXt-Ray 0.2.2, tested on G.A.M.M.A. 0.9.5

Two fixes from neXt-Ray.

- DX12: the 3DSS reflex sight reticle was invisible; vertex shader outputs now link to pixel shader inputs by
  register, as on DX11.
- A script error about 10 s after loading a save with 3DSS disabled.

## rt-0.4.0 — based on neXt-Ray 0.2.2, tested on G.A.M.M.A. 0.9.5

Surface materials (roughness and metal) for RT, ReSTIR direct lighting from lamps and glowing surfaces, RT-lit smoke,
particles and rain, RT light for hands and weapon, a lighting studio for colour grading.

**Materials**
- Surface classes from the textures and collision materials (`rt_mat_classes`, `rt_mat_detail`): roughness and metal
  shared by RT reflections, GI hits and GAMMA's sun and lamp highlights. Metal is approximated by recipe without new
  textures (`rt_mat_metal`, `rt_mat_metal_hud`); rules in `gamedata/configs/rtx/rt_materials.ltx`.
- Global sliders: `rt_mat_rough_bias/contrast`, `rt_mat_metal_bias/contrast`, `rt_mat_hud_metal_bias/contrast`.
- F8 material editor (`rt_mat_edit`): point at a surface, adjust its roughness and metal per texture, 2D texture view,
  gloss histogram, problem notes; player marks are saved to `logs\rt_materials_user.ltx`.

**Lighting**
- One light buffer with a GPU world light grid (`rt_lights_grid`); ReSTIR DI for direct light from lamps
  (`rt_restir_di`, `rt_restir_candidates`, `rt_restir_spatial`, `rt_restir_spatial_bias`: 0 Balanced, 1 Ultra).
- Emissive surfaces light the scene as area lights (`rt_emissive`, `rt_emissive_lights`) and show in reflections and GI.
- RT shadows for lamps that had none (`rt_lights_unshadowed`).
- Hands and weapon get indirect light from DDGI and SHaRC (`rt_gi_hud`); rough reflections and interiors from the GI
  caches and RT sky visibility (`rt_refl_rough_rt`).
- Sky in GI: CIE sky model (`rt_gi_sky_cie`) or the probe sky (`rt_gi_probe_sky`); fog haze (`rt_fog_haze`).
- Screen-space HDAO/SSAO, `r2_gi`, sun shafts and fog scattering are skipped while their RT versions run.

**Particles and rain**
- Smoke, particles and rain streaks are lit by the RT sun, sky, DDGI, lamps and the torch (`rt_particles`,
  `rt_particles_lit`, `rt_rain_lit`, `rt_particles_lights`, `rt_particles_gain`); 4π phase on smoke, no double fog.
- RT rain exposure in place of the rain shadow map (`rt_rain`).

**Lighting studio**
- Colour grading in the final combine (`rt_ls`): exposure, tonemapper (GAMMA / AgX / PBR Neutral), contrast,
  saturation, white balance, display curve. In-game panel (Numpad 9) with weather and time preview, presets per
  weather and hour with autosave. Defaults reproduce GAMMA's tonemap.
## rt-0.3.0 — based on neXt-Ray 0.2.2, tested on G.A.M.M.A. 0.9.5

DLSS Ray Reconstruction, NVIDIA DLSS Frame Generation and Reflex; hands and weapon get their own ray traced shadows;
faster scene update.

**DLSS Ray Reconstruction**
- `rt_rr 1` (with DLSS as the upscaler): DLSS-RR in place of DLSS Super Resolution. The RT passes hand it raw signals
  (no NRD, no own temporal or spatial filters), guide buffers come from the G-buffer (diffuse and specular albedo,
  normals, roughness), at least 32 jitter phases, white-noise sampling in sun and light shadows, AO and reflections
  (an 8x8 Bayer pattern showed as diagonal streaks on the moving weapon). Needs `nvngx_dlssd.dll`.
- Under RR the rays are traced at the render resolution, always: RR needs an independent sample in every pixel
  (DLSS-RR integration guide, "Sampling and Noise"). Half-resolution GI/AO stretched over 2x2 pixels was correlated
  noise RR could not tell from detail; pre-filtering it washed the image out. `rt_rr_full 0` is left for debugging
  only and is out of the settings page.

**Frame generation and latency (NVIDIA)**
- NVIDIA DLSS Frame Generation as a third frame generation backend (`r4_framegen dlss`), on NVIDIA Streamline 2.14.16
  in manual hooking mode: D3D12 and DXGI stay the system's, `sl.interposer.dll` is loaded at run time after its NVIDIA
  signature check. Up to 5 generated frames per rendered one on RTX 50 (`r4_dlssg_frames 1..5`, x2..x6), dynamic
  multi frame generation up to the refresh rate (`r4_dlssg_dynamic 1`). Off in menus and while loading.
- NVIDIA Reflex: `r4_reflex off/on/boost`, on by default, with DLSS Frame Generation (at least On) and on its own
  without frame generation. `r__framelimit` runs in Reflex's frame limiter (even frame times) instead of the engine's
  busy-wait.
- Video options: "NVIDIA DLSS Frame Generation" in the frame generation list, its frames and dynamic rows, "NVIDIA
  Reflex"; Russian strings for the whole frame generation block (they were missing).

**Hands and weapon**
- The first-person models are in the RT scene for their own shadow rays only (`rt_hud_shadows`): a HUD pixel checks
  the world from the eye (a barrel poking through a close wall is not shadowed) and its own model from its point on
  it, so hands and weapon shadow themselves from the sun and lamps. Fire light no longer shines through the hand.
- Screen Space Shaders' screen-space shadows (sun and lamps) are not run while RT sun / lamp shadows run: their
  history was dropped almost every frame on the HUD and on moving grass and flickered.
- The SSFX previous-position buffer is refreshed while SSFX screen-space shadows run (with AO, IL and SSR all replaced
  by RT nothing refreshed it, and the light of fires flickered on the weapon).
- `rt_debug_view 13`: which G-buffer pixels the RT passes treat as HUD.

**Performance**
- GPU time of every RT pass (`rt_stats`, `stat_gpu_passes`).
- Skinned BLAS builds packed side by side in the scratch buffer (scene update 2.1 -> 0.6 ms in the test scene).
- One shared primary ray per pixel for sun shadows, RTAO and the GI gather (`rt_primary_shared`).
- RTAO with 1 ray per pixel by default (`rt_ao_rays`); `rt_wind_rebuild` for full rebuilds of the wind BLAS.

## rt-0.2.0 — based on neXt-Ray 0.2.2, tested on G.A.M.M.A. 0.9.5

RT is now on by default, has an in-game settings page and covers fog, foliage and coloured indirect light.

**Settings**
- In-game settings page in MCM ("Ray tracing (RT)", 6 tabs, 57 settings): every setting shows on hover what it does,
  its default and its console command, in English and Russian. Changes apply at once and are saved in `user.ltx`.
- `rt_enable` is 1 by default (RT stays off on GPUs without DXR 1.1). New defaults tuned in game: softer water
  reflections (`rt_refl_water_soft 0.5`), thinner and darker fog (`rt_fog_density 0.1`, `rt_fog_bright 0.2`,
  `rt_fog_sun 0.3`), no leaf glow (`rt_foliage_glow 0`), more light through tree crowns (`rt_foliage_trans_tree 0.3`),
  8 lights with soft-shadow history (`rt_lights_hist 8`).

**Indirect light (GI)**
- Shade is lit by RT only: no flat ambient fill where the per-pixel GI is valid; the SHaRC cache traces short segments
  again; a smaller NRD prepass keeps contact detail.
- GI rays that miss read the visible sky (the same skybox projection as the raster sky) instead of the old ambient
  cubemap; bounces are stronger (`rt_gi_bounce 4`); `rt_gi_sky` / `rt_gi_bounce` balance the two.
- Colour bleeding: `rt_gi_bleed` (saturation of the surfaces GI rays hit) and `rt_gi_bleed_sky` (of the cached sky
  light and further bounces); brightness is kept, only the tint grows.
- Artistic contrast knobs, tuned by eye against the raster: `rt_gi_contrast` (1.3: shade darker than open ground,
  sun, sky and fog untouched) and `rt_gi_flora_shade` (0.5: indirect light in grass, bushes and crowns darkened by the
  baked sky visibility).
- RTAO is scaled down where per-pixel GI is valid (`rt_ao_gi 0.25`), GI already darkens corners.
- Glow sprites are out of the RT scene (their invisible boxes hid stashes and tinted the light around them).

**Reflections**
- Reflection hits use GAMMA's material: gloss and material ID give roughness, F0 and metalness, GGX sun, split-sum
  environment, texture mips from the ray cone.

**Foliage**
- Leaves and grass let part of the sun through (stochastic transmission, at most 2 leaf passes per sun ray):
  separate amounts for canopy and grass shadows on the ground and for the light foliage itself gets
  (`rt_foliage_trans_tree`, `_grass`, `_self`); optional glow of a leaf seen against the sun (`rt_foliage_glow`).

**Fog and volumetrics**
- Volumetric sun shafts through a ray traced sun visibility grid (froxels), integrated in the fog's own march;
  Atmospherics only colours them.
- RT fog lit by itself: the sun through the visibility grid (Henyey-Greenstein phase, `rt_fog_phase_g`), the mean
  visible sky, lamps, fires and the player's torch (`rt_fog_lights`, `rt_fog_torch`); optional NRD on the fog's light
  grid (`rt_fog_denoiser`).
- Own fog density from the weather's visibility with a height falloff near the ground (`rt_fog_density`), no longer
  the SSS formula; the far fogged-out distance gives way to the sky as GAMMA blends it (no white tree outlines).
- RT fog colour also reaches the shaders that blend fog themselves (old water, portals, LOD models).

**Fixes**
- Player torch recognised by the SSS player-light flag or its distance to the camera (no changes to the shared light
  API); lamp brightness in fog brought back to `rt_fog_lights_gain 0.32`.
- Stale shader cache: the patched `combine_1`, water, portal and LOD shaders get new cache keys.

## rt-0.1.0 — based on neXt-Ray 0.2.2, tested on G.A.M.M.A. 0.9.5

First public version.

- RT scene: level geometry, trees with Screen Space Shaders wind (BLAS refit), grass instances with wind shear,
  dynamic objects, GPU-skinned NPCs and mutants.
- Sun shadows: one ray per pixel with the sun's cone, NVIDIA NRD SIGMA denoiser; the sun's shadow cascades are not drawn.
- Shadows of spot and point lights instead of their shadow maps, soft with history.
- Ray traced ambient occlusion in place of SSS AO.
- Glossy world and weapon reflections and water reflections in place of SSR; the sky in reflections follows the weather
  exactly as the raster sky does.
- Indirect diffuse light: one ray per pixel (half resolution by default) shaded from an NVIDIA SHaRC radiance cache that
  holds only indirect light (direct light is evaluated at every hit), NVIDIA NRD REBLUR denoiser. DDGI probes as
  fallback and for reflection hits. Grass and leaves take their point from the G-buffer.
- Only the lights the raster draws contribute to indirect light (static xrLC lights are left out).
- Upscaler (DLSS/FSR) jitter is applied to the primary rays and passed to NRD.
- `rt_stats` logs the GPU time of every pass; the log and crash reports show the RT version.
