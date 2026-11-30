# Changelog

neXt-Ray RT has its own version (`rt-X.Y.Z` tags); every release also names the neXt-Ray version it is based on and the
modpack it was tested with. 0.x: work in progress, settings and defaults may change between versions.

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
