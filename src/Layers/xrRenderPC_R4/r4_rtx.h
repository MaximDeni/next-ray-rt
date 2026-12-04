#pragma once

// RTX: hardware ray tracing (DXR, inline RayQuery) on the DX12 renderer (docs/PLAN.md).
// Stage 1: device checks, DXC shader compilation at run time, a RayQuery compute pass inside the context's native
// recording. Stage 2: the level's scene — all static visuals and trees in BLAS/TLAS, built once per level from the
// level's own vertex/index buffers, independent of the camera.
//   rt_enable 0|1          ray tracing on (DXR tier 1.1 and shader model 6.5 needed; logged once)
//   rt_debug_view 0..4     debug pass over rt_Color: 1 hits tinted by distance, 2 also the misses (green),
//                          3 the ray traced view alone, 4 the same looking backwards (geometry behind the camera)
//   rt_trees 0|1           trees in the traced scene
//   rt_rebuild             builds the level's scene again
//   rt_reload_shaders      compiles bin\rtx\*.hlsl again (DXC: bin\dxcompiler.dll + dxil.dll)
class CRenderTarget;
class light;
class dxRender_Visual;

// Stage 3: ray traced sun shadows. Before the sun's cascades a compute pass traces a ray toward the sun from every
// G-buffer pixel into a mask (R8, $user$rtx_sun); accum_sun_near/far (patched as #included, patch_sun_shader) read
// it in place of the cascaded shadow map while rtx_sun.x is 1.
//   rt_sun 0|1             ray traced sun shadows (needs rt_enable; switches at once)
//   rt_sun_bias x,y,z      ray origin offset along the normal: x + depth * y (m); z: how far the rays look (m)
namespace rtx
{
	void frame(CRenderTarget* t); // after the combine, before the upscaler: rt_Color at render resolution
	bool material_active();
	Fvector4 material_constants();
	bool patch_material_shader(LPCSTR file, LPCSTR data, u32 size, xr_string& patched);
	// RTX: when this file's shader patches were built; part of the compiled shader cache's fingerprint
	LPCSTR shader_patch_stamp();
	bool materials(CRenderTarget* t); // screen material before sun/lamp accumulation
	bool primary_hits(CRenderTarget* t); // one camera ray per G-buffer pixel, shared by sun shadows, RTAO and the GI gather
	void hud_begin(); // the HUD graph is about to be drawn (and cleared): start this frame's snapshot
	void hud_add(dxRender_Visual* V, const Fmatrix* xform); // one HUD leaf visual with its world transform
	void scene_update(CRenderTarget* t); // the frame's BLAS/skinning/wind/TLAS update, first thing so it has its own GPU scope
	void prepare_lights(); // unified light list + GPU world-space light grid
	bool restir_di(CRenderTarget* t); // ReSTIR DI direct local lighting passes
	void restir_apply(CRenderTarget* t); // add ReSTIR DI diff+spec into rt_Accumulator RGB
	bool restir_active();
	bool light_covered_by_restir(light* L);
	void sun_shadows(CRenderTarget* t); // before the sun's cascades: the mask for this frame
	void gi_frame(CRenderTarget* t); // before combine_1 while rt_Color holds G-buffer albedo: update DDGI probes
	bool gi_active(); // DDGI volume active and applied in combine_1 (rt_gi 1)
	void set_gi_combine_constants(); // uniforms for combine_1 (rtx_gi, rtx_gi_origin0/1)
	bool sun_active(); // the mask was written this frame
	bool sun_sigma_active(); // NRD SIGMA wrote sqrt-encoded shadow to $user$rtx_sun this frame
	bool patch_sun_shader(LPCSTR file, LPCSTR data, u32 size, xr_string& patched);
	bool sun_will_run(); // RT sun shadows this frame (the SSFX sun screen space shadows step aside)
	bool lights_will_run(); // RT lamp shadows this frame (the SSFX lamp screen space shadows step aside)
	bool ao_will_run(); // RTAO will run this frame (legacy HDAO/SSAO step aside)
	bool gi_will_run(); // RTGI will run this frame (legacy r2_gi steps aside)
	bool refl_will_run(); // rt_refl is on and scene ready
	bool refl_active();   // $user$rtx_refl was written this frame
	bool reflections(CRenderTarget* t); // glossy RT reflections before combine_1 (independent of SSS SSR)
	bool ao_active();     // $user$rtx_ao was written this frame
	bool gip(CRenderTarget* t); // SHaRC cache + per-pixel indirect diffuse -> $user$rtx_gip
	bool gip_active();
	bool hud_gi(CRenderTarget* t); // indirect RT light for HUD hands/weapon from DDGI + SHaRC -> $user$rtx_hud_gi
	bool hud_gi_active();
	bool rain_exposure(CRenderTarget* t); // 1/4-res RT rain exposure -> $user$rtx_rain
	bool rain_active();
	bool patch_rain_shader(LPCSTR file, LPCSTR data, u32 size, xr_string& patched); // rain_patch_normal.ps
	bool patch_particle_shader(LPCSTR file, LPCSTR data, u32 size, xr_string& patched); // particle*.ps & effects_rain.ps
	void part_lights(CRenderTarget* t); // local light & flashlight froxel gather for forward particles & rain
	bool part_lights_active();
	void particle_frame_constants(Fvector4& out_vol, Fvector4& out_sun, Fvector4& out_sun_dir, Fvector4& out_sky,
	                              Fvector4& out_gi, Fvector4& out_gi0, Fvector4& out_gi1); // per-frame particle/rain RT uniforms
	bool rr_guides(CRenderTarget* t); // DLSS RR guide buffers from the G-buffer (rt_Color still albedo), after gip
	bool rr_get_guides(ID3DResource*& diffuse, ID3DResource*& specular, ID3DResource*& normals); // this frame's, for the upscaler
	bool ao(CRenderTarget* t); // ray traced ambient occlusion before combine_1 (replaces phase_ssfx_ao)
	void sun_volume(CRenderTarget* t); // sun visibility grid for the volumetric sun shafts (after sun_shadows)
	bool sun_vol_active();
	void sun_volume_bind(ShaderElement* E); // accum_direct_volumetric: s_rtx_vol into the pass's texture list
	void sun_volume_constants(); // accum_direct_volumetric: rtx_vol uniform
	bool patch_sun_vol_shader(LPCSTR file, LPCSTR data, u32 size, xr_string& patched); // accum_volumetric_sun.ps
	void fog_volume(CRenderTarget* t); // ray traced fog colour after sun_volume
	bool fog_active();
	bool fog_light_replaced(light* L);
	bool fog_shafts_active(); // the sun shafts' integrals were written by the fog this frame
	bool patch_fog_shader(LPCSTR file, LPCSTR data, u32 size, xr_string& patched); // screenspace_fog.h
	bool patch_fog_users(LPCSTR file, xr_string& text);
	bool patch_lmodel_shader(LPCSTR file, LPCSTR data, u32 size, xr_string& patched); // lmodel.h leaf transmission // shaders blending the fog colour themselves (after the others)
	void water_reset(); // start of the water passes of a frame: the SSS path unless water_begin succeeds
	bool water_begin(CRenderTarget* t); // binds $user$rtx_water_gb; the caller then draws the water geometry (water SSR shader)
	bool water_trace(CRenderTarget* t); // one mirror ray per water pixel into $user$rtx_water
	Fvector4 water_constants(); // rtx_water for the patched SSS water shaders
	bool patch_water_shader(LPCSTR file, LPCSTR data, u32 size, xr_string& patched); // ssfx_water_ssr.ps / ssfx_water.ps
	bool patch_light_shader(LPCSTR file, LPCSTR data, u32 size, xr_string& patched); // accum_base.ps: the local lights' shadow read
	void light_shadows(xr_vector<light*>& shadowed, const xr_vector<light*>& unshadowed_point, const xr_vector<light*>& unshadowed_spot); // render_lights: shadow rays of the lights it takes
	bool light_trace(light* L); // the shadow pass of a shadowed light, right before its accumulation draw (false: it uses its shadow map)
	bool light_skip_smap(light* L); // this light is ray traced: its shadow map is not drawn
	bool light_mask(light* L); // the shared mask $user$rtx_light holds this light's shadow now
	bool patch_combine_shader(LPCSTR file, LPCSTR data, u32 size, xr_string& patched);
	void level_loaded(); // end of CRender::level_Load: the scene is built on the next frame
	void level_unload(); // start of CRender::level_Unload, while the level's buffers still exist
	void rebuild();
	void reload_shaders();
	void stats();
	void mat_dump();
	void mat_reload();
	void mat_mark(); // toggle the player's mark on the surface under the crosshair (metal off + report)
	LPCSTR mat_mark_last(); // result of the last mark / editor command, for the scripts
	void mat_edit(LPCSTR args); // the F8 material editor (pick, confirm, set, save, report, reset, cancel, hud, hudsel)
	void release();
}

