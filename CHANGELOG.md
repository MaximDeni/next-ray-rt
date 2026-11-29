# Changelog

neXt-Ray RT has its own version (`rt-X.Y.Z` tags); every release also names the neXt-Ray version it is based on and the
modpack it was tested with. 0.x: work in progress, settings and defaults may change between versions.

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