extern int ps_rtx_enable;
extern int ps_rtx_debug_view;
extern int ps_rtx_trees;
extern int ps_rtx_dyn;
extern float ps_rtx_dyn_radius;
extern int ps_rtx_skin;
extern float ps_rtx_skin_radius;
extern int ps_rtx_skin_max;
extern int ps_rtx_grass;
extern float ps_rtx_grass_radius;
extern int ps_rtx_grass_max;
extern int ps_rtx_wind;
extern float ps_rtx_wind_trees_radius;
extern int ps_rtx_wind_trees_max;
extern int ps_rtx_sun;
extern int ps_rtx_sun_soft;
extern int ps_rtx_sun_denoiser;
extern int ps_rtx_lights;
extern int ps_rtx_lights_grid;
extern int ps_rtx_emissive;
extern int ps_rtx_emissive_lights;
extern int ps_rtx_emissive_lights_max;
extern int ps_rtx_restir_di;
extern int ps_rtx_restir_candidates;
extern int ps_rtx_restir_spatial;
extern int ps_rtx_lights_unshadowed;
extern int ps_rtx_lights_unshadowed_max;
extern int ps_rtx_lights_soft;
extern float ps_rtx_light_radius;
extern float ps_rtx_light_exclude;
extern int ps_rtx_lights_hist;
extern float ps_rtx_sun_angle;
extern Fvector3 ps_rtx_sun_bias;
extern int ps_rtx_gi;
extern int ps_rtx_gi_probes;
extern float ps_rtx_gi_spacing;
extern int ps_rtx_gi_probes_per_frame;
extern int ps_rtx_gi_rays;
extern float ps_rtx_gi_hysteresis;
extern float ps_rtx_gi_intensity;
extern int ps_rtx_gi_hud;
extern int ps_rtx_refl;
extern int ps_rtx_refl_rough_rt;
extern int ps_rtx_refl_half;
extern float ps_rtx_refl_max_roughness;
extern float ps_rtx_refl_smooth;
extern float ps_rtx_refl_metal;
extern float ps_rtx_refl_intensity;
extern float ps_rtx_refl_weapon_smooth;
extern float ps_rtx_refl_weapon_metal;
extern float ps_rtx_refl_weapon;
extern int ps_rtx_refl_debug;
extern int ps_rtx_refl_water;
extern int ps_rtx_refl_water_half;
extern float ps_rtx_refl_water_intensity;
extern float ps_rtx_refl_water_distort;
extern float ps_rtx_refl_water_soft;
extern float ps_rtx_gi_ambient;
extern int ps_rtx_gi_brdf;
extern int ps_rtx_gi_ambient_only;
extern int ps_rtx_ao;
extern int ps_rtx_ao_half;
extern int ps_rtx_ao_rays;
extern float ps_rtx_ao_radius;
extern float ps_rtx_ao_intensity;
extern float ps_rtx_ao_gi;
extern int ps_rtx_sun_vol;
extern int ps_rtx_foliage_trans;
extern float ps_rtx_foliage_glow;
extern float ps_rtx_foliage_trans_tree;
extern float ps_rtx_foliage_trans_grass;
extern float ps_rtx_foliage_trans_self;
extern int ps_rtx_fog_debug;
extern int ps_rtx_fog_fixes;
extern float ps_rtx_fog_phase_g;
extern float ps_rtx_fog_torch;
extern int ps_rtx_fog_denoiser;
extern int ps_rtx_fog_lights;
extern float ps_rtx_fog_lights_gain;
extern int ps_rtx_fog;
extern float ps_rtx_fog_sun;
extern float ps_rtx_fog_tint;
extern float ps_rtx_fog_bright;
extern int ps_rtx_fog_shafts;
extern int ps_rtx_fog_no_screen;
extern int ps_rtx_legacy_gate;
extern int ps_rtx_gi_flora_rt;
extern int ps_rtx_rain;
extern int ps_rtx_particles;
extern int ps_rtx_particles_lit;
extern int ps_rtx_rain_lit;
extern float ps_rtx_particles_gain;
extern int ps_rtx_particles_lights;
