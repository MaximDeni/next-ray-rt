#include "stdafx.h"
#include "r4_rtx.h"
#include "../../xrCore/nextray_version.h"
#include "r4_rendertarget.h"
#include "../xrRender/FVisual.h"
#include "../xrRender/FProgressive.h"
#include "../xrRender/FTreeVisual.h"
#include "../xrRender/FHierrarhyVisual.h"
#include "../xrRender/SkeletonCustom.h"
#include "../xrRender/FSkinned.h"
#include "../xrRender/DetailManager.h"
#include "../xrRender/dxRenderDeviceRender.h"
#include "../xrRender/dxEnvironmentRender.h"
#include "../xrRender/ResourceManager.h"
#include "../xrRender/xrRender_console.h"
extern Fvector4 ps_ssfx_fog; // SSS height fog (height, density, sun colour)
#include "../../xrEngine/Environment.h"
#include "../../xrEngine/igame_persistent.h"
#include "../../xrEngine/Fmesh.h"
#include "../../xrEngine/IRenderable.h"
#include "../../xrEngine/xr_object.h"
#include <D3DCompiler.h>
#ifdef USE_DX12
#include "../../xrEngine/GameMtlLib.h"
#endif

int ps_rtx_enable = 1; // on by default; off on GPUs without DXR 1.1 (checked at init)
int ps_rtx_rr = 1; // RTX: DLSS Ray Reconstruction in place of DLSS SR when DLSS is the upscaler (vid_restart)
int ps_rtx_primary_shared = 1; // RTX: sun shadows, RTAO and the GI gather read one shared primary hit per pixel
int ps_rtx_wind_rebuild = 60; // RTX: frames between full rebuilds of a wind-deformed tree BLAS (refits in between)
int ps_rtx_rr_full = 1; // RTX: under DLSS RR GI/AO/reflections are traced at the render resolution, always: RR needs an independent sample per pixel (DLSS-RR Integration Guide 3.5; half resolution stretched onto 2x2 pixels is correlated noise, pre-denoised it washed the frame out). 0 = debug only, not in the menu
bool g_rtx_rr_live = false; // the DLSS RR feature exists: RT passes hand it raw signals (r4_dlss)
int ps_rtx_mat_metal = 1; // RTX: approximate metalness from the authored gloss by recipe (needs the model)
int ps_rtx_mat_metal_hud = 1; // RTX: the same on the hands and weapon (needs rt_hud_shadows)
// RTX: global material sliders (balance -1..1, contrast 0..2 around the class mean / 0.5); defaults change nothing
float ps_rtx_mat_rough_bias = 0.f;
float ps_rtx_mat_rough_contrast = 1.f;
float ps_rtx_mat_metal_bias = 0.f;
float ps_rtx_mat_metal_contrast = 1.f;
float ps_rtx_mat_hud_metal_bias = 0.f;
float ps_rtx_mat_hud_metal_contrast = 1.f;
int ps_rtx_mat_classes = 0; // RTX: opt-in until user acceptance
float ps_rtx_mat_detail = 1.f;
int ps_rtx_mat_raster = 0;
int ps_rtx_debug_view = 0;
int ps_rtx_trees = 1;
int ps_rtx_dyn = 1;
float ps_rtx_dyn_radius = 80.f;
int ps_rtx_skin = 1;
int ps_rtx_hud_shadows = 1; // hands and weapon in the RT scene for their own shadows (HUD pixels only)
float ps_rtx_skin_radius = 40.f;
int ps_rtx_skin_max = 16;
int ps_rtx_grass = 1;
float ps_rtx_grass_radius = 25.f;
int ps_rtx_grass_max = 20000;
int ps_rtx_wind = 1;
float ps_rtx_wind_trees_radius = 40.f;
int ps_rtx_wind_trees_max = 256;
int ps_rtx_sun = 1;
int ps_rtx_sun_soft = 1;
int ps_rtx_sun_denoiser = 1; // 0 = legacy temporal+spatial, 1 = NVIDIA NRD SIGMA
int ps_rtx_lights = 1; // ray traced shadows of the spot and point lights that cast shadows
int ps_rtx_lights_grid = 1; // unified GPU light list (up to 1024) + world grid + RIS + secondary GGX
int ps_rtx_emissive = 1; // emissive surface flags and secondary hit emission
int ps_rtx_emissive_lights = 1; // sample emissive geometry as area lights
int ps_rtx_emissive_lights_max = 128; // max active emissive area lights per frame
int ps_rtx_restir_di = 1; // ReSTIR DI replacing per-lamp raster accum
int ps_rtx_restir_candidates = 16; // initial RIS candidates per pixel
int ps_rtx_restir_spatial = 1; // spatial reuse iterations per frame
int ps_rtx_restir_spatial_bias = 0; // spatial bias correction (0 = Basic/Balanced default, 1 = Ray traced/Ultra)
int ps_rtx_lights_unshadowed = 1; // ray traced shadows for unshadowed point and spot lights (bShadow=false)
int ps_rtx_lights_unshadowed_max = 16; // max unshadowed lights traced per render_lights call (by screen area x brightness)
int ps_rtx_lights_soft = 1; // soft shadows (penumbra by the light's size, denoised) for the most important lights
float ps_rtx_light_radius = 0.5f; // radius of a light's disc (m); spots x0.5, point lights x0.7 (capped at 0.35 m)
float ps_rtx_light_player_eye = 0.7f; // RTX: shadows of the player's torch cast from this far toward the eye (0 = at the torch)
float ps_rtx_light_exclude_player = 1.0f; // RTX: the same for the player's own flashlight (m)
float ps_rtx_light_exclude = 0.35f; // stop shadow rays this far before the light center so lamp fixtures/mounts don't self-shadow (m)
int ps_rtx_lights_hist = 8; // lights with a history slot (soft shadows), 0..8
float ps_rtx_sun_angle = 0.53f;
int ps_rtx_fast_geom = 0; // static visuals from position-only fast geometry (lacks TEXCOORD0 UVs)
Fvector3 ps_rtx_sun_bias = { 0.03f, 0.003f, 500.f }; // normal offset: x + depth * y; z: shadow ray length (m)
int ps_rtx_gi = 1; // RTX: on again: the dark probe cells are fixed (decal normals, foliage in probe rays, Listing 2 decode)
int ps_rtx_gi_probes = 1; // probe updates cost ~1 ms
float ps_rtx_gi_spacing = 1.5f;
int ps_rtx_gi_probes_per_frame = 512;
int ps_rtx_gi_rays = 64;
float ps_rtx_gi_hysteresis = 0.96f;
float ps_rtx_gi_intensity = 1.0f; // at 1 the RT ambient already matches the raster (1.01x), 2 overexposed lit areas
int ps_rtx_gi_pixel = 1; // RTX: indirect diffuse traced per pixel with the SHaRC cache (0: DDGI probes)
int ps_rtx_gi_hud = 1; // RTX: indirect RT light for HUD hands and weapon from DDGI/SHaRC caches
int ps_rtx_gi_pixel_half = 1; // RTX: half resolution
int ps_rtx_gi_pixel_rays = 1; // RTX: rays per pixel
float ps_rtx_sharc_scale = 50.f; // RTX: SHaRC sceneScale (voxel ~ distance / scale)
int ps_rtx_sharc_bounces = 3; // RTX: bounces of the cache update paths
int ps_rtx_gi_pixel_grass = 0; // RTX: grass in the per-pixel GI rays and their shadow rays (0: RTAO alone darkens grass; NVIDIA: foliage any-hit dominates)
int ps_rtx_gi_pixel_gbuf = 0; // RTX: the per-pixel GI starts every ray at the G-buffer point (no primary ray)
int ps_rtx_gi_pixel_denoiser = 1; // RTX: 1 NVIDIA NRD REBLUR_DIFFUSE (full resolution), 0 own temporal + spatial filter
int ps_rtx_sharc_update_opaque = 0; // RTX: cache update rays ignore alpha (NVIDIA: any-hit of leaves dominates the update)
int ps_rtx_sharc_capacity_log2 = 20; // RTX: 2^20 entries (40 MB). NVIDIA suggests 2^22 (160 MB), but with REBLUR it ran an 8 GB card out of VRAM (crash while loading a model)
int ps_rtx_gi_probes_per_frame_px = 128; // RTX: DDGI probes per frame while rt_gi_pixel 1 (they only light reflection hits then)
float ps_rtx_gi_flora_shade = 0.5f; // RTX: darkening of RT indirect on grass/leaves by baked sky visibility (vis^k), artistic
float ps_rtx_gi_contrast = 1.3f; // RTX: contrast of RT indirect around the open-sky irradiance (1 = as traced), artistic
float ps_rtx_gi_flora = 0.5f; // RTX: share of the probe GI on grass and leaves (the rest stays raster ambient)
float ps_rtx_gi_hemi = 0.5f; // RTX: share of the baked hemi (sky visibility) kept on non-flora surfaces under rt_gi 1
int ps_rtx_gi_lights = 1; // RTX: local lights (lamps, fires) light the probe and reflection hits
int ps_rtx_gi_lights_max = 32; // RTX: nearest/brightest lights passed to the hit shading
int ps_rtx_gi_lights_player = 1; // the flashlight bounces too; no breathing, only a 0.2-0.5 s NRD trail on sharp turns
int ps_rtx_gi_ambient_only = 0; // 1: ambient term only, 2: raster diffuse ambient light, 3: probe diffuse ambient light
// // RTX debug: the combine shows only the ambient (hdiffuse) term, with rt_gi 0 and 1 alike
int ps_rtx_gi_brdf = 1; // RTX: 1 = probe light goes through the engine's ambient BRDF (hmodel.h), 0 = replaces hdiffuse
float ps_rtx_gi_bleed_sky = 4.f; // RTX: the same saturation for the cached light at the hit (sky and further bounces)
float ps_rtx_gi_bleed = 2.f; // RTX: saturation of the hit surfaces in the GI gather (1 = as textured)
float ps_rtx_gi_sky = 1.f; // RTX: sky share of the per-pixel GI gather (GAMMA's ambient cubemap stands in for bounce)
float ps_rtx_gi_bounce = 4.f; // RTX: bounce share of the per-pixel GI gather; at 1 the colour bleed was ~5% of the sky light outdoors, invisible on GAMMA textures
int ps_rtx_gi_shade = 7; // RTX: 1 no flat weather fill where per-pixel GI is valid, 2 SHaRC short segments traced on, 4 NRD GI keeps contact detail (smaller prepass/blur)
float ps_rtx_gi_ambient = 0.5f; // share of the engine flat ambient kept under rt_gi 1 (less flat fill in dark rooms)
int ps_rtx_refl = 1; // glossy ray traced reflections (independent of SSS SSR)
int ps_rtx_refl_rough_rt = 1; // rough specular and reflection fallbacks use DDGI/SHaRC + sky visibility instead of unoccluded cubemap
int ps_rtx_refl_half = 0; // full resolution (0) by default for crisp reflections; half (1) optional
float ps_rtx_refl_max_roughness = 0.75f; // roughness threshold above which cheap cubemap fallback is kept
float ps_rtx_refl_smooth = 0.0f; // world roughness slider (-1 matte .. 0 GAMMA .. 1 mirror)
float ps_rtx_refl_metal = 0.0f; // world reflectivity F0 (-1 none .. 0 GAMMA .. 1 mirror)
float ps_rtx_refl_intensity = 1.0f; // world reflection multiplier
float ps_rtx_refl_weapon_smooth = 0.0f; // HUD weapon roughness slider (-1..1)
float ps_rtx_refl_weapon_metal = 0.0f; // HUD weapon reflectivity F0 (-1..1)
float ps_rtx_refl_weapon = 1.0f; // HUD weapon reflection multiplier
int ps_rtx_refl_debug = 0; // 0 off, 1 rough, 2 energy/weight, 3 F0, 4 raw RT radiance
int ps_rtx_refl_water = 1; // ray traced water reflections in place of the SSS water SSR
int ps_rtx_refl_water_half = 0; // water reflection rays at half resolution
float ps_rtx_refl_water_intensity = 1.0f; // multiplier of the water reflection's Fresnel weight (1 = as SSS)
float ps_rtx_refl_water_distort = 1.0f; // how far the waves offset the reflection lookup (1 = as SSS)
float ps_rtx_refl_water_soft = 0.5f; // 0 sharp traced reflection .. 1 SSS look (blur by its perlin, its vibrance)
int ps_rtx_ao = 1; // ray traced ambient occlusion (replaces phase_ssfx_ao)
int ps_rtx_ao_half = 0; // full res for grass detail. half-res trace + bilateral upsample (1) or full-res (0)
int ps_rtx_ao_rays = 1; // 2 rays. cosine-weighted hemisphere rays per pixel
float ps_rtx_ao_radius = 1.25f; // AO ray length (m)
float ps_rtx_ao_intensity = 2.0f; // stronger. AO contrast exponent
int ps_rtx_fog_debug = 0; // RTX: 1 T, 2 S, 3 locals, 4 visibility, 5 history, 6 light-path T, 20 GPU tests
int ps_rtx_fog_fixes = 255; // RTX: independent diagnostic bypass bits
float ps_rtx_fog_phase_g = 0.5f;
float ps_rtx_fog_torch = 0.25f; // RTX: direct player-light scattering only, never extinction or surface lighting
int ps_rtx_fog_denoiser = 0; // RTX: legacy surface-atlas experiment, diagnostic bypass only
int ps_rtx_fog_lights = 1; // RTX: local lights replace raster volumetric cones
float ps_rtx_fog_density = 0.1f; // RTX: multiplier of the medium's optical depth (1: the weather's visibility)
float ps_rtx_fog_lights_gain = 0.32f; // ~1/pi undoes the E = pi*C injection for lamps only, back to the brightness of the version the user liked; sun/moon keep pi
int ps_rtx_fog = 1; // the SSS fog's colour lit through the ray traced sun visibility grid (amount stays the weather's)
float ps_rtx_fog_sun = 0.3f; // strength of the sunlight scattered in the fog
float ps_rtx_fog_tint = 0.5f; // share of the weather fog colour's hue in the fog's light
float ps_rtx_fog_bright = 0.2f; // overall brightness of the fog's light
int ps_rtx_fog_shafts = 1; // the volumetric sun shafts are integrated in the fog's march (0: Atmospherics marches the grid ) // how much darker the fog is where the sun is blocked (scaled by the sun's share of daylight)
int ps_rtx_fog_no_screen = 1; // RTX: skip screen-space sunshafts and SSFX fog scattering while RT fog replaces them
int ps_rtx_legacy_gate = 1; // RTX: skip legacy HDAO/SSAO and r2_gi while RTAO/RTGI are active
int ps_rtx_gi_flora_rt = 1; // RTX: honest RT flora toggle (default 1 per user feedback: disables raster sky mix & baked vis + RT sky contrast)
int ps_rtx_rain = 1; // RTX: 1/4-res ray-traced rain sky exposure replacing the raster rain shadow map
int ps_rtx_particles = 1; // RTX: forward alpha-blend particle/rain classification & RT lighting hook
int ps_rtx_particles_lit = 1; // RTX: sun/DDGI/sky lighting on alpha-blend receiver particles
int ps_rtx_rain_lit = 1; // RTX: sun/DDGI/sky lighting on rain streaks
float ps_rtx_particles_gain = 1.0f; // RTX: particle lighting brightness multiplier
int ps_rtx_particles_lights = 1; // RTX: local lights & flashlight on forward particles and rain
int ps_rtx_ls = 1; // RTX: lighting studio grading in combine_1 (defaults reproduce GAMMA's tonemap exactly)
float ps_rtx_ls_ev = 0.f; // RTX: exposure compensation, EV
int ps_rtx_ls_tm = 0; // RTX: 0 GAMMA (normalized Reinhard), 1 AgX, 2 Khronos PBR Neutral
float ps_rtx_ls_white = 11.2f; // RTX: GAMMA tonemap white point (shoulder)
float ps_rtx_ls_contrast = 1.f; // RTX: scene contrast around mid grey 0.18, before the tonemap
float ps_rtx_ls_sat = 1.f; // RTX: saturation before the tonemap
float ps_rtx_ls_temp = 0.f; // RTX: white balance, -1 cold .. 1 warm
float ps_rtx_ls_tint = 0.f; // RTX: white balance, -1 green .. 1 magenta
int ps_rtx_ls_view = 0; // RTX: 0 final, 1 direct light only, 2 indirect/ambient only
float ps_rtx_ls_curve[8] = { 0.f, 1.f / 7, 2.f / 7, 3.f / 7, 4.f / 7, 5.f / 7, 6.f / 7, 1.f }; // RTX: display curve at x = i/7
float ps_rtx_gi_sky_cie = 0.f; // RTX: overcast (CIE) sky gradient in the GI rays, energy on a horizontal plane kept
int ps_rtx_gi_probe_sky = 0; // RTX: 1 the DDGI probe misses read the visible sky like the per-pixel GI (0: GAMMA ambient cubemap)
float ps_rtx_fog_haze = 0.f; // RTX: extra clear-air extinction, 1/m (aerial perspective in light weather)
int ps_rtx_particles_debug = 0; // RTX: paint lit receivers (magenta particles, cyan rain) to see the hook at a glance
float ps_rtx_foliage_glow = 0.f; // strength of the sunlight seen through a leaf toward the camera
int ps_rtx_foliage_trans = 1; // leaves and grass let part of the sun through in the ray traced shadows
float ps_rtx_foliage_trans_tree = 0.3f; // RTX: canopy shadows on non-foliage
float ps_rtx_foliage_trans_grass = 0.1f; // RTX: grass shadows on non-foliage
float ps_rtx_foliage_trans_self = 0.95f; // RTX: light reaching a foliage receiver
int ps_rtx_sun_vol = 1; // volumetric sun shafts read a ray traced visibility grid under rt_sun 1
float ps_rtx_ao_gi = 0.25f; // share of RTAO where per-pixel GI is valid (GI already shadows corners; 1 darkened them twice)

extern int ps_ssfx_is_underground;
extern Fvector4 ps_ssfx_terrain_offset;
extern Fvector4 ps_ssfx_terrain_quality;
extern Fvector4 ps_ssfx_lightsetup_1;
extern Fvector4 ps_ssfx_florafixes_2;

#ifdef USE_DX12
#include <dxcapi.h>
#include <DirectXMath.h>
#include <array>
#include <memory>
#include <string>
#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>
#ifdef XR_NRD_SDK
#pragma warning(push)
#pragma warning(disable : 4100 4201)
#include <NRD.h>
#pragma warning(pop)
#endif

namespace rtx
{
namespace
{
	// RTX: DLSS Ray Reconstruction denoises the lit image: the RT passes skip their own denoisers (temporal history
	// reset every frame, no spatial filter, no NRD) and trace at the render resolution (independent samples per pixel)
	bool rr_raw() { return g_rtx_rr_live && !Device.m_SecondViewport.IsSVPFrame(); }
	bool rr_full() { return rr_raw() && ps_rtx_rr_full != 0; }
	// RTX: the frame's shared primary hits (rt_primary_hits.hlsl): heap index for the env constants, valid this frame only
	u32 s_ph_srv = 0xFFFFFFFFu;
	u32 s_ph_frame = 0;
	u32 s_mat_screen_srv = 0xFFFFFFFFu, s_mat_screen_frame = 0, s_mat_debug_srv = 0xFFFFFFFFu;

	template <class T> void safe_release(T*& p)
	{
		if (p)
		{
			p->Release();
			p = nullptr;
		}
	}

	const UINT kMaskStatic = 0x01;
	const UINT kMaskTrees = 0x02;
	const UINT kMaskDyn = 0x04;
	const UINT kMaskGrass = 0x08;
	const UINT kMaskHud = 0x10; // hands and weapon, only for the shadow rays of HUD pixels
	// RTX: the HUD graph of this frame (hands, weapon, attachments), taken as it's drawn (the graph is cleared then)
	struct HudItem
	{
		dxRender_Visual* V;
		Fmatrix xform;
	};
	std::vector<HudItem> s_hud_items;
	std::vector<std::pair<u32, u32>> s_hud_texs; // RTX: base-texture heap index + GeomInfo flags of this frame's HUD models
	u32 s_hud_frame = u32(-1);
	u32 s_hud_tlas_frame = u32(-1); // the frame whose TLAS holds HUD instances (kMaskHud)
	const UINT kGeomDynBit = 0x800000u;
	const UINT kInstanceDyn = 0xFFFFFEu;
	const UINT kInstanceNoMat = 0xFFFFFFu;

	const UINT kGeomHasMat = 1u << 0;
	const UINT kGeomAlphaTest = 1u << 1;
	const UINT kGeomTwoSided = 1u << 2;
	const UINT kGeomTree = 1u << 3;
	const UINT kGeomGrass = 1u << 4;
	const UINT kGeomDyn = 1u << 5;
	const UINT kGeomUvShort = 1u << 6;
	const UINT kGeomUvF16 = 1u << 7;
	const UINT kGeomTerrain = 1u << 8; // pad/mat_id/alpha_ref bits carry the mask and 4 detail texture indices
	const UINT kGeomHasBump = 1u << 9; // RTX: pad = heap index of s_bump (gloss in .r); non-terrain only
	const UINT kGeomHasXmtl = 1u << 10; // RTX: mat_id = xmaterial (float) of the base texture, as the raster L_material.w
	const UINT kGeomEmissive = 1u << 27; // RTX: ShaderElement::flags.bEmissive (l_special)
	const UINT kGeomEmissivePda = 1u << 28; // RTX: modulated by pda_params.x (pda_display_factor)
	const UINT kGeomEmissiveWhite = 1u << 29; // RTX: uniform white emission (accum_emissivelel)

	// X-Ray's row vectors: world = p * M; DXR's 3x4 is world = T * p, so T is M transposed
	void write_instance_xform(D3D12_RAYTRACING_INSTANCE_DESC& d, const Fmatrix& m)
	{
		d.Transform[0][0] = m._11; d.Transform[0][1] = m._21; d.Transform[0][2] = m._31; d.Transform[0][3] = m._41;
		d.Transform[1][0] = m._12; d.Transform[1][1] = m._22; d.Transform[1][2] = m._32; d.Transform[1][3] = m._42;
		d.Transform[2][0] = m._13; d.Transform[2][1] = m._23; d.Transform[2][2] = m._33; d.Transform[2][3] = m._43;
	}

	//---------------------------------------------------------------------------------------------------------------
	// Device capabilities (checked once per device)

	ID3D12Device* s_caps_device = nullptr;
	bool s_supported = false;

	bool check_device()
	{
		ID3D12Device* d3d = HW.pDevice->Native();
		if (s_caps_device == d3d)
			return s_supported;
		s_caps_device = d3d;
		s_supported = false;

		ID3D12Device5* d5 = nullptr;
		if (FAILED(d3d->QueryInterface(IID_PPV_ARGS(&d5))))
		{
			Msg("! RTX: ID3D12Device5 not available, no DXR");
			return false;
		}
		d5->Release();

		D3D12_FEATURE_DATA_D3D12_OPTIONS5 o5 = {};
		d3d->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5, &o5, sizeof(o5));
		D3D12_FEATURE_DATA_SHADER_MODEL sm = { D3D_SHADER_MODEL_6_6 };
		if (FAILED(d3d->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &sm, sizeof(sm))))
			sm.HighestShaderModel = D3D_SHADER_MODEL_5_1;
		D3D12_FEATURE_DATA_D3D12_OPTIONS12 o12 = {};
		const bool has_o12 = SUCCEEDED(d3d->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS12, &o12, sizeof(o12)));
		D3D12_FEATURE_DATA_FEATURE_LEVELS fl = {};
		const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_12_0,
		                                     D3D_FEATURE_LEVEL_12_1, D3D_FEATURE_LEVEL_12_2 };
		fl.NumFeatureLevels = _countof(levels);
		fl.pFeatureLevelsRequested = levels;
		d3d->CheckFeatureSupport(D3D12_FEATURE_FEATURE_LEVELS, &fl, sizeof(fl));

		Msg("* RTX: raytracing tier %d.%d, shader model %d.%d, max feature level %x, enhanced barriers %d",
		    o5.RaytracingTier / 10, o5.RaytracingTier % 10, sm.HighestShaderModel >> 4, sm.HighestShaderModel & 0xf,
		    fl.MaxSupportedFeatureLevel, has_o12 ? o12.EnhancedBarriersSupported : -1);

		if (o5.RaytracingTier < D3D12_RAYTRACING_TIER_1_1)
		{
			Msg("! RTX: DXR tier 1.1 needed (inline ray tracing)");
			return false;
		}
		if (sm.HighestShaderModel < D3D_SHADER_MODEL_6_5)
		{
			Msg("! RTX: shader model 6.5 needed");
			return false;
		}
		s_supported = true;
		return true;
	}

	//---------------------------------------------------------------------------------------------------------------
	// DXC: HLSL from bin\rtx compiled at run time (rt_reload_shaders compiles again)

	HMODULE s_dxc = nullptr;
	DxcCreateInstanceProc s_dxc_create = nullptr;

	std::wstring exe_dir()
	{
		wchar_t path[MAX_PATH] = {};
		GetModuleFileNameW(nullptr, path, MAX_PATH);
		std::wstring p(path);
		return p.substr(0, p.find_last_of(L"\\/") + 1);
	}

	bool load_dxc()
	{
		if (s_dxc_create)
			return true;
		const std::wstring dll = exe_dir() + L"dxcompiler.dll";
		s_dxc = LoadLibraryW(dll.c_str());
		if (s_dxc)
			s_dxc_create = (DxcCreateInstanceProc)GetProcAddress(s_dxc, "DxcCreateInstance");
		if (!s_dxc_create)
			Msg("! RTX: can't load %S (and dxil.dll next to it)", dll.c_str());
		return s_dxc_create != nullptr;
	}

	// The DXIL of file (bin\rtx\<file>), entry main, or null with the errors in the log
	ID3DBlob* compile(const wchar_t* file, const wchar_t* profile)
	{
		if (!load_dxc())
			return nullptr;
		const std::wstring path = exe_dir() + L"rtx\\" + file;
		IDxcUtils* utils = nullptr;
		IDxcCompiler3* compiler = nullptr;
		IDxcBlobEncoding* source = nullptr;
		IDxcResult* result = nullptr;
		ID3DBlob* out = nullptr;
		if (SUCCEEDED(s_dxc_create(CLSID_DxcUtils, IID_PPV_ARGS(&utils))) &&
		    SUCCEEDED(s_dxc_create(CLSID_DxcCompiler, IID_PPV_ARGS(&compiler))))
		{
			if (FAILED(utils->LoadFile(path.c_str(), nullptr, &source)))
				Msg("! RTX: can't read %S", path.c_str());
			else
			{
				DxcBuffer buf = { source->GetBufferPointer(), source->GetBufferSize(), DXC_CP_ACP };
				const std::wstring inc = exe_dir() + L"rtx";
				// RTX: the SHaRC headers use float16_t (native 16-bit types)
				const bool fp16 = wcsncmp(file, L"rt_sharc", 8) == 0 || wcscmp(file, L"rt_gip.hlsl") == 0 ||
				                  wcscmp(file, L"rt_hud_gi.hlsl") == 0 || wcscmp(file, L"rt_rain.hlsl") == 0 ||
				                  wcscmp(file, L"rt_sky_up.hlsl") == 0;
				LPCWSTR args[] = { file, L"-E", L"main", L"-T", profile, L"-HV", L"2021", L"-O3", L"-Zpr", L"-I", inc.c_str(), L"-enable-16bit-types" };
				IDxcIncludeHandler* includes = nullptr;
				utils->CreateDefaultIncludeHandler(&includes);
				HRESULT hr = compiler->Compile(&buf, args, _countof(args) - (fp16 ? 0 : 1), includes, IID_PPV_ARGS(&result));
				safe_release(includes);
				HRESULT status = E_FAIL;
				if (SUCCEEDED(hr))
					result->GetStatus(&status);
				IDxcBlobUtf8* errors = nullptr;
				if (result)
					result->GetOutput(DXC_OUT_ERRORS, IID_PPV_ARGS(&errors), nullptr);
				if (errors && errors->GetStringLength())
					Msg("%s RTX: %S: %s", SUCCEEDED(status) ? "~" : "!", file, errors->GetStringPointer());
				safe_release(errors);
				if (SUCCEEDED(status))
				{
					IDxcBlob* obj = nullptr;
					if (SUCCEEDED(result->GetOutput(DXC_OUT_OBJECT, IID_PPV_ARGS(&obj), nullptr)) && obj &&
					    SUCCEEDED(D3DCreateBlob(obj->GetBufferSize(), &out)))
						memcpy(out->GetBufferPointer(), obj->GetBufferPointer(), obj->GetBufferSize());
					safe_release(obj);
				}
			}
		}
		safe_release(result);
		safe_release(source);
		safe_release(compiler);
		safe_release(utils);
		return out;
	}

	//---------------------------------------------------------------------------------------------------------------
	// The compute passes: one root signature (b0: 48 constants, t0: the TLAS, u0: the output, t1: rt_Position), a
	// pipeline per shader

	const UINT kConstants = 48;
	ID3D12RootSignature* s_root = nullptr;
	ID3D12PipelineState* s_pso = nullptr; // rt_debug.hlsl
	bool s_shader_failed = false;
	ID3D12PipelineState* s_sun_pso = nullptr; // rt_sun_shadow.hlsl
	bool s_sun_failed = false;
	ID3D12PipelineState* s_sun_temp_pso = nullptr; // rt_sun_temporal.hlsl
	bool s_sun_temp_failed = false;
	ID3D12PipelineState* s_sun_spat_pso = nullptr; // rt_sun_spatial.hlsl
	bool s_sun_spat_failed = false;
	ID3D12RootSignature* s_skin_root = nullptr;
	ID3D12PipelineState* s_skin_pso = nullptr; // rt_skin.hlsl
	bool s_skin_failed = false;
	ID3D12RootSignature* s_wind_root = nullptr;
	ID3D12PipelineState* s_wind_tree_pso = nullptr; // rt_wind_tree.hlsl
	bool s_wind_tree_failed = false;
	ID3D12PipelineState* s_wind_grass_pso = nullptr; // rt_wind_grass.hlsl
	bool s_wind_grass_failed = false;
	ID3D12PipelineState* s_gi_trace_pso = nullptr; // rt_gi_trace.hlsl
	bool s_gi_trace_failed = false;
	ID3D12PipelineState* s_gi_irr_pso = nullptr; // rt_gi_update_irr.hlsl
	bool s_gi_irr_failed = false;
	ID3D12PipelineState* s_gi_dist_pso = nullptr; // rt_gi_update_dist.hlsl
	bool s_gi_dist_failed = false;

	bool create_root()
	{
		if (s_root)
			return true;
		ID3D12Device* d3d = HW.pDevice->Native();
		{
			// b0 constants (48 DWORDs), t0 TLAS, u0 output (table), t1 rt_Position (table), t2 geom infos, b1 env CBV;
			// s0 linear wrap; the shaders index the view heap directly (SM 6.6) for vertex/index buffers, textures and skies
			D3D12_DESCRIPTOR_RANGE1 range = { D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0, 0, D3D12_DESCRIPTOR_RANGE_FLAG_DESCRIPTORS_VOLATILE, 0 };
			D3D12_DESCRIPTOR_RANGE1 srv_range = { D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 1, 0, D3D12_DESCRIPTOR_RANGE_FLAG_DESCRIPTORS_VOLATILE, 0 };
			D3D12_ROOT_PARAMETER1 p[6] = {};
			p[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
			p[0].Constants = { 0, 0, kConstants };
			p[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
			p[1].Descriptor = { 0, 0, D3D12_ROOT_DESCRIPTOR_FLAG_NONE };
			p[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
			p[2].DescriptorTable = { 1, &range };
			p[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
			p[3].DescriptorTable = { 1, &srv_range };
			p[4].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
			p[4].Descriptor = { 2, 0, D3D12_ROOT_DESCRIPTOR_FLAG_NONE };
			p[5].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
			p[5].Descriptor = { 1, 0, D3D12_ROOT_DESCRIPTOR_FLAG_NONE };
			D3D12_STATIC_SAMPLER_DESC smp = {};
			smp.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
			smp.AddressU = smp.AddressV = smp.AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
			smp.MaxLOD = D3D12_FLOAT32_MAX;
			smp.ShaderRegister = 0;
			smp.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
			D3D12_VERSIONED_ROOT_SIGNATURE_DESC rs = {};
			rs.Version = D3D_ROOT_SIGNATURE_VERSION_1_1;
			rs.Desc_1_1 = { _countof(p), p, 1, &smp, D3D12_ROOT_SIGNATURE_FLAG_CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED };
			ID3DBlob* blob = nullptr;
			ID3DBlob* err = nullptr;
			HRESULT hr = D3D12SerializeVersionedRootSignature(&rs, &blob, &err);
			if (SUCCEEDED(hr))
				hr = d3d->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&s_root));
			if (FAILED(hr))
				Msg("! RTX: root signature failed (0x%08x) %s", hr, err ? (const char*)err->GetBufferPointer() : "");
			safe_release(blob);
			safe_release(err);
		}
		return s_root != nullptr;
	}

	// A compute pipeline of bin\rtx\<file> on the shared root signature; failed: not tried again until
	// rt_reload_shaders
	bool create_pipeline(const wchar_t* file, ID3D12PipelineState*& pso, bool& failed)
	{
		if (pso)
			return true;
		if (failed)
			return false;
		failed = true;
		if (!create_root())
			return false;
		ID3DBlob* cs = compile(file, L"cs_6_6");
		if (!cs)
			return false;
		D3D12_COMPUTE_PIPELINE_STATE_DESC pd = {};
		pd.pRootSignature = s_root;
		pd.CS = { cs->GetBufferPointer(), cs->GetBufferSize() };
		const HRESULT hr = HW.pDevice->Native()->CreateComputePipelineState(&pd, IID_PPV_ARGS(&pso));
		cs->Release();
		if (FAILED(hr))
		{
			Msg("! RTX: compute pipeline of %S failed (0x%08x)", file, hr);
			return false;
		}
		Msg("* RTX: %S compiled (cs_6_6)", file);
		failed = false;
		return true;
	}

	bool create_pipeline() { return create_pipeline(L"rt_debug.hlsl", s_pso, s_shader_failed); }

	bool create_skin_pipeline()
	{
		if (s_skin_pso)
			return true;
		if (s_skin_failed)
			return false;
		s_skin_failed = true;
		ID3D12Device* d3d = HW.pDevice->Native();
		if (!s_skin_root)
		{
			// b0 constants (6 DWORDs), t0 raw VB, t1 bone float4s, u0 skinned float3 positions
			D3D12_ROOT_PARAMETER1 p[4] = {};
			p[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
			p[0].Constants = { 0, 0, 6 };
			p[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
			p[1].Descriptor = { 0, 0, D3D12_ROOT_DESCRIPTOR_FLAG_NONE };
			p[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
			p[2].Descriptor = { 1, 0, D3D12_ROOT_DESCRIPTOR_FLAG_NONE };
			p[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
			p[3].Descriptor = { 0, 0, D3D12_ROOT_DESCRIPTOR_FLAG_NONE };
			D3D12_VERSIONED_ROOT_SIGNATURE_DESC rs = {};
			rs.Version = D3D_ROOT_SIGNATURE_VERSION_1_1;
			rs.Desc_1_1 = { _countof(p), p, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE };
			ID3DBlob* blob = nullptr;
			ID3DBlob* err = nullptr;
			HRESULT hr = D3D12SerializeVersionedRootSignature(&rs, &blob, &err);
			if (SUCCEEDED(hr))
				hr = d3d->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&s_skin_root));
			if (FAILED(hr))
				Msg("! RTX: skin root signature failed (0x%08x) %s", hr, err ? (const char*)err->GetBufferPointer() : "");
			safe_release(blob);
			safe_release(err);
			if (!s_skin_root)
				return false;
		}
		ID3DBlob* cs = compile(L"rt_skin.hlsl", L"cs_6_6");
		if (!cs)
			return false;
		D3D12_COMPUTE_PIPELINE_STATE_DESC pd = {};
		pd.pRootSignature = s_skin_root;
		pd.CS = { cs->GetBufferPointer(), cs->GetBufferSize() };
		const HRESULT hr = d3d->CreateComputePipelineState(&pd, IID_PPV_ARGS(&s_skin_pso));
		cs->Release();
		if (FAILED(hr))
		{
			Msg("! RTX: compute pipeline of rt_skin.hlsl failed (0x%08x)", hr);
			return false;
		}
		Msg("* RTX: rt_skin.hlsl compiled (cs_6_6)");
		s_skin_failed = false;
		return true;
	}

	bool create_wind_root()
	{
		if (s_wind_root)
			return true;
		ID3D12Device* d3d = HW.pDevice->Native();
		// b0 constants (36 DWORDs), t0 src buffer, t1 aux buffer, u0 out buffer, u1 probe buffer; s0 linear wrap;
		// ResourceDescriptorHeap indexed directly for fx\wind_wave
		D3D12_ROOT_PARAMETER1 p[5] = {};
		p[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
		p[0].Constants = { 0, 0, 36 };
		p[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
		p[1].Descriptor = { 0, 0, D3D12_ROOT_DESCRIPTOR_FLAG_NONE };
		p[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
		p[2].Descriptor = { 1, 0, D3D12_ROOT_DESCRIPTOR_FLAG_NONE };
		p[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
		p[3].Descriptor = { 0, 0, D3D12_ROOT_DESCRIPTOR_FLAG_NONE };
		p[4].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
		p[4].Descriptor = { 1, 0, D3D12_ROOT_DESCRIPTOR_FLAG_NONE };
		D3D12_STATIC_SAMPLER_DESC smp = {};
		smp.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
		smp.AddressU = smp.AddressV = smp.AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
		smp.MaxLOD = D3D12_FLOAT32_MAX;
		smp.ShaderRegister = 0;
		smp.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
		D3D12_VERSIONED_ROOT_SIGNATURE_DESC rs = {};
		rs.Version = D3D_ROOT_SIGNATURE_VERSION_1_1;
		rs.Desc_1_1 = { _countof(p), p, 1, &smp, D3D12_ROOT_SIGNATURE_FLAG_CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED };
		ID3DBlob* blob = nullptr;
		ID3DBlob* err = nullptr;
		HRESULT hr = D3D12SerializeVersionedRootSignature(&rs, &blob, &err);
		if (SUCCEEDED(hr))
			hr = d3d->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&s_wind_root));
		if (FAILED(hr))
			Msg("! RTX: wind root signature failed (0x%08x) %s", hr, err ? (const char*)err->GetBufferPointer() : "");
		safe_release(blob);
		safe_release(err);
		return s_wind_root != nullptr;
	}

	bool create_wind_pipeline(const wchar_t* file, ID3D12PipelineState*& pso, bool& failed)
	{
		if (pso)
			return true;
		if (failed)
			return false;
		failed = true;
		if (!create_wind_root())
			return false;
		ID3DBlob* cs = compile(file, L"cs_6_6");
		if (!cs)
			return false;
		D3D12_COMPUTE_PIPELINE_STATE_DESC pd = {};
		pd.pRootSignature = s_wind_root;
		pd.CS = { cs->GetBufferPointer(), cs->GetBufferSize() };
		const HRESULT hr = HW.pDevice->Native()->CreateComputePipelineState(&pd, IID_PPV_ARGS(&pso));
		cs->Release();
		if (FAILED(hr))
		{
			Msg("! RTX: compute pipeline of %S failed (0x%08x)", file, hr);
			return false;
		}
		Msg("* RTX: %S compiled (cs_6_6)", file);
		failed = false;
		return true;
	}

	//---------------------------------------------------------------------------------------------------------------
	// The level scene: built once per level from all the static visuals (not the camera's view), released with the
	// level. Static geometry is in world space: one BLAS per vertex/index buffer pair, its visuals as geometries,
	// one identity instance each (mask kMaskStatic). Trees: one BLAS per distinct mesh range, an instance per tree
	// with its transform (mask kMaskTrees). The BLAS read the level's own buffers (positions FLOAT3 at the declared
	// offset); nothing is copied.

	ID3D12Resource* create_buffer(u64 size, D3D12_HEAP_TYPE heap, D3D12_RESOURCE_FLAGS flags, D3D12_RESOURCE_STATES state)
	{
		D3D12_HEAP_PROPERTIES hp = { heap };
		D3D12_RESOURCE_DESC d = {};
		d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
		d.Width = size;
		d.Height = d.DepthOrArraySize = d.MipLevels = 1;
		d.SampleDesc.Count = 1;
		d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
		d.Flags = flags;
		ID3D12Resource* r = nullptr;
		if (FAILED(HW.pDevice->Native()->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, state, nullptr, IID_PPV_ARGS(&r))))
			Msg("! RTX: buffer of %llu bytes failed", size);
		return r;
	}

	struct VBInfo
	{
		u32 stride = 0;
		u32 pos_offset = 0;
		bool ok = false;
		u32 uv_offset = 0;
		bool has_uv = false;
		u32 uv_type = 0; // 0: float2/3/4, 1: short2/4, 2: float16_2/4
		bool uv_short = false; // legacy alias for wind (TEXCOORD0 as SHORT2/SHORT4)
	};

	// Geometry material & buffer info (matches rt_common.hlsli GeomInfo, 64 bytes)
	struct GeomInfo
	{
		u32 vb = 0xFFFFFFFFu;
		u32 ib = 0xFFFFFFFFu;
		u32 tex = 0xFFFFFFFFu;
		u32 flags = 0;
		u32 vb_offset = 0;
		u32 stride = 0;
		u32 uv_offset = 0;
		u32 ib_offset = 0;
		u32 pos_vb = 0xFFFFFFFFu;
		u32 pos_vb_offset = 0;
		u32 pos_stride = 0;
		u32 pos_offset = 0;
		float alpha_ref = 0.5f;
		float uv_scale = 0.f;
		u32 mat_id = 0;
		u32 pad = 0;
	};
	static_assert(sizeof(GeomInfo) == 64, "GeomInfo size must match rt_common.hlsli");

	// Shared weather/sun/GI constants (b1, matches rt_common.hlsli EnvCB, 256-byte aligned for CBV)
	struct EnvConstants
	{
		float to_sun[3];
		float sun_max_dist;
		float sun_color_lin[3];
		float sun_shadow_bias;
		float env_color_lin[3];
		float env_weight;
		float amb_color_lin[3];
		float sun_depth_bias;
		float sky_tint[3];
		u32 dyn_geoms_srv;
		u32 sky0_srv;
		u32 sky1_srv;
		u32 env0_srv;
		u32 env1_srv;
		float tonemap_scale;
		u32 env_frame;
		float sky_rotation;
		u32 is_underground;
		int gi_origin0[3];
		u32 gi_irr_srv;
		int gi_origin1[3];
		u32 gi_dist_srv;
		float gi_spacing0;
		float gi_spacing1;
		u32 gi_state_srv;
		u32 gi_enabled;
		float gi_intensity;
		u32 gi_color_gbuf_srv;
		float wetness;
		float rain_density;
		u32 ao_srv;
		u32 env_pad0[3];
		float gi_cam[3]; // RTX: camera-centred cascade blending
		u32 gi_lights_srv; // RTX
		u32 gi_lights_base;
		u32 gi_lights_count;
		float gi_lights_scale;
		u32 rr_flags; // RTX: bit 0: DLSS Ray Reconstruction, white-noise sampling (rt_rr_white)
		u32 prim_hits_srv; // RTX: shared primary hits of this frame, 0xFFFFFFFF: each pass traces its own
		u32 mat_classes_srv;
		u32 mat_enabled;
		float mat_detail;
		u32 mat_screen_srv;
		u32 mat_refl_debug;
		u32 mat_debug_srv;
		u32 mat_metal; // RTX: bit 0 metal recipes, bit 1 also on the HUD
		// RTX: unified light grid + emission + ReSTIR (bytes 256..511)
		float light_grid_origin[3];
		float light_grid_cell;
		u32 light_grid_dims[3];
		u32 light_grid_active;
		u32 light_grid_counts_srv;
		u32 light_grid_offsets_srv;
		u32 light_grid_indices_srv;
		u32 lights_total_count;
		u32 area_emitters_srv;
		u32 area_cdf_srv;
		u32 area_count;
		u32 area_hash_srv;
		float emissive_scale;
		float emissive_pda;
		u32 area_hash_base;
		u32 area_pad;
		float v2w0[4];
		float v2w1[4];
		float v2w2[4];
		float restir_pbr[4];
		float sky_cie; // RTX
		u32 probe_sky_vis; // RTX
		u32 env_pad510[2];
		u32 env_pad512[24];
	};
	static_assert(sizeof(EnvConstants) == 512, "EnvConstants must be 512 bytes for root CBV");

	static constexpr u32 kLightFlagSpot = 1u << 0;
	static constexpr u32 kLightFlagArea = 1u << 1;
	static constexpr u32 kLightFlagHud = 1u << 2;
	static constexpr u32 kLightFlagShadow = 1u << 3;
	static constexpr u32 kLightFlagHasProj = 1u << 4;
	static constexpr u32 kLightFlagRestir = 1u << 5;
	static constexpr u32 kLightFlagVolumetric = 1u << 6;

	// RTX: local lights for GI / reflection / fog / ReSTIR, one block per env ring slot
	struct GILightGPU
	{
		float pos[3];
		float range_rsq;
		float dir[3];
		float cos_half;
		float color[3];
		float cos_full;
		float haze;
		float haze_range;
		u32 player;
		u32 gi_enabled;
		float range;
		float radius;
		float exclude;
		u32 flags;
		u32 proj_srv;
		u32 aux_idx;
		float power;
		u32 pad;
	};
	static_assert(sizeof(GILightGPU) == 96, "GILightGPU must match GILight in rt_common.hlsli");
	const u32 kGILightsMax = 64;
	const u32 kLightsMax = 1024;

	struct GIProbeTask
	{
		float base_world_pos[3];
		u32 packed;
		float spacing;
		float pad[3];
	};
	static_assert(sizeof(GIProbeTask) == 32, "GIProbeTask must be 32 bytes");

	// A view in the static range of the context's shader-visible heap, by its heap index
	struct StaticView
	{
		D3D12_CPU_DESCRIPTOR_HANDLE cpu = {};
		u32 index = 0;
	};

	u32 heap_index(D3D12_CPU_DESCRIPTOR_HANDLE cpu)
	{
		ID3D12DescriptorHeap* heap = HW.pContext->ShaderVisibleHeap();
		const UINT inc = HW.pDevice->Native()->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
		return u32((cpu.ptr - heap->GetCPUDescriptorHandleForHeapStart().ptr) / inc);
	}

	bool alloc_view(StaticView& v)
	{
		D3D12_GPU_DESCRIPTOR_HANDLE gpu;
		if (!HW.pContext->AllocStaticDescriptor(&v.cpu, &gpu))
			return false;
		v.index = heap_index(v.cpu);
		return true;
	}

	void raw_buffer_view(ID3D12Resource* buf, D3D12_CPU_DESCRIPTOR_HANDLE cpu)
	{
		D3D12_SHADER_RESOURCE_VIEW_DESC d = {};
		d.Format = DXGI_FORMAT_R32_TYPELESS;
		d.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
		d.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
		d.Buffer.NumElements = UINT(buf->GetDesc().Width / 4);
		d.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_RAW;
		HW.pDevice->Native()->CreateShaderResourceView(buf, &d, cpu);
	}

	void struct_buffer_view(ID3D12Resource* buf, UINT count, UINT stride, D3D12_CPU_DESCRIPTOR_HANDLE cpu)
	{
		D3D12_SHADER_RESOURCE_VIEW_DESC d = {};
		d.Format = DXGI_FORMAT_UNKNOWN;
		d.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
		d.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
		d.Buffer.FirstElement = 0;
		d.Buffer.NumElements = _max(count, 1u);
		d.Buffer.StructureByteStride = stride;
		d.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_NONE;
		HW.pDevice->Native()->CreateShaderResourceView(buf, &d, cpu);
	}

	void struct_buffer_uav(ID3D12Resource* buf, UINT count, UINT stride, D3D12_CPU_DESCRIPTOR_HANDLE cpu)
	{
		D3D12_UNORDERED_ACCESS_VIEW_DESC u = {};
		u.Format = DXGI_FORMAT_UNKNOWN;
		u.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
		u.Buffer.FirstElement = 0;
		u.Buffer.NumElements = _max(count, 1u);
		u.Buffer.StructureByteStride = stride;
		u.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_NONE;
		HW.pDevice->Native()->CreateUnorderedAccessView(buf, nullptr, &u, cpu);
	}

	DXGI_FORMAT srv_format(DXGI_FORMAT f)
	{
		switch (f)
		{
		case DXGI_FORMAT_BC1_TYPELESS: return DXGI_FORMAT_BC1_UNORM;
		case DXGI_FORMAT_BC2_TYPELESS: return DXGI_FORMAT_BC2_UNORM;
		case DXGI_FORMAT_BC3_TYPELESS: return DXGI_FORMAT_BC3_UNORM;
		case DXGI_FORMAT_BC7_TYPELESS: return DXGI_FORMAT_BC7_UNORM;
		case DXGI_FORMAT_R8G8B8A8_TYPELESS: return DXGI_FORMAT_R8G8B8A8_UNORM;
		case DXGI_FORMAT_B8G8R8A8_TYPELESS: return DXGI_FORMAT_B8G8R8A8_UNORM;
		default: return f;
		}
	}

	void texture_view(ID3D12Resource* tex, D3D12_CPU_DESCRIPTOR_HANDLE cpu, bool cube = false)
	{
		if (!tex)
		{
			D3D12_SHADER_RESOURCE_VIEW_DESC d = {};
			d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
			d.ViewDimension = cube ? D3D12_SRV_DIMENSION_TEXTURECUBE : D3D12_SRV_DIMENSION_TEXTURE2D;
			d.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
			if (cube)
				d.TextureCube.MipLevels = 1;
			else
				d.Texture2D.MipLevels = 1;
			HW.pDevice->Native()->CreateShaderResourceView(nullptr, &d, cpu);
			return;
		}
		const D3D12_RESOURCE_DESC rd = tex->GetDesc();
		D3D12_SHADER_RESOURCE_VIEW_DESC d = {};
		d.Format = srv_format(rd.Format);
		d.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
		if (cube && rd.DepthOrArraySize == 6)
		{
			d.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
			d.TextureCube.MipLevels = UINT(-1);
		}
		else if (rd.DepthOrArraySize > 6 && (rd.DepthOrArraySize % 6) == 0)
		{
			d.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBEARRAY;
			d.TextureCubeArray.MipLevels = UINT(-1);
			d.TextureCubeArray.NumCubes = rd.DepthOrArraySize / 6;
		}
		else
		{
			d.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
			d.Texture2D.MipLevels = UINT(-1);
		}
		HW.pDevice->Native()->CreateShaderResourceView(tex, &d, cpu);
	}

	// A texture the scene reads: its view follows the texture's surface (texture streaming replaces it)
	struct LeafTexture
	{
		ref_texture tex;
		StaticView view;
		dx12::Resource* held = nullptr;   // AddRef'd surface kept alive while scene_views/GPU reads it
		ID3D12Resource* native = nullptr; // what the view was made for
		bool used_in_alpha = false;       // needed during rt_sun_shadow even when debug_view == 0
	};

	// Everything the recorded build needs, kept alive until the worker has recorded it
	struct BuildBatch
	{
		struct Blas
		{
			std::vector<D3D12_RAYTRACING_GEOMETRY_DESC> geoms;
			std::vector<GeomInfo> geom_infos;
			ID3D12Resource* result = nullptr;
		};
		std::vector<Blas> blas;
		std::vector<dx12::Resource*> inputs; // the level's VB/IB (AddRef'd), moved to NON_PIXEL_SHADER_RESOURCE
		ID3D12Resource* scratch = nullptr;
		ID3D12Resource* instances = nullptr;
		ID3D12Resource* tlas = nullptr;
		UINT instance_count = 0;
		~BuildBatch()
		{
			for (dx12::Resource* r : inputs)
				r->Release();
		}
	};

	struct DynBlas
	{
		ID3D12Resource* blas = nullptr;
		dx12::Resource* vb = nullptr; // AddRef'd: kept alive until evicted or level_unload
		dx12::Resource* ib = nullptr;
		u64 last_gen = 0;
	};

	struct SkinObject
	{
		ID3D12Resource* out_pos = nullptr; // float3 model-space positions written by rt_skin.hlsl
		StaticView out_pos_srv = {};
		bool out_pos_srv_alloc = false;
		u64 out_pos_bytes = 0;
		D3D12_RESOURCE_STATES pos_state = D3D12_RESOURCE_STATE_COMMON;
		ID3D12Resource* blas = nullptr;
		std::vector<std::array<u64, 5>> sig; // (vb, ib, vBase, ibase, icount) per skinned child
		std::vector<D3D12_RAYTRACING_GEOMETRY_DESC> geoms;
		std::vector<dx12::Resource*> refs; // AddRef'd VB/IB kept alive while this entry exists
		u64 build_scratch = 0;
		u64 update_scratch = 0;
		u32 refit_count = 0;
		bool blas_built = false;
		u64 last_gen = 0;

		void release_resources()
		{
			safe_release(out_pos);
			if (out_pos_srv_alloc && HW.pContext)
				HW.pContext->FreeStaticDescriptor(out_pos_srv.cpu);
			out_pos_srv = {};
			out_pos_srv_alloc = false;
			safe_release(blas);
			for (dx12::Resource* r : refs)
				if (r)
					r->Release();
			refs.clear();
			sig.clear();
			geoms.clear();
			out_pos_bytes = build_scratch = update_scratch = 0;
			pos_state = D3D12_RESOURCE_STATE_COMMON;
			blas_built = false;
		}
	};

	struct GrassType
	{
		D3D12_GPU_VIRTUAL_ADDRESS blas_va = 0;
		u32 instance_id = 0xFFFFFF;
		float height = 0.f;
	};

	struct TreeWindSource
	{
		u32 base_inst_idx = 0;
		u32 base_geom_idx = 0xFFFFFF;
		dx12::Resource* vb = nullptr;
		dx12::Resource* ib = nullptr;
		u32 vbase = 0;
		u32 vcount = 0;
		u32 ibase = 0;
		u32 icount = 0;
		u32 stride = 0;
		u32 pos_offset = 0;
		u32 uv_offset = 0;
		bool uv_short = false;
		u32 wind_mode = 0; // 1 = trunk, 2 = branch
		u32 instance_id = 0xFFFFFF;
		Fmatrix xform = Fidentity;
		Fvector center = { 0.f, 0.f, 0.f };
		float radius = 0.f;
	};

	struct TreeWindObject
	{
		ID3D12Resource* out_pos = nullptr; // world-space float3 positions written by rt_wind_tree.hlsl
		StaticView out_pos_srv = {};
		bool out_pos_srv_alloc = false;
		u64 out_pos_bytes = 0;
		D3D12_RESOURCE_STATES pos_state = D3D12_RESOURCE_STATE_COMMON;
		ID3D12Resource* blas = nullptr;
		D3D12_RAYTRACING_GEOMETRY_DESC geom = {};
		u64 build_scratch = 0;
		u64 update_scratch = 0;
		u32 refit_count = 0;
		bool blas_built = false;
		bool built_updatable = false; // RTX: built with ALLOW_UPDATE (refits allowed); rt_wind_rebuild 0 builds without
		u64 last_gen = 0;

		void release_resources()
		{
			safe_release(out_pos);
			if (out_pos_srv_alloc && HW.pContext)
				HW.pContext->FreeStaticDescriptor(out_pos_srv.cpu);
			out_pos_srv = {};
			out_pos_srv_alloc = false;
			safe_release(blas);
			out_pos_bytes = build_scratch = update_scratch = 0;
			pos_state = D3D12_RESOURCE_STATE_COMMON;
			blas_built = false;
		}
	};

	struct BufferView
	{
		dx12::Resource* res = nullptr; // AddRef'd
		StaticView view = {};
		bool alpha_used = false;       // needed during rt_sun_shadow
	};

	struct VisMatCache
	{
		GeomInfo gi = {};
		bool ok = false;
		u32 reason = 0; // 0 ok, 1 no_uv, 2 no_tex, 3 no_surf, 4 no_desc, 5 badfmt
	};

	// RTX: emissive mesh instances tracked as area light candidates
	struct AreaEmitterCPU
	{
		u32 blas_idx = 0;
		u32 local_geom_idx = 0;
		u32 inst_id = 0;
		u32 geom_idx = 0;
		u32 is_dyn = 0;
		u32 tri_count = 0;
		u32 cdf_offset = 0xFFFFFFFFu;
		u32 flags = 0;
		Fmatrix xform = Fidentity;
		Fvector center = { 0.f, 0.f, 0.f };
		float radius = 0.f;
		float total_area = 0.f;
	};

	struct AreaEmitterGPU
	{
		u32 geom_idx;
		u32 is_dyn;
		u32 tri_count;
		u32 cdf_offset;
		float xform_row0[4];
		float xform_row1[4];
		float xform_row2[4];
		float total_area;
		float est_power;
		u32 inst_id;
		u32 geom_local_idx;
	};
	static_assert(sizeof(AreaEmitterGPU) == 80, "AreaEmitterGPU must match HLSL");

	struct Scene
	{
		static const UINT kRing = 4; // upload instance/bone buffers in flight (matches dx12 kFrames + 1)

		std::vector<ID3D12Resource*> blas;
		ID3D12Resource* tlas = nullptr;
		u64 tlas_cap = 0;
		ID3D12Resource* scratch = nullptr;
		u64 scratch_cap = 0;
		ID3D12Resource* instances_ring[kRing] = {};
		u64 instances_cap[kRing] = {};
		ID3D12Resource* tlas_instances = nullptr; // default-heap TLAS instance descs (grass wind writes here)
		u64 tlas_instances_cap = 0;
		D3D12_RESOURCE_STATES tlas_instances_state = D3D12_RESOURCE_STATE_COMMON;
		ID3D12Resource* bones_ring[kRing] = {};
		u64 bones_cap[kRing] = {};
		u32 ring_idx = 0;
		std::vector<D3D12_RAYTRACING_INSTANCE_DESC> base_instances; // static + trees, copied before dynamic each frame
		std::map<std::array<u64, 5>, DynBlas> dyn_cache;
		std::map<u64, SkinObject> skin_cache; // keyed by CKinematics*
		u64 skin_gen = 0;
		bool tlas_has_dyn = false;
		u32 dyn_frame = u32(-1);
		bool ready = false;

		// Wind: SSFX detection, s_waves texture, near trees cache, GPU grass buffers
		bool wind_ssfx = false;
		LeafTexture wind_wave = {};
		bool wind_wave_alloc = false;
		std::vector<TreeWindSource> wind_trees;
		std::vector<dx12::Resource*> wind_refs; // AddRef'd tree VB/IBs kept alive until level_unload
		std::map<u32, TreeWindObject> tree_wind_cache; // keyed by base_inst_idx
		u64 wind_gen = 0;
		ID3D12Resource* wind_probe_buf = nullptr;
		ID3D12Resource* wind_probe_zero = nullptr;
		ID3D12Resource* wind_probe_rb[kRing] = {};
		bool wind_probe_pending[kRing] = {};
		u32 wind_probe_next_ms = 0;

		// Grass detail types and cached instances (rebuilt when camera moves/turns or periodically)
		const CDetailManager* grass_mgr = nullptr;
		ID3DVertexBuffer* grass_vb = nullptr;
		u32 grass_info_start = 0xFFFFFF;
		std::vector<GrassType> grass_types;
		std::vector<D3D12_RAYTRACING_INSTANCE_DESC> grass_instances;
		std::vector<float> grass_heights;
		ID3D12Resource* grass_base_buf = nullptr;
		ID3D12Resource* grass_heights_buf = nullptr;
		u64 grass_buf_cap = 0;
		D3D12_RESOURCE_STATES grass_base_state = D3D12_RESOURCE_STATE_COMMON;
		D3D12_RESOURCE_STATES grass_heights_state = D3D12_RESOURCE_STATE_COMMON;
		ID3D12Resource* grass_base_upload[kRing] = {};
		ID3D12Resource* grass_heights_upload[kRing] = {};
		u64 grass_upload_cap[kRing] = {};
		bool grass_gpu_dirty = true;
		Fvector grass_cam_pos = { 0, 0, 0 };
		Fvector grass_cam_dir = { 0, 0, 1 };
		u32 grass_update_frame = u32(-1);
		float grass_last_radius = 0.f;
		int grass_last_max = -1;
		bool grass_dirty = true;

		// Unified geometry/material table (t2 for static/trees/grass, dyn_geoms_ring for dynamic/skin/wind)
		ID3D12Resource* geom_base_buf = nullptr;
		std::vector<GeomInfo> base_geoms;
		ID3D12Resource* dyn_geoms_ring[kRing] = {};
		u64 dyn_geoms_cap[kRing] = {};
		StaticView dyn_geoms_srv[kRing] = {};
		bool dyn_geoms_srv_alloc[kRing] = {};
		u32 last_dyn_geoms_srv = 0xFFFFFFFFu;
		std::vector<BufferView> buffers;
		std::unordered_map<dx12::Resource*, u32> buf_map;
		std::vector<LeafTexture> textures;
		std::unordered_map<CTexture*, u32> tex_map;
		std::unordered_map<u64, VisMatCache> vis_mat_cache;

		// RTX: emissive area light sources and level triangle-area CDF buffer
		std::vector<AreaEmitterCPU> static_emitters;
		std::vector<AreaEmitterCPU> dyn_emitters;
		ID3D12Resource* area_cdf_buf = nullptr;
		StaticView area_cdf_srv = {};
		bool area_cdf_view = false;

		u32 stat_geom_total = 0;
		u32 stat_geom_static = 0;
		u32 stat_geom_trees = 0;
		u32 stat_geom_grass = 0;
		u32 stat_nomat_no_uv = 0;
		u32 stat_nomat_no_tex = 0;
		u32 stat_nomat_no_surf = 0;
		u32 stat_nomat_no_desc = 0;
		u32 stat_nomat_badfmt = 0;
		u64 stat_geom_table_bytes = 0;

		void release()
		{
			for (ID3D12Resource*& b : blas)
				safe_release(b);
			blas.clear();
			for (auto& kv : dyn_cache)
			{
				safe_release(kv.second.blas);
				if (kv.second.vb)
					kv.second.vb->Release();
				if (kv.second.ib)
					kv.second.ib->Release();
			}
			dyn_cache.clear();
			for (auto& kv : skin_cache)
				kv.second.release_resources();
			skin_cache.clear();
			skin_gen = 0;
			for (auto& kv : tree_wind_cache)
				kv.second.release_resources();
			tree_wind_cache.clear();
			wind_trees.clear();
			for (dx12::Resource* r : wind_refs)
				if (r)
					r->Release();
			wind_refs.clear();
			wind_gen = 0;
			wind_ssfx = false;
			if (wind_wave_alloc && HW.pContext)
				HW.pContext->FreeStaticDescriptor(wind_wave.view.cpu);
			wind_wave = {};
			wind_wave_alloc = false;
			safe_release(wind_probe_buf);
			safe_release(wind_probe_zero);
			for (UINT i = 0; i < kRing; ++i)
			{
				safe_release(wind_probe_rb[i]);
				wind_probe_pending[i] = false;
			}
			wind_probe_next_ms = 0;
			grass_mgr = nullptr;
			grass_vb = nullptr;
			grass_info_start = 0xFFFFFF;
			grass_types.clear();
			grass_instances.clear();
			grass_heights.clear();
			safe_release(grass_base_buf);
			safe_release(grass_heights_buf);
			grass_buf_cap = 0;
			grass_base_state = grass_heights_state = D3D12_RESOURCE_STATE_COMMON;
			for (UINT i = 0; i < kRing; ++i)
			{
				safe_release(grass_base_upload[i]);
				safe_release(grass_heights_upload[i]);
				grass_upload_cap[i] = 0;
			}
			grass_gpu_dirty = true;
			grass_update_frame = u32(-1);
			grass_dirty = true;
			safe_release(tlas);
			safe_release(scratch);
			safe_release(tlas_instances);
			tlas_instances_cap = 0;
			tlas_instances_state = D3D12_RESOURCE_STATE_COMMON;
			for (UINT i = 0; i < kRing; ++i)
			{
				safe_release(instances_ring[i]);
				instances_cap[i] = 0;
				safe_release(bones_ring[i]);
				bones_cap[i] = 0;
			}
			tlas_cap = scratch_cap = 0;
			ring_idx = 0;
			base_instances.clear();
			tlas_has_dyn = false;
			dyn_frame = u32(-1);
			safe_release(geom_base_buf);
			base_geoms.clear();
			for (UINT i = 0; i < kRing; ++i)
			{
				safe_release(dyn_geoms_ring[i]);
				dyn_geoms_cap[i] = 0;
				if (dyn_geoms_srv_alloc[i] && HW.pContext)
					HW.pContext->FreeStaticDescriptor(dyn_geoms_srv[i].cpu);
				dyn_geoms_srv[i] = {};
				dyn_geoms_srv_alloc[i] = false;
			}
			last_dyn_geoms_srv = 0xFFFFFFFFu;
			for (BufferView& b : buffers)
			{
				if (b.res)
					b.res->Release();
				if (HW.pContext)
					HW.pContext->FreeStaticDescriptor(b.view.cpu);
			}
			buffers.clear();
			buf_map.clear();
			for (LeafTexture& t : textures)
			{
				safe_release(t.held);
				if (HW.pContext)
					HW.pContext->FreeStaticDescriptor(t.view.cpu);
			}
			textures.clear();
			tex_map.clear();
			vis_mat_cache.clear();
			static_emitters.clear();
			dyn_emitters.clear();
			safe_release(area_cdf_buf);
			if (area_cdf_view && HW.pContext)
				HW.pContext->FreeStaticDescriptor(area_cdf_srv.cpu);
			area_cdf_srv = {};
			area_cdf_view = false;
			stat_geom_total = stat_geom_static = stat_geom_trees = stat_geom_grass = 0;
			stat_nomat_no_uv = stat_nomat_no_tex = stat_nomat_no_surf = stat_nomat_no_desc = stat_nomat_badfmt = 0;
			stat_geom_table_bytes = 0;
			ready = false;
		}
	};
	Scene s_scene;
	bool s_level_dirty = false; // a level was loaded: build its scene
	std::shared_ptr<BuildBatch> s_pending; // built by the next native pass

	void parse_decl(const D3DVERTEXELEMENT9* dcl, u32 explicit_stride, VBInfo& info)
	{
		info = {};
		if (!dcl)
			return;
		info.stride = explicit_stride ? explicit_stride : D3DXGetDeclVertexSize(dcl, 0);
		if (!info.stride)
			return;
		for (const D3DVERTEXELEMENT9* e = dcl; e->Stream != 0xFF; ++e)
		{
			if (e->Usage == D3DDECLUSAGE_POSITION && e->UsageIndex == 0 && e->Stream == 0)
			{
				info.ok = (e->Type == D3DDECLTYPE_FLOAT3 || e->Type == D3DDECLTYPE_FLOAT4);
				info.pos_offset = e->Offset;
			}
			if (e->Usage == D3DDECLUSAGE_TEXCOORD && e->UsageIndex == 0 && e->Stream == 0)
			{
				if (e->Type == D3DDECLTYPE_FLOAT2 || e->Type == D3DDECLTYPE_FLOAT3 || e->Type == D3DDECLTYPE_FLOAT4)
				{
					info.has_uv = true;
					info.uv_type = 0;
					info.uv_offset = e->Offset;
				}
				else if (e->Type == D3DDECLTYPE_SHORT2 || e->Type == D3DDECLTYPE_SHORT4)
				{
					info.has_uv = true;
					info.uv_type = 1;
					info.uv_short = (e->Offset & 3) == 0;
					info.uv_offset = e->Offset;
				}
				else if (e->Type == D3DDECLTYPE_FLOAT16_2 || e->Type == D3DDECLTYPE_FLOAT16_4)
				{
					info.has_uv = true;
					info.uv_type = 2;
					info.uv_offset = e->Offset;
				}
			}
		}
	}

	// Find base color texture of a visual's shader (slot 0 preferred; skips internal $ textures, bump, lightmaps, wind)
	CTexture* find_base_texture(const ref_shader& sh, bool skip_wind)
	{
		if (!sh._get())
			return nullptr;
		auto acceptable = [&](CTexture* tx) -> bool {
			LPCSTR name = tx ? *tx->cName : nullptr;
			if (!name || name[0] == '$' || strstr(name, "bump") || strstr(name, "lmap"))
				return false;
			if (skip_wind && strstr(name, "wind_wave"))
				return false;
			return true;
		};
		for (u32 ei = 0; ei < 2; ++ei)
		{
			if (!sh->E[ei]._get() || sh->E[ei]->passes.empty())
				continue;
			const SPass* pass = &*sh->E[ei]->passes[0];
			if (!pass->T._get())
				continue;
			for (const auto& slot : *pass->T)
			{
				if (slot.first == 0 && acceptable(slot.second._get()))
					return slot.second._get();
			}
			for (const auto& slot : *pass->T)
			{
				if (acceptable(slot.second._get()))
					return slot.second._get();
			}
		}
		return nullptr;
	}

	bool scene_buf_srv(dx12::Resource* r, bool alpha_used, u32& out_idx)
	{
		if (!r || !r->Native())
			return false;
		auto it = s_scene.buf_map.find(r);
		if (it != s_scene.buf_map.end())
		{
			if (alpha_used)
				s_scene.buffers[it->second].alpha_used = true;
			out_idx = s_scene.buffers[it->second].view.index;
			return true;
		}
		StaticView v;
		if (!alloc_view(v))
			return false;
		raw_buffer_view(r->Native(), v.cpu);
		r->AddRef();
		const u32 slot = u32(s_scene.buffers.size());
		s_scene.buffers.push_back({ r, v, alpha_used });
		s_scene.buf_map.emplace(r, slot);
		out_idx = v.index;
		return true;
	}

	// Returns: 0 = ok, 2 = no_tex, 3 = no_surf, 4 = no_desc
	u32 scene_tex_srv(CTexture* best, bool alpha_used, u32& out_idx)
	{
		if (!best)
			return 2;
		auto it = s_scene.tex_map.find(best);
		if (it != s_scene.tex_map.end())
		{
			if (alpha_used)
				s_scene.textures[it->second].used_in_alpha = true;
			out_idx = s_scene.textures[it->second].view.index;
			return 0;
		}
		dx12::Resource* surface = best->surface_get();
		if (!surface)
			return 3;
		if (!surface->Native() || surface->m_dimension != D3D11_RESOURCE_DIMENSION_TEXTURE2D)
		{
			surface->Release();
			return 3;
		}
		LeafTexture t;
		if (!alloc_view(t.view))
		{
			surface->Release();
			return 4;
		}
		texture_view(surface->Native(), t.view.cpu);
		t.tex = best;
		t.held = surface;
		t.native = surface->Native();
		t.used_in_alpha = alpha_used;
		const u32 slot = u32(s_scene.textures.size());
		s_scene.textures.push_back(t);
		s_scene.tex_map.emplace(best, slot);
		out_idx = t.view.index;
		return 0;
	}

	// RTX: level terrain splats 4 detail textures by a mask over a colour map (deffer_terrain_*: slot 0 colour map, 1 mask,
	// 2..5 details). The ray traced albedo reads the same layers (average colour of each detail by the mask) instead of the colour
	// map alone, which came out as flat grey-blue ground. The five heap indices ride in pad, mat_id and alpha_ref (no alpha test).
	bool fill_terrain_layers(const ref_shader& sh, GeomInfo& gi)
	{
		if (!sh._get())
			return false;
		for (u32 ei = 0; ei < 2; ++ei)
		{
			if (!sh->E[ei]._get() || sh->E[ei]->passes.empty())
				continue;
			const SPass* pass = &*sh->E[ei]->passes[0];
			if (!pass->T._get())
				continue;
			CTexture* mask = nullptr;
			CTexture* det[4] = {};
			for (const auto& slot : *pass->T)
			{
				CTexture* tx = slot.second._get();
				LPCSTR name = tx ? *tx->cName : nullptr;
				if (!name)
					continue;
				const size_t len = strlen(name);
				if (slot.first == 1 && len > 5 && !strcmp(name + len - 5, "_mask") && !strstr(name, "puddles"))
					mask = tx;
				else if (slot.first >= 2 && slot.first <= 5 && strstr(name, "detail\\") && !strstr(name, "bump") && !strstr(name, "height"))
					det[slot.first - 2] = tx;
			}
			if (!mask || !det[0] || !det[1] || !det[2] || !det[3])
				continue;
			u32 idx[5];
			if (scene_tex_srv(mask, false, idx[0]) || scene_tex_srv(det[0], false, idx[1]) || scene_tex_srv(det[1], false, idx[2]) ||
			    scene_tex_srv(det[2], false, idx[3]) || scene_tex_srv(det[3], false, idx[4]))
				return false;
			for (u32 k = 0; k < 5; ++k)
				if (idx[k] > 0xFFFFu)
					return false;
			gi.pad = idx[0] | (idx[1] << 16);
			gi.mat_id = idx[2] | (idx[3] << 16);
			memcpy(&gi.alpha_ref, &idx[4], sizeof(u32));
			gi.flags |= kGeomTerrain;
			return true;
		}
		return false;
	}

	// RTX: the legacy material of a non-terrain geometry for the reflection hits :
	// the bump texture (s_bump: gloss in .r, tangent normal in .wzy) and xmaterial of the base texture, which the raster
	// passes in L_material.w (r4.h apply_lmaterial) and Atmospherics turns into roughness, F0 and metalness.
	void fill_legacy_material(const ref_shader& sh, CTexture* base, GeomInfo& gi)
	{
		const float mtl = base ? base->m_material : 1.f;
		const float xmtl = (mtl < 5.f) ? (mtl + .5f) / 4.f : mtl;
		memcpy(&gi.mat_id, &xmtl, sizeof(float));
		gi.flags |= kGeomHasXmtl;
		if (!sh._get())
			return;
		for (u32 ei = 0; ei < 2; ++ei)
		{
			if (!sh->E[ei]._get() || sh->E[ei]->passes.empty())
				continue;
			const SPass* pass = &*sh->E[ei]->passes[0];
			if (!pass->T._get())
				continue;
			for (const auto& slot : *pass->T)
			{
				CTexture* tx = slot.second._get();
				LPCSTR name = tx ? *tx->cName : nullptr;
				if (!name || name[0] == '$' || strstr(name, "detail\\") || strchr(name, '#'))
					continue;
				const size_t len = strlen(name);
				if (len < 5 || strcmp(name + len - 5, "_bump"))
					continue;
				u32 idx;
				if (scene_tex_srv(tx, false, idx) == 0)
				{
					gi.pad = idx;
					gi.flags |= kGeomHasBump;
				}
				return;
			}
		}
	}

	#include "rt_materials_cpu.h"

	// Fill GeomInfo for a static/tree/rigid visual; returns reason (0 = full mat ok, >0 = missing material)
	u32 build_visual_geom_info(const ref_shader& sh, const IRender_Mesh* mesh, u32 ibase, const VBInfo& vi,
	                           float short_uv_scale, u32 extra_flags, bool alpha_test, bool skip_wind, GeomInfo& gi)
	{
		gi = {};
		gi.flags = extra_flags;
		if (!mesh || !mesh->p_rm_Vertices || !mesh->p_rm_Indices || !vi.ok)
			return 5;
		if (!scene_buf_srv(mesh->p_rm_Vertices, alpha_test, gi.pos_vb) ||
		    !scene_buf_srv(mesh->p_rm_Indices, alpha_test, gi.ib))
			return 4;
		gi.vb = gi.pos_vb;
		gi.vb_offset = mesh->vBase * vi.stride;
		gi.stride = vi.stride;
		gi.uv_offset = vi.uv_offset;
		gi.ib_offset = ibase * 2;
		gi.pos_vb_offset = gi.vb_offset;
		gi.pos_stride = vi.stride;
		gi.pos_offset = vi.pos_offset;
		gi.alpha_ref = 0.5f;
		gi.uv_scale = (vi.uv_type == 1) ? short_uv_scale : 0.f;
		if (vi.uv_type == 1)
			gi.flags |= kGeomUvShort;
		else if (vi.uv_type == 2)
			gi.flags |= kGeomUvF16;

		if (!vi.has_uv)
			return 1;
		CTexture* tex = find_base_texture(sh, skip_wind);
		const u32 tex_err = scene_tex_srv(tex, alpha_test, gi.tex);
		if (tex_err != 0)
			return tex_err;
		gi.flags |= kGeomHasMat;
		if (alpha_test)
			gi.flags |= kGeomAlphaTest;
		else if (extra_flags == 0u)
			fill_terrain_layers(sh, gi);
		if ((gi.flags & kGeomTerrain) == 0u)
			fill_legacy_material(sh, tex, gi);
		if (sh._get())
		{
			ShaderElement* em_se = nullptr;
			for (u32 ei : { 4u, 0u, 1u })
			{
				ShaderElement* se = sh->E[ei]._get();
				if (se && se->flags.bEmissive)
				{
					em_se = se;
					break;
				}
			}
			if (em_se)
			{
				gi.flags |= kGeomEmissive;
				LPCSTR psn = (!em_se->passes.empty() && em_se->passes[0]->ps._get() && em_se->passes[0]->ps->cName.size())
				                 ? em_se->passes[0]->ps->cName.c_str()
				                 : nullptr;
				if (psn)
				{
					if (strstr(psn, "accum_emissivelel"))
						gi.flags |= kGeomEmissivePda | kGeomEmissiveWhite;
					else if (strstr(psn, "accum_emissivel") || strstr(psn, "models_selflight_det_emissive") ||
					         strstr(psn, "accum_emissive_glowo") || strstr(psn, "pda_overlay"))
						gi.flags |= kGeomEmissivePda;
				}
			}
		}
		return 0;
	}

	// The vertex declaration info of each level vertex buffer (normal and fast geometry)
	std::map<dx12::Resource*, VBInfo> vb_infos()
	{
		std::map<dx12::Resource*, VBInfo> m;
		auto add = [&](xr_vector<ID3DVertexBuffer*>& vbs, xr_vector<CRender::VertexDeclarator>& dcs) {
			for (u32 i = 0; i < vbs.size() && i < dcs.size(); i++)
			{
				VBInfo info;
				parse_decl(dcs[i].begin(), 0, info);
				m[vbs[i]] = info;
			}
		};
		add(RImplementation.nVB, RImplementation.nDC);
		add(RImplementation.xVB, RImplementation.xDC);
		return m;
	}

	// The scene of the loaded level: buffers created here, the builds recorded by the next native pass
	bool prepare_level_scene()
	{
		ID3D12Device5* d5 = nullptr;
		if (FAILED(HW.pDevice->Native()->QueryInterface(IID_PPV_ARGS(&d5))))
			return false;

		s_scene.release();
		mat_load();
		s_mat_coverage.clear();
		s_mat_texinfo.clear();
		s_mat_dynamic_triangles.clear();
		s_mat_readbacks.clear();
		// RTX: the player's adjustments are kept by texture name; the GPU rows are rebuilt from the scene's views
		const std::map<dx12::Resource*, VBInfo> infos = vb_infos();
		auto batch = std::make_shared<BuildBatch>();
		std::map<std::pair<dx12::Resource*, dx12::Resource*>, u32> static_blas; // (vb, ib) -> batch->blas index
		struct TreeBlasEntry
		{
			u32 blas_idx = 0;
			GeomInfo gi = {};
			bool alpha_test = false;
		};
		std::map<std::array<u64, 5>, TreeBlasEntry> tree_blas; // (vb, ib, vbase, ibase, icount)
		struct TreeInstance
		{
			u32 blas;
			Fmatrix xform;
			std::array<u64, 5> key;
		};
		std::vector<TreeInstance> trees;
		std::vector<TreeWindSource> wind_trees;
		std::vector<dx12::Resource*> wind_refs;
		std::vector<u32> static_list;
		std::vector<AreaEmitterCPU> emissives;
		std::vector<float> area_cdf_data;
		u32 n_static = 0, n_tree = 0, n_skipped = 0, n_badfmt = 0, n_water = 0;
		u32 nomat_no_uv = 0, nomat_no_tex = 0, nomat_no_surf = 0, nomat_no_desc = 0;
		u64 tris_static = 0, tris_tree = 0;

		auto record_nomat = [&](u32 reason) {
			switch (reason)
			{
			case 1: nomat_no_uv++; break;
			case 2: nomat_no_tex++; break;
			case 3: nomat_no_surf++; break;
			case 4: nomat_no_desc++; break;
			case 5: n_badfmt++; break;
			default: break;
			}
		};

		auto detect_ssfx_wind = []() -> bool {
			string_path fn;
			if (!FS.exist(fn, "$game_shaders$", "r3\\check_screenspace_WIND", ".h"))
				return false;
			IReader* r = FS.r_open(fn);
			if (!r)
				return false;
			xr_string txt(static_cast<const char*>(r->pointer()), r->length());
			FS.r_close(r);
			size_t pos = 0;
			while (pos < txt.size())
			{
				size_t nl = txt.find('\n', pos);
				if (nl == xr_string::npos)
					nl = txt.size();
				xr_string line = txt.substr(pos, nl - pos);
				size_t cmt = line.find("//");
				if (cmt != xr_string::npos)
					line.resize(cmt);
				if (line.find("#define") != xr_string::npos && line.find("SSFX_WIND") != xr_string::npos)
					return true;
				pos = nl + 1;
			}
			return false;
		};
		const bool wind_ssfx = detect_ssfx_wind();

		auto tree_wind_mode = [](const ref_shader& sh) -> u32 {
			if (!sh._get())
				return 0;
			for (u32 ei = 0; ei < 2; ++ei)
			{
				if (!sh->E[ei]._get() || sh->E[ei]->passes.empty())
					continue;
				const SPass* pass = &*sh->E[ei]->passes[0];
				if (!pass->vs._get() || !*pass->vs->cName)
					continue;
				LPCSTR vs = *pass->vs->cName;
				if (strstr(vs, "tree_s_"))
					return 0; // vehicles / non-wind tree_s shader
				if (strstr(vs, "tree_branch"))
					return 2;
				if (strstr(vs, "tree_"))
					return 1;
			}
			return 0;
		};

		auto geometry = [&](const IRender_Mesh* mesh, u32 ibase, u32 icount, D3D12_RAYTRACING_GEOMETRY_DESC& g) -> bool {
			dx12::Resource* vb = mesh->p_rm_Vertices;
			dx12::Resource* ib = mesh->p_rm_Indices;
			auto it = infos.find(vb);
			if (!vb || !ib || it == infos.end() || !it->second.ok || icount < 3 || !vb->Native() || !ib->Native() ||
			    vb->m_usage == D3D11_USAGE_DYNAMIC || ib->m_usage == D3D11_USAGE_DYNAMIC)
			{
				n_badfmt++;
				return false;
			}
			const VBInfo& info = it->second;
			const u64 vb_size = vb->Native()->GetDesc().Width;
			const u64 v_start = u64(mesh->vBase) * info.stride + info.pos_offset;
			const u64 v_count = v_start < vb_size ? (vb_size - v_start + info.pos_offset) / info.stride : 0;
			g = {};
			g.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
			g.Flags = D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE;
			g.Triangles.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT;
			g.Triangles.VertexBuffer = { vb->Native()->GetGPUVirtualAddress() + v_start, info.stride };
			// Indices are relative to vBase and may reach any vertex after it
			g.Triangles.VertexCount = UINT(_min(v_count, u64(65536)));
			g.Triangles.IndexFormat = DXGI_FORMAT_R16_UINT;
			g.Triangles.IndexBuffer = ib->Native()->GetGPUVirtualAddress() + u64(ibase) * 2;
			g.Triangles.IndexCount = icount - icount % 3;
			return true;
		};
		auto note_res = [&](dx12::Resource* r) {
			if (r && std::find(batch->inputs.begin(), batch->inputs.end(), r) == batch->inputs.end())
			{
				r->AddRef();
				batch->inputs.push_back(r);
			}
		};
		auto note_inputs = [&](const IRender_Mesh* mesh) {
			note_res(mesh->p_rm_Vertices);
			note_res(mesh->p_rm_Indices);
		};

		u32 n_alpha = 0, n_opaque_trees = 0, n_static_alpha = 0;
		// Alpha-tested static shaders compile to deffer_*_aref_* pixel shaders (clip by def_aref)
		auto static_alpha_shader = [](const ref_shader& sh) -> bool {
			if (!sh._get())
				return false;
			for (u32 ei = 0; ei < 2; ++ei)
			{
				if (!sh->E[ei]._get() || sh->E[ei]->passes.empty())
					continue;
				const SPass* pass = &*sh->E[ei]->passes[0];
				if (pass->ps._get() && *pass->ps->cName && strstr(*pass->ps->cName, "aref"))
					return true;
				// RTX: def_aref with "Alpha-blend" on (GAMMA's barbed wire, camo nets) draws a blended forward pass (lmapE / vert)
				// instead of deffer_*_aref: without this it was an opaque quad in the RT scene and cast a solid black shadow
				if (pass->state._get())
				{
					D3D_BLEND_DESC bd = {};
					pass->state->state_code.UpdateDesc(bd);
					if (bd.RenderTarget[0].BlendEnable)
						return true;
				}
			}
			return false;
		};

		for (dxRender_Visual* V : RImplementation.Visuals)
		{
			if (!V)
				continue;
			// RTX: water surfaces (SSS effects_water*, isWater) are not opaque geometry: in the scene they shadowed
			// the bottom of every pond and stopped reflection rays. Water reflections start on the surface itself
			// (rt_water_refl.hlsl from the rasterized water depth), so the scene doesn't need them at all
			if (V->shader._get() && V->shader->E[0]._get() && V->shader->E[0]->flags.isWater)
			{
				if (n_water < 8)
					Msg("* RTX: water surface %u not in the scene: center (%.1f, %.1f, %.1f), radius %.1f", n_water,
					    V->vis.sphere.P.x, V->vis.sphere.P.y, V->vis.sphere.P.z, V->vis.sphere.R);
				n_water++;
				continue;
			}
			const IRender_Mesh* mesh = nullptr;
			u32 ibase = 0, icount = 0;
			bool tree = false;
			switch (V->Type)
			{
			case MT_NORMAL:
			{
				Fvisual* F = static_cast<Fvisual*>(V);
				mesh = F->m_fast && ps_rtx_fast_geom ? F->m_fast : F;
				ibase = mesh->iBase;
				icount = mesh->dwPrimitives * 3;
				break;
			}
			case MT_PROGRESSIVE:
			{
				FProgressive* P = static_cast<FProgressive*>(V);
				const bool fast = P->m_fast && P->rtx_swi_fast() && ps_rtx_fast_geom;
				const FSlideWindowItem* sw = fast ? P->rtx_swi_fast() : &P->rtx_swi();
				mesh = fast ? P->m_fast : P;
				if (!sw->sw || !sw->count)
					break;
				ibase = mesh->iBase + sw->sw[0].offset;
				icount = u32(sw->sw[0].num_tris) * 3;
				break;
			}
			case MT_TREE_ST:
			{
				FTreeVisual* T = static_cast<FTreeVisual*>(V);
				mesh = T;
				ibase = T->iBase;
				icount = T->dwPrimitives * 3;
				tree = true;
				break;
			}
			case MT_TREE_PM:
			{
				FTreeVisual_PM* T = static_cast<FTreeVisual_PM*>(V);
				const FSlideWindowItem* sw = T->rtx_swi();
				if (!sw || !sw->sw || !sw->count)
					break;
				mesh = T;
				ibase = T->iBase + sw->sw[0].offset;
				icount = u32(sw->sw[0].num_tris) * 3;
				tree = true;
				break;
			}
			default:
				break; // hierarchies (their children are in the list too), LOD billboards, particles
			}
			if (!mesh || !icount)
			{
				n_skipped++;
				continue;
			}
			D3D12_RAYTRACING_GEOMETRY_DESC g;
			if (!geometry(mesh, ibase, icount, g))
				continue;
			note_inputs(mesh);
			const auto vbit = infos.find((dx12::Resource*)mesh->p_rm_Vertices);
			const VBInfo& vi = vbit->second;
			if (!tree)
			{
				const auto key = std::make_pair((dx12::Resource*)mesh->p_rm_Vertices, (dx12::Resource*)mesh->p_rm_Indices);
				auto it = static_blas.find(key);
				if (it == static_blas.end())
				{
					it = static_blas.emplace(key, u32(batch->blas.size())).first;
					batch->blas.emplace_back();
					static_list.push_back(it->second);
				}
				// RTX: alpha-tested level statics (bushes, foliage cards, nets, wire fences) were opaque in the RT scene:
				// sun shadows came out as solid planes and GI rays hit their back faces as "inside a wall".
				// They get the same alpha test as trees and count as two-sided (foliage cards render with cull none).
				const bool st_alpha = static_alpha_shader(V->shader) && find_base_texture(V->shader, false) != nullptr;
				GeomInfo gi;
				const u32 reason = build_visual_geom_info(V->shader, mesh, ibase, vi, 1.f / 1024.f, st_alpha ? kGeomTwoSided : 0u, st_alpha, false, gi);
				if (reason != 0)
					record_nomat(reason);
				if (st_alpha && (gi.flags & kGeomAlphaTest))
				{
					g.Flags = D3D12_RAYTRACING_GEOMETRY_FLAG_NONE;
					n_static_alpha++;
				}
				mat_assign(V, gi, mesh, vi, ibase, icount / 3, true);
				if ((gi.flags & kGeomEmissive) != 0u && (gi.flags & kGeomHasMat) != 0u)
				{
					const auto& vb = mat_read_buffer(mesh->p_rm_Vertices);
					const auto& ib = mat_read_buffer(mesh->p_rm_Indices);
					const u32 tris = icount / 3;
					if (!vb.empty() && ib.size() >= size_t(ibase + tris * 3) * 2 && tris > 0)
					{
						const u32 cdf_off = u32(area_cdf_data.size());
						float total_a = 0.f;
						Fvector bmin = { FLT_MAX, FLT_MAX, FLT_MAX }, bmax = { -FLT_MAX, -FLT_MAX, -FLT_MAX };
						bool valid = true;
						for (u32 t = 0; t < tris; ++t)
						{
							Fvector v[3];
							for (u32 k = 0; k < 3; ++k)
							{
								u16 idx = 0;
								memcpy(&idx, ib.data() + size_t(ibase + t * 3 + k) * 2, 2);
								const size_t off = size_t(mesh->vBase + idx) * vi.stride + vi.pos_offset;
								if (off + 12 > vb.size()) { valid = false; break; }
								memcpy(&v[k], vb.data() + off, 12);
								bmin.min(v[k]);
								bmax.max(v[k]);
							}
							if (!valid) break;
							Fvector e1, e2, cr;
							e1.sub(v[1], v[0]);
							e2.sub(v[2], v[0]);
							cr.crossproduct(e1, e2);
							total_a += cr.magnitude() * 0.5f;
							area_cdf_data.push_back(total_a);
						}
						if (valid && total_a > 1e-5f)
						{
							for (u32 t = 0; t < tris; ++t)
								area_cdf_data[cdf_off + t] /= total_a;
							area_cdf_data[cdf_off + tris - 1] = 1.f;
							AreaEmitterCPU em;
							em.blas_idx = it->second;
							em.local_geom_idx = u32(batch->blas[it->second].geoms.size());
							em.is_dyn = 0;
							em.tri_count = tris;
							em.cdf_offset = cdf_off;
							em.flags = gi.flags;
							em.xform.identity();
							em.center.add(bmin, bmax).mul(0.5f);
							em.radius = bmin.distance_to(bmax) * 0.5f;
							em.total_area = total_a;
							emissives.push_back(em);
						}
						else
						{
							area_cdf_data.resize(cdf_off);
						}
					}
				}
				batch->blas[it->second].geoms.push_back(g);
				batch->blas[it->second].geom_infos.push_back(gi);
				n_static++;
				tris_static += icount / 3;
			}
			else
			{
				const std::array<u64, 5> key = { u64(mesh->p_rm_Vertices), u64(mesh->p_rm_Indices), mesh->vBase, ibase, icount };
				auto it = tree_blas.find(key);
				if (it == tree_blas.end())
				{
					const bool can_alpha = vi.uv_short && find_base_texture(V->shader, false) != nullptr;
					GeomInfo gi;
					const u32 reason = build_visual_geom_info(V->shader, mesh, ibase, vi, 1.f / 2048.f, kGeomTree | kGeomTwoSided, can_alpha, false, gi);
					if (reason != 0)
						record_nomat(reason);
					if (can_alpha && (gi.flags & kGeomAlphaTest))
					{
						g.Flags = D3D12_RAYTRACING_GEOMETRY_FLAG_NONE;
						n_alpha++;
					}
					else
					{
						n_opaque_trees++;
					}
					mat_assign(V, gi, mesh, vi, ibase, icount / 3, false);
					TreeBlasEntry tbe;
					tbe.blas_idx = u32(batch->blas.size());
					tbe.gi = gi;
					tbe.alpha_test = (gi.flags & kGeomAlphaTest) != 0;
					it = tree_blas.emplace(key, tbe).first;
					batch->blas.emplace_back();
					batch->blas.back().geoms.push_back(g);
					batch->blas.back().geom_infos.push_back(gi);
				}
				const Fmatrix tx = static_cast<FTreeVisual*>(V)->rtx_xform();
				const u32 tree_idx = u32(trees.size());
				trees.push_back({ it->second.blas_idx, tx, key });
				const u32 wmode = wind_ssfx ? tree_wind_mode(V->shader) : 0;
				if (wmode > 0)
				{
					dx12::Resource* vb = mesh->p_rm_Vertices;
					dx12::Resource* ib = mesh->p_rm_Indices;
					const u64 vb_size = vb->Native()->GetDesc().Width;
					const u64 max_v = u64(mesh->vBase) * vi.stride < vb_size ? (vb_size - u64(mesh->vBase) * vi.stride) / vi.stride : 0;
					u32 vcnt = mesh->vCount;
					if (V->Type == MT_TREE_PM)
					{
						const FSlideWindowItem* sw = static_cast<FTreeVisual_PM*>(V)->rtx_swi();
						if (sw && sw->sw && sw->count)
							vcnt = _max(vcnt, u32(sw->sw[0].num_verts));
					}
					vcnt = u32(_min(u64(vcnt), max_v));
					if (vcnt > 0)
					{
						auto keep = [&](dx12::Resource* r) {
							if (std::find(wind_refs.begin(), wind_refs.end(), r) == wind_refs.end())
							{
								r->AddRef();
								wind_refs.push_back(r);
							}
						};
						keep(vb);
						keep(ib);
						TreeWindSource tw;
						tw.base_inst_idx = tree_idx; // offset by static_list.size() once known
						tw.vb = vb;
						tw.ib = ib;
						tw.vbase = mesh->vBase;
						tw.vcount = vcnt;
						tw.ibase = ibase;
						tw.icount = icount - icount % 3;
						tw.stride = vi.stride;
						tw.pos_offset = vi.pos_offset;
						tw.uv_offset = vi.uv_offset;
						tw.uv_short = vi.uv_short;
						tw.wind_mode = wmode;
						tw.instance_id = it->second.alpha_test ? 0u : kInstanceNoMat;
						tw.xform = tx;
						tw.center = V->vis.sphere.P;
						if (tw.center.distance_to(tx.c) > V->vis.sphere.R * 2.f + 5.f)
							tx.transform_tiny(tw.center, V->vis.sphere.P);
						tw.radius = V->vis.sphere.R;
						wind_trees.push_back(tw);
					}
				}
				n_tree++;
				tris_tree += icount / 3;
			}
		}
		for (TreeWindSource& tw : wind_trees)
			tw.base_inst_idx += u32(static_list.size());

		// Grass detail types (CDetailManager::objects): one BLAS per unique detail model in hw_VB/hw_IB
		struct GrassPending
		{
			u32 blas_idx = u32(-1);
			GeomInfo gi = {};
			float height = 0.f;
		};
		std::vector<GrassPending> grass_pending;
		CDetailManager* dm = RImplementation.Details;
		u32 n_grass_types = 0, n_grass_alpha = 0;
		if (dm && dm->dtFS && dm->hw_VB && dm->hw_IB && dm->hw_BatchSize && !dm->objects.empty())
		{
			dx12::Resource* gvb = dm->hw_VB;
			dx12::Resource* gib = dm->hw_IB;
			if (gvb->Native() && gib->Native())
			{
				const u64 gvb_size = gvb->Native()->GetDesc().Width;
				const u64 gib_size = gib->Native()->GetDesc().Width;
				const u32 kGrassStride = 20; // vertHW in DetailManager_VS.cpp: float3 pos + short4(u,v,t,mid)
				const u32 kGrassUvOff = 12;
				u32 vOff = 0, iOff = 0;
				grass_pending.resize(dm->objects.size());
				for (u32 oi = 0; oi < dm->objects.size(); ++oi)
				{
					const CDetail& D = *dm->objects[oi];
					if (D.number_vertices && D.number_indices >= 3 &&
					    u64(vOff) * kGrassStride + u64(D.number_vertices) * kGrassStride <= gvb_size &&
					    u64(iOff) * 2 + u64(D.number_indices) * 2 <= gib_size)
					{
						GeomInfo gi = {};
						gi.flags = kGeomGrass | kGeomTwoSided | kGeomUvShort;
						gi.vb_offset = vOff * kGrassStride;
						gi.stride = kGrassStride;
						gi.uv_offset = kGrassUvOff;
						gi.ib_offset = iOff * 2;
						gi.pos_vb_offset = gi.vb_offset;
						gi.pos_stride = kGrassStride;
						gi.pos_offset = 0;
						gi.alpha_ref = 0.5f;
						gi.uv_scale = 1.f / 16384.f; // DetailManager_VS quant = 16384

						bool has_alpha = false;
						if (scene_buf_srv(gvb, true, gi.pos_vb) && scene_buf_srv(gib, true, gi.ib))
						{
							gi.vb = gi.pos_vb;
							CTexture* tx = find_base_texture(D.shader, true);
							const u32 terr = scene_tex_srv(tx, true, gi.tex);
							if (terr == 0)
							{
								gi.flags |= kGeomHasMat | kGeomAlphaTest;
								has_alpha = true;
								n_grass_alpha++;
							}
							else
								record_nomat(terr);
						}
						else
						{
							record_nomat(4);
						}
						D3D12_RAYTRACING_GEOMETRY_DESC g = {};
						g.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
						g.Flags = has_alpha ? D3D12_RAYTRACING_GEOMETRY_FLAG_NONE : D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE;
						g.Triangles.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT;
						g.Triangles.VertexBuffer = { gvb->Native()->GetGPUVirtualAddress() + u64(vOff) * kGrassStride, kGrassStride };
						g.Triangles.VertexCount = D.number_vertices;
						g.Triangles.IndexFormat = DXGI_FORMAT_R16_UINT;
						g.Triangles.IndexBuffer = gib->Native()->GetGPUVirtualAddress() + u64(iOff) * 2;
						g.Triangles.IndexCount = D.number_indices - D.number_indices % 3;
						const u32 bi = u32(batch->blas.size());
						batch->blas.emplace_back();
						batch->blas.back().geoms.push_back(g);
						batch->blas.back().geom_infos.push_back(gi);
						grass_pending[oi] = { bi, gi, _max(0.f, D.bv_bb.max.y) };
						note_res(gvb);
						note_res(gib);
						n_grass_types++;
					}
					vOff += dm->hw_BatchSize * D.number_vertices;
					iOff += dm->hw_BatchSize * D.number_indices;
				}
			}
		}

		if (batch->blas.empty())
		{
			d5->Release();
			for (dx12::Resource* r : wind_refs)
				r->Release();
			s_scene.release();
			Msg("! RTX: the level has no geometry for ray tracing (%u visuals)", RImplementation.Visuals.size());
			return false;
		}

		// BLAS sizes and buffers; one scratch buffer for all the builds, one after the other
		u64 blas_bytes = 0, scratch_bytes = 0;
		for (BuildBatch::Blas& b : batch->blas)
		{
			D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS in = {};
			in.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
			in.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
			in.NumDescs = UINT(b.geoms.size());
			in.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
			in.pGeometryDescs = b.geoms.data();
			D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO info = {};
			d5->GetRaytracingAccelerationStructurePrebuildInfo(&in, &info);
			b.result = create_buffer(info.ResultDataMaxSizeInBytes, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
			                         D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE);
			blas_bytes += info.ResultDataMaxSizeInBytes;
			scratch_bytes = _max(scratch_bytes, info.ScratchDataSizeInBytes);
			if (!b.result)
			{
				d5->Release();
				for (dx12::Resource* r : wind_refs)
					r->Release();
				for (BuildBatch::Blas& x : batch->blas)
					safe_release(x.result);
				s_scene.release();
				return false;
			}
		}

		s_mat_readbacks.clear(); // RTX: CPU copies never survive classification
		// Flatten per-geometry material info into s_scene.base_geoms so InstanceID + GeometryIndex indexes it directly
		std::vector<GeomInfo> base_geoms;
		std::vector<u32> static_geom_base(batch->blas.size(), kInstanceNoMat);
		for (u32 bi : static_list)
		{
			static_geom_base[bi] = u32(base_geoms.size());
			const auto& gis = batch->blas[bi].geom_infos;
			base_geoms.insert(base_geoms.end(), gis.begin(), gis.end());
		}
		const u32 n_geom_static = u32(base_geoms.size());
		std::map<std::array<u64, 5>, u32> tree_geom_idx;
		for (auto& kv : tree_blas)
		{
			tree_geom_idx[kv.first] = u32(base_geoms.size());
			base_geoms.push_back(kv.second.gi);
		}
		const u32 n_geom_trees = u32(base_geoms.size()) - n_geom_static;
		const u32 grass_info_start = u32(base_geoms.size());
		std::vector<u32> grass_geom_idx(grass_pending.size(), kInstanceNoMat);
		for (size_t oi = 0; oi < grass_pending.size(); ++oi)
		{
			if (grass_pending[oi].blas_idx != u32(-1))
			{
				grass_geom_idx[oi] = u32(base_geoms.size());
				base_geoms.push_back(grass_pending[oi].gi);
			}
		}
		const u32 n_geom_grass = u32(base_geoms.size()) - n_geom_static - n_geom_trees;

		// Instances: the static BLAS at identity, the trees with their transforms (X-Ray's row vectors: world = p * M,
		// DXR's 3x4 is world = T * p, so T is M transposed)
		std::vector<D3D12_RAYTRACING_INSTANCE_DESC> inst;
		inst.reserve(static_list.size() + trees.size());
		for (u32 bi : static_list)
		{
			D3D12_RAYTRACING_INSTANCE_DESC d = {};
			d.Transform[0][0] = d.Transform[1][1] = d.Transform[2][2] = 1.f;
			d.InstanceID = static_geom_base[bi];
			d.InstanceMask = kMaskStatic;
			d.AccelerationStructure = batch->blas[bi].result->GetGPUVirtualAddress();
			inst.push_back(d);
		}
		for (const TreeInstance& t : trees)
		{
			D3D12_RAYTRACING_INSTANCE_DESC d = {};
			write_instance_xform(d, t.xform);
			d.InstanceID = tree_geom_idx[t.key];
			d.InstanceMask = kMaskTrees;
			d.Flags = D3D12_RAYTRACING_INSTANCE_FLAG_TRIANGLE_CULL_DISABLE;
			d.AccelerationStructure = batch->blas[t.blas].result->GetGPUVirtualAddress();
			inst.push_back(d);
		}
		for (TreeWindSource& tw : wind_trees)
			tw.base_geom_idx = inst[tw.base_inst_idx].InstanceID;

		// Reserve headroom for dynamic objects in the initial TLAS/scratch/upload buffers to avoid a stall on frame 2
		const UINT kDynHeadroom = 2048;
		D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS tl = {};
		tl.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
		tl.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
		tl.NumDescs = UINT(inst.size() + kDynHeadroom);
		tl.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
		D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO ti = {};
		d5->GetRaytracingAccelerationStructurePrebuildInfo(&tl, &ti);
		d5->Release();
		scratch_bytes = _max(scratch_bytes, ti.ScratchDataSizeInBytes);

		const u64 inst_bytes = u64(inst.size() + kDynHeadroom) * sizeof(D3D12_RAYTRACING_INSTANCE_DESC);
		batch->tlas = create_buffer(ti.ResultDataMaxSizeInBytes, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
		                            D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE);
		batch->scratch = create_buffer(scratch_bytes, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
		                               D3D12_RESOURCE_STATE_COMMON);
		batch->instances = create_buffer(inst_bytes, D3D12_HEAP_TYPE_UPLOAD,
		                                 D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ);
		void* p = nullptr;
		if (batch->instances && SUCCEEDED(batch->instances->Map(0, nullptr, &p)))
		{
			memcpy(p, inst.data(), inst.size() * sizeof(D3D12_RAYTRACING_INSTANCE_DESC));
			batch->instances->Unmap(0, nullptr);
		}
		batch->instance_count = UINT(inst.size());

		// Keep buffer/texture views registered on s_scene while transferring ownership of GPU buffers
		for (BuildBatch::Blas& b : batch->blas)
		{
			b.result->AddRef();
			s_scene.blas.push_back(b.result);
		}
		s_scene.tlas = batch->tlas;
		s_scene.tlas_cap = ti.ResultDataMaxSizeInBytes;
		s_scene.scratch = batch->scratch;
		s_scene.scratch_cap = scratch_bytes;
		s_scene.instances_ring[0] = batch->instances;
		s_scene.instances_cap[0] = inst_bytes;
		s_scene.tlas_instances = create_buffer(inst_bytes, D3D12_HEAP_TYPE_DEFAULT,
		                                       D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COMMON);
		s_scene.tlas_instances_cap = s_scene.tlas_instances ? inst_bytes : 0;
		s_scene.tlas_instances_state = D3D12_RESOURCE_STATE_COMMON;
		s_scene.ring_idx = 1;
		s_scene.base_instances.swap(inst);
		if (!s_scene.tlas || !s_scene.scratch || !s_scene.instances_ring[0] || !s_scene.tlas_instances)
		{
			s_scene.release();
			for (dx12::Resource* r : wind_refs)
				r->Release();
			for (BuildBatch::Blas& b : batch->blas)
				safe_release(b.result);
			return false;
		}
		for (BuildBatch::Blas& b : batch->blas)
			b.result->Release(); // the batch's pointers stay valid: the scene holds them until the level goes

		// Unified geometry/material table (t2): one entry at least, so the root view always points at a buffer
		if (base_geoms.empty())
			base_geoms.push_back(GeomInfo{});
		const u64 geom_bytes = u64(base_geoms.size()) * sizeof(GeomInfo);
		s_scene.geom_base_buf = create_buffer(geom_bytes, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_FLAG_NONE,
		                                      D3D12_RESOURCE_STATE_GENERIC_READ);
		if (s_scene.geom_base_buf && SUCCEEDED(s_scene.geom_base_buf->Map(0, nullptr, &p)))
		{
			memcpy(p, base_geoms.data(), geom_bytes);
			s_scene.geom_base_buf->Unmap(0, nullptr);
		}
		s_scene.base_geoms.swap(base_geoms);
		for (AreaEmitterCPU& em : emissives)
		{
			em.inst_id = static_geom_base[em.blas_idx];
			em.geom_idx = em.inst_id + em.local_geom_idx;
		}
		s_scene.static_emitters.swap(emissives);
		if (area_cdf_data.empty())
			area_cdf_data.push_back(1.f);
		const u64 cdf_bytes = u64(area_cdf_data.size()) * sizeof(float);
		s_scene.area_cdf_buf = create_buffer(cdf_bytes, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_FLAG_NONE,
		                                     D3D12_RESOURCE_STATE_GENERIC_READ);
		if (s_scene.area_cdf_buf && SUCCEEDED(s_scene.area_cdf_buf->Map(0, nullptr, &p)))
		{
			memcpy(p, area_cdf_data.data(), cdf_bytes);
			s_scene.area_cdf_buf->Unmap(0, nullptr);
		}
		if (s_scene.area_cdf_buf && alloc_view(s_scene.area_cdf_srv))
		{
			struct_buffer_view(s_scene.area_cdf_buf, u32(area_cdf_data.size()), sizeof(float), s_scene.area_cdf_srv.cpu);
			s_scene.area_cdf_view = true;
		}
		s_scene.stat_geom_total = u32(s_scene.base_geoms.size());
		s_scene.stat_geom_static = n_geom_static;
		s_scene.stat_geom_trees = n_geom_trees;
		s_scene.stat_geom_grass = n_geom_grass;
		s_scene.stat_nomat_no_uv = nomat_no_uv;
		s_scene.stat_nomat_no_tex = nomat_no_tex;
		s_scene.stat_nomat_no_surf = nomat_no_surf;
		s_scene.stat_nomat_no_desc = nomat_no_desc;
		s_scene.stat_nomat_badfmt = n_badfmt;
		s_scene.stat_geom_table_bytes = geom_bytes;
		s_scene.wind_ssfx = wind_ssfx;
		s_scene.wind_trees.swap(wind_trees);
		s_scene.wind_refs.swap(wind_refs);
		if (wind_ssfx)
		{
			ref_texture wtex = DEV->_CreateTexture("fx\\wind_wave");
			if (wtex._get() && alloc_view(s_scene.wind_wave.view))
			{
				s_scene.wind_wave_alloc = true;
				s_scene.wind_wave.tex = wtex;
				dx12::Resource* s = wtex->surface_get();
				if (s)
					s->Release();
				if (s && s->Native())
				{
					texture_view(s->Native(), s_scene.wind_wave.view.cpu);
					s_scene.wind_wave.native = s->Native();
				}
			}
			Msg("* RTX: wind: SSFX_WIND active (branches=%d, %u wind trees)", RImplementation.o.ssfx_branches, u32(s_scene.wind_trees.size()));
		}
		else
		{
			Msg("~ RTX: wind: SSFX_WIND not defined in check_screenspace_WIND.h, RT wind disabled (static geometry)");
		}
		s_scene.grass_mgr = dm;
		s_scene.grass_vb = dm ? dm->hw_VB : nullptr;
		s_scene.grass_info_start = grass_info_start;
		s_scene.grass_types.resize(grass_pending.size());
		for (size_t oi = 0; oi < grass_pending.size(); ++oi)
			if (grass_pending[oi].blas_idx != u32(-1))
				s_scene.grass_types[oi] = { s_scene.blas[grass_pending[oi].blas_idx]->GetGPUVirtualAddress(), grass_geom_idx[oi], grass_pending[oi].height };

		Msg("* RTX: level scene: %u alpha-tested static visuals (two-sided, alpha test in RT)", n_static_alpha);
		const u32 nomat_total = nomat_no_uv + nomat_no_tex + nomat_no_surf + nomat_no_desc + n_badfmt;
		Msg("* RTX: level scene: %u static visuals (%llu tris) in %u BLAS, %u trees (%llu tris) on %u tree BLAS (%u alpha-tested, "
		    "%u opaque, %u grass types (%u alpha)), %u instances; geom_table %u (%u static, %u tree, %u grass, %.1f KB), "
		    "%u textures, %u buffers (%u views); skipped %u (water %u), nomat %u (uv %u, tex %u, surf %u, desc %u, badfmt %u); "
		    "BLAS %.1f MB, scratch %.1f MB, TLAS %.1f MB",
		    n_static, tris_static, u32(static_list.size()), n_tree, tris_tree, u32(tree_blas.size()), n_alpha, n_opaque_trees,
		    n_grass_types, n_grass_alpha, batch->instance_count, s_scene.stat_geom_total, n_geom_static, n_geom_trees, n_geom_grass,
		    geom_bytes / 1024.0, u32(s_scene.textures.size()), u32(s_scene.buffers.size()),
		    u32(s_scene.textures.size() + s_scene.buffers.size()),
		    n_skipped, n_water, nomat_total, nomat_no_uv, nomat_no_tex, nomat_no_surf, nomat_no_desc, n_badfmt,
		    blas_bytes / 1048576.0, scratch_bytes / 1048576.0, ti.ResultDataMaxSizeInBytes / 1048576.0);
		for (u32 i = 0; i < s_scene.textures.size() && i < 6; i++)
			Msg("* RTX: scene texture %s", *s_scene.textures[i].tex->cName);
		s_pending = batch;
		return true;
	}

	// Recorded in the native pass: every BLAS (scratch reused: a UAV barrier between builds), then the TLAS
	void record_build(ID3D12GraphicsCommandList4* l, BuildBatch& b)
	{
		D3D12_RESOURCE_BARRIER scratch_barrier = {};
		scratch_barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
		scratch_barrier.UAV.pResource = b.scratch;
		std::vector<D3D12_RESOURCE_BARRIER> blas_barriers;
		for (BuildBatch::Blas& x : b.blas)
		{
			D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC d = {};
			d.Inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
			d.Inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
			d.Inputs.NumDescs = UINT(x.geoms.size());
			d.Inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
			d.Inputs.pGeometryDescs = x.geoms.data();
			d.DestAccelerationStructureData = x.result->GetGPUVirtualAddress();
			d.ScratchAccelerationStructureData = b.scratch->GetGPUVirtualAddress();
			l->BuildRaytracingAccelerationStructure(&d, 0, nullptr);
			l->ResourceBarrier(1, &scratch_barrier);
			D3D12_RESOURCE_BARRIER bb = {};
			bb.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
			bb.UAV.pResource = x.result;
			blas_barriers.push_back(bb);
		}
		l->ResourceBarrier(UINT(blas_barriers.size()), blas_barriers.data());

		D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC t = {};
		t.Inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
		t.Inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
		t.Inputs.NumDescs = b.instance_count;
		t.Inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
		t.Inputs.InstanceDescs = b.instances->GetGPUVirtualAddress();
		t.DestAccelerationStructureData = b.tlas->GetGPUVirtualAddress();
		t.ScratchAccelerationStructureData = b.scratch->GetGPUVirtualAddress();
		l->BuildRaytracingAccelerationStructure(&t, 0, nullptr);
		D3D12_RESOURCE_BARRIER tb = {};
		tb.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
		tb.UAV.pResource = b.tlas;
		l->ResourceBarrier(1, &tb);
	}

	//---------------------------------------------------------------------------------------------------------------
	// Output: an RGBA8 texture at rt_Color's size (written by the pass, blended over the frame), its UAV in the
	// shader-visible heap's static range

	ID3DTexture2D* s_out = nullptr;
	ID3DShaderResourceView* s_out_srv = nullptr;
	D3D12_CPU_DESCRIPTOR_HANDLE s_uav_cpu = {};
	D3D12_GPU_DESCRIPTOR_HANDLE s_uav_gpu = {};
	bool s_uav_allocated = false;
	u32 s_w = 0, s_h = 0;

	// rt_Position's SRV (the G-buffer's view space depth in .z), rewritten when the target is created again
	D3D12_CPU_DESCRIPTOR_HANDLE s_pos_cpu = {};
	D3D12_GPU_DESCRIPTOR_HANDLE s_pos_gpu = {};
	bool s_pos_allocated = false;
	ID3D12Resource* s_pos_res = nullptr;

	bool ensure_position_srv(dx12::Resource* pos)
	{
		if (!pos || !pos->Native())
			return false;
		if (!s_pos_allocated)
		{
			if (!HW.pContext->AllocStaticDescriptor(&s_pos_cpu, &s_pos_gpu))
				return false;
			s_pos_allocated = true;
		}
		if (s_pos_res == pos->Native())
			return true;
		if (s_pos_res)
			HW.pDevice->WaitIdle(); // frames in flight may still read the descriptor
		D3D12_SHADER_RESOURCE_VIEW_DESC d = {};
		d.Format = pos->Native()->GetDesc().Format;
		if (d.Format == DXGI_FORMAT_R16G16B16A16_TYPELESS)
			d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
		d.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
		d.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
		d.Texture2D.MipLevels = 1;
		HW.pDevice->Native()->CreateShaderResourceView(pos->Native(), &d, s_pos_cpu);
		s_pos_res = pos->Native();
		return true;
	}

	//---------------------------------------------------------------------------------------------------------------
	// Sun shadow mask: R8 at rt_Position's size, written by rt_sun_shadow.hlsl, read by the patched accum_sun_near/far
	// as s_rtx_sun (a texture of the resource manager under that name, as render targets are)

	const char* kSunMaskName = "$user$rtx_sun";
	ID3DTexture2D* s_sun = nullptr;
	ref_texture s_sun_tex;
	D3D12_CPU_DESCRIPTOR_HANDLE s_sun_cpu = {};
	D3D12_GPU_DESCRIPTOR_HANDLE s_sun_gpu = {};
	bool s_sun_allocated = false;
	u32 s_sun_w = 0, s_sun_h = 0;
	bool s_sun_active = false; // this frame's mask is written: the sun passes use it

	void release_sun_mask()
	{
		if (s_sun_tex._get())
			s_sun_tex->surface_set(nullptr);
		s_sun_tex = nullptr;
		safe_release(s_sun);
		s_sun_w = s_sun_h = 0;
	}

	bool ensure_sun_mask(u32 w, u32 h)
	{
		if (s_sun && s_sun_w == w && s_sun_h == h)
			return true;
		if (s_sun)
			HW.pDevice->WaitIdle();
		release_sun_mask();
		if (!s_sun_allocated)
		{
			if (!HW.pContext->AllocStaticDescriptor(&s_sun_cpu, &s_sun_gpu))
				return false;
			s_sun_allocated = true;
		}
		D3D11_TEXTURE2D_DESC d = {};
		d.Width = w;
		d.Height = h;
		d.MipLevels = d.ArraySize = 1;
		d.Format = DXGI_FORMAT_R8_UNORM;
		d.SampleDesc.Count = 1;
		d.Usage = D3D11_USAGE_DEFAULT;
		d.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
		if (FAILED(HW.pDevice->CreateTexture2D(&d, nullptr, &s_sun)))
		{
			Msg("! RTX: sun mask %ux%u failed", w, h);
			return false;
		}
		D3D12_UNORDERED_ACCESS_VIEW_DESC u = {};
		u.Format = DXGI_FORMAT_R8_UNORM;
		u.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
		HW.pDevice->Native()->CreateUnorderedAccessView(s_sun->Native(), nullptr, &u, s_sun_cpu);
		s_sun_tex = DEV->_CreateTexture(kSunMaskName);
		s_sun_tex->surface_set(s_sun);
		s_sun_w = w;
		s_sun_h = h;
		return true;
	}

	// Soft sun shadows: 1-spp (shadow, blocker_dist) raw buffer + ping-pong RGBA16F history + motion vector SRV
	ID3DTexture2D* s_sun_raw = nullptr;
	StaticView s_sun_raw_uav = {}, s_sun_raw_srv = {};
	bool s_sun_raw_views_alloc = false;
	ID3DTexture2D* s_sun_hist[2] = {};
	D3D12_CPU_DESCRIPTOR_HANDLE s_sun_hist_uav_cpu[2] = {};
	D3D12_GPU_DESCRIPTOR_HANDLE s_sun_hist_uav_gpu[2] = {};
	StaticView s_sun_hist_srv[2] = {};
	bool s_sun_hist_views_alloc = false;
	u32 s_sun_soft_w = 0, s_sun_soft_h = 0;

	StaticView s_mv_srv = {};
	bool s_mv_allocated = false;
	ID3D12Resource* s_mv_res = nullptr;

	u32 s_sun_hist_idx = 0;
	u32 s_sun_frame = 0;
	u32 s_sun_last_frame = 0;
	bool s_sun_hist_reset = true;
	bool s_sun_sigma_used = false;
	Fmatrix s_sun_prev_vp = Fidentity;
	Fmatrix s_sun_prev_view = Fidentity;
	Fmatrix s_sun_prev_proj = Fidentity;
	Fvector s_sun_prev_cam_pos = { 0.f, 0.f, 0.f };
	Fvector s_sun_prev_cam_dir = { 0.f, 0.f, 1.f };
	Fvector s_sun_prev_dir = { 0.f, 1.f, 0.f };
	float s_sun_prev_angle = 0.53f;
	int s_sun_prev_soft = 0;
	int s_sun_prev_denoiser = -1;

	void release_sun_soft()
	{
		safe_release(s_sun_raw);
		safe_release(s_sun_hist[0]);
		safe_release(s_sun_hist[1]);
		s_sun_soft_w = s_sun_soft_h = 0;
		s_sun_hist_reset = true;
	}

#ifdef XR_NRD_SDK
	// NVIDIA NRD SIGMA_SHADOW resources (without NRI: dispatches recorded directly on DX12 command list)
	const u32 kNrdFrames = 4;
	const u32 kNrdMaxDispatches = 24;
	const u32 kNrdCbStride = 1024; // 256-aligned, >= Sigma SharedConstants (which exceeds 512 bytes)
	nrd::Instance* s_nrd_inst = nullptr;
	u32 s_nrd_w = 0, s_nrd_h = 0;
	bool s_nrd_failed = false;
	ID3D12RootSignature* s_nrd_root = nullptr;
	std::vector<ID3D12PipelineState*> s_nrd_psos;
	std::vector<ID3DTexture2D*> s_nrd_pool; // permanent + transient pool textures
	ID3DTexture2D* s_nrd_viewz = nullptr;
	ID3DTexture2D* s_nrd_norm = nullptr;
	ID3DTexture2D* s_nrd_penumbra = nullptr;
	StaticView s_nrd_viewz_uav = {}, s_nrd_norm_uav = {}, s_nrd_pen_uav = {};
	bool s_nrd_rt_views = false;
	ID3D12DescriptorHeap* s_nrd_cpu_heap = nullptr; // non-shader-visible SRV/UAV descriptors for CopyDescriptorsSimple
	UINT s_nrd_cpu_inc = 0;
	u32 s_nrd_perm_count = 0;
	// CPU heap layout: [0..pool*2-1] pool SRV/UAV, then 5 user slots (viewz, norm, penumbra, mv, out_shadow) * 2 (SRV, UAV)
	ID3D12Resource* s_nrd_cb = nullptr;
	u8* s_nrd_cb_ptr = nullptr;
	ID3D12QueryHeap* s_nrd_qheap = nullptr;
	ID3D12Resource* s_nrd_qread = nullptr;
	u64 s_nrd_qfreq = 0;
	u32 s_nrd_frame = 0;
	u32 s_nrd_qidx = 0;
	float s_nrd_gpu_ms = 0.f;
	ID3D12Resource* s_nrd_mv_cached = nullptr;

	DXGI_FORMAT nrd_to_dxgi(nrd::Format f)
	{
		// RTX: the whole nrd::Format list (REBLUR's pool uses more formats than SIGMA's)
		switch (f)
		{
		case nrd::Format::R8_UNORM: return DXGI_FORMAT_R8_UNORM;
		case nrd::Format::R8_SNORM: return DXGI_FORMAT_R8_SNORM;
		case nrd::Format::R8_UINT: return DXGI_FORMAT_R8_UINT;
		case nrd::Format::R8_SINT: return DXGI_FORMAT_R8_SINT;
		case nrd::Format::RG8_UNORM: return DXGI_FORMAT_R8G8_UNORM;
		case nrd::Format::RG8_SNORM: return DXGI_FORMAT_R8G8_SNORM;
		case nrd::Format::RG8_UINT: return DXGI_FORMAT_R8G8_UINT;
		case nrd::Format::RG8_SINT: return DXGI_FORMAT_R8G8_SINT;
		case nrd::Format::RGBA8_UNORM: return DXGI_FORMAT_R8G8B8A8_UNORM;
		case nrd::Format::RGBA8_SNORM: return DXGI_FORMAT_R8G8B8A8_SNORM;
		case nrd::Format::RGBA8_UINT: return DXGI_FORMAT_R8G8B8A8_UINT;
		case nrd::Format::RGBA8_SINT: return DXGI_FORMAT_R8G8B8A8_SINT;
		case nrd::Format::RGBA8_SRGB: return DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
		case nrd::Format::R16_UNORM: return DXGI_FORMAT_R16_UNORM;
		case nrd::Format::R16_SNORM: return DXGI_FORMAT_R16_SNORM;
		case nrd::Format::R16_UINT: return DXGI_FORMAT_R16_UINT;
		case nrd::Format::R16_SINT: return DXGI_FORMAT_R16_SINT;
		case nrd::Format::R16_SFLOAT: return DXGI_FORMAT_R16_FLOAT;
		case nrd::Format::RG16_UNORM: return DXGI_FORMAT_R16G16_UNORM;
		case nrd::Format::RG16_SNORM: return DXGI_FORMAT_R16G16_SNORM;
		case nrd::Format::RG16_UINT: return DXGI_FORMAT_R16G16_UINT;
		case nrd::Format::RG16_SINT: return DXGI_FORMAT_R16G16_SINT;
		case nrd::Format::RG16_SFLOAT: return DXGI_FORMAT_R16G16_FLOAT;
		case nrd::Format::RGBA16_UNORM: return DXGI_FORMAT_R16G16B16A16_UNORM;
		case nrd::Format::RGBA16_SNORM: return DXGI_FORMAT_R16G16B16A16_SNORM;
		case nrd::Format::RGBA16_UINT: return DXGI_FORMAT_R16G16B16A16_UINT;
		case nrd::Format::RGBA16_SINT: return DXGI_FORMAT_R16G16B16A16_SINT;
		case nrd::Format::RGBA16_SFLOAT: return DXGI_FORMAT_R16G16B16A16_FLOAT;
		case nrd::Format::R32_UINT: return DXGI_FORMAT_R32_UINT;
		case nrd::Format::R32_SINT: return DXGI_FORMAT_R32_SINT;
		case nrd::Format::R32_SFLOAT: return DXGI_FORMAT_R32_FLOAT;
		case nrd::Format::RG32_UINT: return DXGI_FORMAT_R32G32_UINT;
		case nrd::Format::RG32_SINT: return DXGI_FORMAT_R32G32_SINT;
		case nrd::Format::RG32_SFLOAT: return DXGI_FORMAT_R32G32_FLOAT;
		case nrd::Format::RGB32_UINT: return DXGI_FORMAT_R32G32B32_UINT;
		case nrd::Format::RGB32_SINT: return DXGI_FORMAT_R32G32B32_SINT;
		case nrd::Format::RGB32_SFLOAT: return DXGI_FORMAT_R32G32B32_FLOAT;
		case nrd::Format::RGBA32_UINT: return DXGI_FORMAT_R32G32B32A32_UINT;
		case nrd::Format::RGBA32_SINT: return DXGI_FORMAT_R32G32B32A32_SINT;
		case nrd::Format::RGBA32_SFLOAT: return DXGI_FORMAT_R32G32B32A32_FLOAT;
		case nrd::Format::R10_G10_B10_A2_UNORM: return DXGI_FORMAT_R10G10B10A2_UNORM;
		case nrd::Format::R10_G10_B10_A2_UINT: return DXGI_FORMAT_R10G10B10A2_UINT;
		case nrd::Format::R11_G11_B10_UFLOAT: return DXGI_FORMAT_R11G11B10_FLOAT;
		case nrd::Format::R9_G9_B9_E5_UFLOAT: return DXGI_FORMAT_R9G9B9E5_SHAREDEXP;
		default: return DXGI_FORMAT_UNKNOWN;
		}
	}

	D3D12_CPU_DESCRIPTOR_HANDLE nrd_cpu_slot(u32 slot, bool is_uav)
	{
		D3D12_CPU_DESCRIPTOR_HANDLE h = s_nrd_cpu_heap->GetCPUDescriptorHandleForHeapStart();
		h.ptr += SIZE_T(slot * 2u + (is_uav ? 1u : 0u)) * s_nrd_cpu_inc;
		return h;
	}

	void nrd_create_views(ID3D12Resource* res, DXGI_FORMAT fmt, u32 slot, bool need_uav)
	{
		ID3D12Device* dev = HW.pDevice->Native();
		D3D12_SHADER_RESOURCE_VIEW_DESC sv = {};
		sv.Format = fmt;
		sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
		sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
		sv.Texture2D.MipLevels = 1;
		dev->CreateShaderResourceView(res, &sv, nrd_cpu_slot(slot, false));
		if (need_uav)
		{
			D3D12_UNORDERED_ACCESS_VIEW_DESC uv = {};
			uv.Format = fmt;
			uv.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
			dev->CreateUnorderedAccessView(res, nullptr, &uv, nrd_cpu_slot(slot, true));
		}
	}

	void release_nrd_sigma()
	{
		for (ID3D12PipelineState* p : s_nrd_psos)
			if (p)
				p->Release();
		s_nrd_psos.clear();
		for (ID3DTexture2D* t : s_nrd_pool)
			safe_release(t);
		s_nrd_pool.clear();
		safe_release(s_nrd_viewz);
		safe_release(s_nrd_norm);
		safe_release(s_nrd_penumbra);
		safe_release(s_nrd_cpu_heap);
		if (s_nrd_cb)
			s_nrd_cb->Unmap(0, nullptr);
		s_nrd_cb_ptr = nullptr;
		safe_release(s_nrd_cb);
		safe_release(s_nrd_qheap);
		safe_release(s_nrd_qread);
		safe_release(s_nrd_root);
		if (s_nrd_inst)
		{
			nrd::DestroyInstance(*s_nrd_inst);
			s_nrd_inst = nullptr;
		}
		s_nrd_w = s_nrd_h = 0;
		s_nrd_perm_count = 0;
		s_nrd_qidx = 0;
		s_nrd_gpu_ms = 0.f;
		s_nrd_mv_cached = nullptr;
		s_nrd_failed = false;
	}

	bool ensure_nrd_sigma(u32 w, u32 h)
	{
		if (s_nrd_inst && s_nrd_w == w && s_nrd_h == h)
			return true;
		if (s_nrd_failed)
			return false;
		if (s_nrd_inst || s_nrd_viewz)
			HW.pDevice->WaitIdle();
		release_nrd_sigma();
		s_nrd_failed = true;

		if (!s_nrd_rt_views)
		{
			if (!alloc_view(s_nrd_viewz_uav) || !alloc_view(s_nrd_norm_uav) || !alloc_view(s_nrd_pen_uav))
				return false;
			s_nrd_rt_views = true;
		}

		const nrd::DenoiserDesc dd = { 1, nrd::Denoiser::SIGMA_SHADOW };
		nrd::InstanceCreationDesc icd = {};
		icd.denoisers = &dd;
		icd.denoisersNum = 1;
		if (nrd::CreateInstance(icd, s_nrd_inst) != nrd::Result::SUCCESS || !s_nrd_inst)
		{
			Msg("! RTX: nrd::CreateInstance(SIGMA_SHADOW) failed");
			return false;
		}
		const nrd::InstanceDesc* desc = nrd::GetInstanceDesc(*s_nrd_inst);
		if (!desc)
			return false;

		ID3D12Device* dev = HW.pDevice->Native();

		// Root signature matching NRD HLSL bindings: b0 space1 CBV, t0.. space0 SRVs, u0.. space0 UAVs, s0/s1 space1 static samplers
		{
			const UINT max_srv = _max(desc->descriptorPoolDesc.perSetTexturesMaxNum, 1u);
			const UINT max_uav = _max(desc->descriptorPoolDesc.perSetStorageTexturesMaxNum, 1u);
			D3D12_DESCRIPTOR_RANGE1 r_srv = { D3D12_DESCRIPTOR_RANGE_TYPE_SRV, max_srv, desc->resourcesBaseRegisterIndex,
			                                  desc->resourcesSpaceIndex, D3D12_DESCRIPTOR_RANGE_FLAG_DESCRIPTORS_VOLATILE, 0 };
			D3D12_DESCRIPTOR_RANGE1 r_uav = { D3D12_DESCRIPTOR_RANGE_TYPE_UAV, max_uav, desc->resourcesBaseRegisterIndex,
			                                  desc->resourcesSpaceIndex, D3D12_DESCRIPTOR_RANGE_FLAG_DESCRIPTORS_VOLATILE, 0 };
			D3D12_ROOT_PARAMETER1 rp[3] = {};
			rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
			rp[0].Descriptor = { desc->constantBufferRegisterIndex, desc->constantBufferAndSamplersSpaceIndex, D3D12_ROOT_DESCRIPTOR_FLAG_NONE };
			rp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
			rp[1].DescriptorTable = { 1, &r_srv };
			rp[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
			rp[2].DescriptorTable = { 1, &r_uav };

			D3D12_STATIC_SAMPLER_DESC smp[2] = {};
			for (u32 i = 0; i < _min(desc->samplersNum, 2u); ++i)
			{
				const bool linear = desc->samplers[i] == nrd::Sampler::LINEAR_CLAMP;
				smp[i].Filter = linear ? D3D12_FILTER_MIN_MAG_MIP_LINEAR : D3D12_FILTER_MIN_MAG_MIP_POINT;
				smp[i].AddressU = smp[i].AddressV = smp[i].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
				smp[i].MaxLOD = D3D12_FLOAT32_MAX;
				smp[i].ShaderRegister = desc->samplersBaseRegisterIndex + i;
				smp[i].RegisterSpace = desc->constantBufferAndSamplersSpaceIndex;
				smp[i].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
			}
			D3D12_VERSIONED_ROOT_SIGNATURE_DESC rs = {};
			rs.Version = D3D_ROOT_SIGNATURE_VERSION_1_1;
			rs.Desc_1_1 = { _countof(rp), rp, _min(desc->samplersNum, 2u), smp, D3D12_ROOT_SIGNATURE_FLAG_NONE };
			ID3DBlob* blob = nullptr;
			ID3DBlob* err = nullptr;
			HRESULT hr = D3D12SerializeVersionedRootSignature(&rs, &blob, &err);
			if (SUCCEEDED(hr))
				hr = dev->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&s_nrd_root));
			if (FAILED(hr))
			{
				Msg("! RTX: NRD root signature failed (0x%08x) %s", hr, err ? (const char*)err->GetBufferPointer() : "");
				safe_release(blob);
				safe_release(err);
				release_nrd_sigma();
				s_nrd_failed = true;
				return false;
			}
			safe_release(blob);
			safe_release(err);
		}

		s_nrd_psos.resize(desc->pipelinesNum, nullptr);
		for (u32 i = 0; i < desc->pipelinesNum; ++i)
		{
			const nrd::PipelineDesc& pd = desc->pipelines[i];
			if (!pd.computeShaderDXIL.bytecode || !pd.computeShaderDXIL.size)
			{
				Msg("! RTX: NRD pipeline %u missing DXIL bytecode", i);
				release_nrd_sigma();
				s_nrd_failed = true;
				return false;
			}
			D3D12_COMPUTE_PIPELINE_STATE_DESC cd = {};
			cd.pRootSignature = s_nrd_root;
			cd.CS = { pd.computeShaderDXIL.bytecode, SIZE_T(pd.computeShaderDXIL.size) };
			if (FAILED(dev->CreateComputePipelineState(&cd, IID_PPV_ARGS(&s_nrd_psos[i]))))
			{
				Msg("! RTX: NRD pipeline %u (%s) failed", i, pd.shaderIdentifier);
				release_nrd_sigma();
				s_nrd_failed = true;
				return false;
			}
		}

		// Permanent + transient pool textures
		s_nrd_perm_count = desc->permanentPoolSize;
		const u32 pool_n = desc->permanentPoolSize + desc->transientPoolSize;
		s_nrd_pool.resize(pool_n, nullptr);
		u64 pool_bytes = 0;
		for (u32 i = 0; i < pool_n; ++i)
		{
			const nrd::TextureDesc& td = (i < desc->permanentPoolSize) ? desc->permanentPool[i] : desc->transientPool[i - desc->permanentPoolSize];
			const DXGI_FORMAT fmt = nrd_to_dxgi(td.format);
			if (fmt == DXGI_FORMAT_UNKNOWN)
			{
				Msg("! RTX: unsupported NRD format %u", u32(td.format));
				release_nrd_sigma();
				s_nrd_failed = true;
				return false;
			}
			D3D11_TEXTURE2D_DESC d = {};
			d.Width = (w + td.downsampleFactor - 1) / td.downsampleFactor;
			d.Height = (h + td.downsampleFactor - 1) / td.downsampleFactor;
			d.MipLevels = d.ArraySize = 1;
			d.Format = fmt;
			d.SampleDesc.Count = 1;
			d.Usage = D3D11_USAGE_DEFAULT;
			d.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
			if (FAILED(HW.pDevice->CreateTexture2D(&d, nullptr, &s_nrd_pool[i])))
			{
				Msg("! RTX: NRD pool texture %u (%ux%u) failed", i, d.Width, d.Height);
				release_nrd_sigma();
				s_nrd_failed = true;
				return false;
			}
			pool_bytes += u64(d.Width) * d.Height * (fmt == DXGI_FORMAT_R32_UINT || fmt == DXGI_FORMAT_R8G8B8A8_UNORM ? 4 : (fmt == DXGI_FORMAT_R16_FLOAT || fmt == DXGI_FORMAT_R8G8_UNORM ? 2 : 1));
		}

		// User-provided NRD input textures (IN_VIEWZ, IN_NORMAL_ROUGHNESS, IN_PENUMBRA)
		auto make_user_tex = [&](ID3DTexture2D*& tex, DXGI_FORMAT fmt, StaticView& uav_view) -> bool {
			D3D11_TEXTURE2D_DESC d = {};
			d.Width = w;
			d.Height = h;
			d.MipLevels = d.ArraySize = 1;
			d.Format = fmt;
			d.SampleDesc.Count = 1;
			d.Usage = D3D11_USAGE_DEFAULT;
			d.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
			if (FAILED(HW.pDevice->CreateTexture2D(&d, nullptr, &tex)))
				return false;
			D3D12_UNORDERED_ACCESS_VIEW_DESC u = {};
			u.Format = fmt;
			u.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
			dev->CreateUnorderedAccessView(tex->Native(), nullptr, &u, uav_view.cpu);
			return true;
		};
		if (!make_user_tex(s_nrd_viewz, DXGI_FORMAT_R32_FLOAT, s_nrd_viewz_uav) ||
		    !make_user_tex(s_nrd_norm, DXGI_FORMAT_R10G10B10A2_UNORM, s_nrd_norm_uav) ||
		    !make_user_tex(s_nrd_penumbra, DXGI_FORMAT_R16_FLOAT, s_nrd_pen_uav))
		{
			Msg("! RTX: NRD input textures %ux%u failed", w, h);
			release_nrd_sigma();
			s_nrd_failed = true;
			return false;
		}
		pool_bytes += u64(w) * h * (4 + 4 + 2);

		// CPU descriptor heap: [0..pool_n-1] pool, +0 viewz, +1 norm, +2 penumbra, +3 mv, +4 out_shadow (2 views each: SRV, UAV)
		D3D12_DESCRIPTOR_HEAP_DESC hd = {};
		hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
		hd.NumDescriptors = (pool_n + 5u) * 2u;
		hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
		if (FAILED(dev->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&s_nrd_cpu_heap))))
		{
			release_nrd_sigma();
			s_nrd_failed = true;
			return false;
		}
		s_nrd_cpu_inc = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
		for (u32 i = 0; i < pool_n; ++i)
		{
			const nrd::TextureDesc& td = (i < desc->permanentPoolSize) ? desc->permanentPool[i] : desc->transientPool[i - desc->permanentPoolSize];
			nrd_create_views(s_nrd_pool[i]->Native(), nrd_to_dxgi(td.format), i, true);
		}
		nrd_create_views(s_nrd_viewz->Native(), DXGI_FORMAT_R32_FLOAT, pool_n + 0, false);
		nrd_create_views(s_nrd_norm->Native(), DXGI_FORMAT_R10G10B10A2_UNORM, pool_n + 1, false);
		nrd_create_views(s_nrd_penumbra->Native(), DXGI_FORMAT_R16_FLOAT, pool_n + 2, false);
		nrd_create_views(s_sun->Native(), DXGI_FORMAT_R8_UNORM, pool_n + 4, true);

		s_nrd_cb = create_buffer(u64(kNrdFrames) * kNrdMaxDispatches * kNrdCbStride, D3D12_HEAP_TYPE_UPLOAD,
		                         D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ);
		void* cb_map = nullptr;
		if (!s_nrd_cb || FAILED(s_nrd_cb->Map(0, nullptr, &cb_map)))
		{
			release_nrd_sigma();
			s_nrd_failed = true;
			return false;
		}
		s_nrd_cb_ptr = static_cast<u8*>(cb_map);

		D3D12_QUERY_HEAP_DESC qd = {};
		qd.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
		qd.Count = kNrdFrames * 2u;
		if (SUCCEEDED(dev->CreateQueryHeap(&qd, IID_PPV_ARGS(&s_nrd_qheap))))
		{
			s_nrd_qread = create_buffer(u64(kNrdFrames) * 16u, D3D12_HEAP_TYPE_READBACK,
			                            D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST);
			if (HW.pDevice->Queue())
				HW.pDevice->Queue()->GetTimestampFrequency(&s_nrd_qfreq);
		}

		s_nrd_w = w;
		s_nrd_h = h;
		s_nrd_mv_cached = nullptr;
		s_nrd_failed = false;
		const nrd::LibraryDesc* ld = nrd::GetLibraryDesc();
		Msg("* RTX: NRD SIGMA v%u.%u.%u initialized (%ux%u, %u dispatches/pipelines, %.1f MB)",
		    ld->versionMajor, ld->versionMinor, ld->versionBuild, w, h, desc->pipelinesNum, double(pool_bytes) / 1048576.0);
		return true;
	}
#endif

	bool ensure_sun_soft(u32 w, u32 h)
	{
		if (s_sun_raw && s_sun_hist[0] && s_sun_hist[1] && s_sun_soft_w == w && s_sun_soft_h == h)
			return true;
		if (s_sun_raw || s_sun_hist[0] || s_sun_hist[1])
			HW.pDevice->WaitIdle();
		release_sun_soft();
		if (!s_sun_raw_views_alloc)
		{
			if (!alloc_view(s_sun_raw_uav) || !alloc_view(s_sun_raw_srv))
				return false;
			s_sun_raw_views_alloc = true;
		}
		if (!s_sun_hist_views_alloc)
		{
			for (int i = 0; i < 2; i++)
				if (!HW.pContext->AllocStaticDescriptor(&s_sun_hist_uav_cpu[i], &s_sun_hist_uav_gpu[i]) || !alloc_view(s_sun_hist_srv[i]))
					return false;
			s_sun_hist_views_alloc = true;
		}
		ID3D12Device* dev = HW.pDevice->Native();

		D3D11_TEXTURE2D_DESC dr = {};
		dr.Width = w;
		dr.Height = h;
		dr.MipLevels = dr.ArraySize = 1;
		dr.Format = DXGI_FORMAT_R16G16_FLOAT;
		dr.SampleDesc.Count = 1;
		dr.Usage = D3D11_USAGE_DEFAULT;
		dr.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
		if (FAILED(HW.pDevice->CreateTexture2D(&dr, nullptr, &s_sun_raw)))
		{
			Msg("! RTX: sun soft raw %ux%u failed", w, h);
			return false;
		}
		D3D12_UNORDERED_ACCESS_VIEW_DESC u = {};
		u.Format = DXGI_FORMAT_R16G16_FLOAT;
		u.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
		dev->CreateUnorderedAccessView(s_sun_raw->Native(), nullptr, &u, s_sun_raw_uav.cpu);
		D3D12_SHADER_RESOURCE_VIEW_DESC s = {};
		s.Format = DXGI_FORMAT_R16G16_FLOAT;
		s.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
		s.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
		s.Texture2D.MipLevels = 1;
		dev->CreateShaderResourceView(s_sun_raw->Native(), &s, s_sun_raw_srv.cpu);

		D3D11_TEXTURE2D_DESC dh = dr;
		dh.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
		u.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
		s.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
		for (int i = 0; i < 2; i++)
		{
			if (FAILED(HW.pDevice->CreateTexture2D(&dh, nullptr, &s_sun_hist[i])))
			{
				Msg("! RTX: sun soft history %ux%u failed", w, h);
				release_sun_soft();
				return false;
			}
			dev->CreateUnorderedAccessView(s_sun_hist[i]->Native(), nullptr, &u, s_sun_hist_uav_cpu[i]);
			dev->CreateShaderResourceView(s_sun_hist[i]->Native(), &s, s_sun_hist_srv[i].cpu);
		}
		s_sun_soft_w = w;
		s_sun_soft_h = h;
		s_sun_hist_reset = true;
		return true;
	}

	bool ensure_mv_srv(dx12::Resource* mv)
	{
		if (!mv || !mv->Native())
			return false;
		if (!s_mv_allocated)
		{
			if (!alloc_view(s_mv_srv))
				return false;
			s_mv_allocated = true;
		}
		if (s_mv_res == mv->Native())
			return true;
		if (s_mv_res)
			HW.pDevice->WaitIdle();
		D3D12_SHADER_RESOURCE_VIEW_DESC d = {};
		d.Format = mv->Native()->GetDesc().Format;
		if (d.Format == DXGI_FORMAT_R16G16B16A16_TYPELESS)
			d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
		d.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
		d.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
		d.Texture2D.MipLevels = 1;
		HW.pDevice->Native()->CreateShaderResourceView(mv->Native(), &d, s_mv_srv.cpu);
		s_mv_res = mv->Native();
		return true;
	}

	// The shared constants: clip -> world, the camera, the size, the mode, the instance mask
	// RTX: the upscaler's jitter (DLSS/FSR) as the SSS vertex shaders apply it: clip.xy += jitter * clip.w
	// (screenspace_mvectors.h). Zero without an upscaler and on 3D scope frames.
	Fvector2 upscale_jitter_ndc()
	{
		Fvector2 j = { 0.f, 0.f };
		if (RImplementation.upscale_jitter_on && !Device.m_SecondViewport.IsSVPFrame())
			j = RImplementation.upscale_jitter_ndc;
		return j;
	}

	void common_constants(float* c, u32 w, u32 h, u32 mode, Fmatrix* view_proj = nullptr)
	{
		using namespace DirectX;
		XMMATRIX vp = XMLoadFloat4x4(reinterpret_cast<const XMFLOAT4X4*>(&Device.mFullTransform));
		// RTX: primary rays through the point the jittered G-buffer sample shows. Through the pixel centre the rays
		// missed thin grass and edges every other frame under DLSS/FSR (half a pixel of the render resolution).
		const Fvector2 jit = upscale_jitter_ndc();
		if (jit.x != 0.f || jit.y != 0.f)
		{
			const XMMATRIX tj = XMMatrixSet(1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, jit.x, jit.y, 0.f, 1.f);
			vp = XMMatrixMultiply(vp, tj);
		}
		if (view_proj) XMStoreFloat4x4(reinterpret_cast<XMFLOAT4X4*>(view_proj), vp);
		XMMATRIX inv = XMMatrixInverse(nullptr, vp);
		XMStoreFloat4x4(reinterpret_cast<XMFLOAT4X4*>(c), inv);
		c[16] = Device.vCameraPosition.x;
		c[17] = Device.vCameraPosition.y;
		c[18] = Device.vCameraPosition.z;
		c[19] = 1000.f;
		u32* cu = reinterpret_cast<u32*>(c);
		cu[20] = w;
		cu[21] = h;
		cu[22] = mode;
		cu[23] = kMaskStatic | (ps_rtx_trees ? kMaskTrees : 0) | (ps_rtx_dyn ? kMaskDyn : 0) | (ps_rtx_grass ? kMaskGrass : 0);
		c[24] = Device.vCameraDirection.x;
		c[25] = Device.vCameraDirection.y;
		c[26] = Device.vCameraDirection.z;
		cu[27] = s_scene.grass_info_start;
	}

	void release_output()
	{
		safe_release(s_out_srv);
		safe_release(s_out);
		s_w = s_h = 0;
	}

	bool ensure_output(u32 w, u32 h)
	{
		if (s_out && s_w == w && s_h == h)
			return true;
		if (s_out)
			HW.pDevice->WaitIdle(); // the UAV descriptor is rewritten: no frame may still use it
		release_output();
		if (!s_uav_allocated)
		{
			if (!HW.pContext->AllocStaticDescriptor(&s_uav_cpu, &s_uav_gpu))
			{
				Msg("! RTX: no static descriptor left");
				return false;
			}
			s_uav_allocated = true;
		}
		D3D11_TEXTURE2D_DESC d = {};
		d.Width = w;
		d.Height = h;
		d.MipLevels = d.ArraySize = 1;
		d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
		d.SampleDesc.Count = 1;
		d.Usage = D3D11_USAGE_DEFAULT;
		d.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
		if (FAILED(HW.pDevice->CreateTexture2D(&d, nullptr, &s_out)) ||
		    FAILED(HW.pDevice->CreateShaderResourceView(s_out, nullptr, &s_out_srv)))
		{
			Msg("! RTX: output %ux%u failed", w, h);
			release_output();
			return false;
		}
		D3D12_UNORDERED_ACCESS_VIEW_DESC u = {};
		u.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
		u.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
		HW.pDevice->Native()->CreateUnorderedAccessView(s_out->Native(), nullptr, &u, s_uav_cpu);
		s_w = w;
		s_h = h;
		return true;
	}

	//---------------------------------------------------------------------------------------------------------------
	// Blend over rt_Color (emulated D3D11 like r4_vrs's debug view)

	const char* kBlendShader =
		"Texture2D<float4> src : register(t0);\n"
		"float4 vs(uint id : SV_VertexID) : SV_Position\n"
		"{\n"
		"	float2 uv = float2((id << 1) & 2, id & 2);\n"
		"	return float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);\n"
		"}\n"
		"float4 ps(float4 pos : SV_Position) : SV_Target\n"
		"{\n"
		"	float4 c = src.Load(int3(pos.xy, 0));\n"
		"	if (c.a <= 0) discard;\n"
		"	return c;\n"
		"}\n";

	ID3DVertexShader* s_vs = nullptr;
	ID3DPixelShader* s_ps = nullptr;
	ID3DRasterizerState* s_rs = nullptr;
	ID3DDepthStencilState* s_ds = nullptr;
	ID3DBlendState* s_bs = nullptr;
	bool s_blend_failed = false;

	bool create_blend()
	{
		if (s_ps)
			return true;
		if (s_blend_failed)
			return false;
		ID3DBlob* vs = nullptr;
		ID3DBlob* ps = nullptr;
		ID3DBlob* err = nullptr;
		HRESULT hr = D3DCompile(kBlendShader, xr_strlen(kBlendShader), "rtx_blend", nullptr, nullptr, "vs", "vs_5_0", 0, 0, &vs, &err);
		if (SUCCEEDED(hr))
			hr = D3DCompile(kBlendShader, xr_strlen(kBlendShader), "rtx_blend", nullptr, nullptr, "ps", "ps_5_0", 0, 0, &ps, &err);
		if (SUCCEEDED(hr))
			hr = HW.pDevice->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &s_vs);
		if (SUCCEEDED(hr))
			hr = HW.pDevice->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &s_ps);
		if (SUCCEEDED(hr))
		{
			D3D11_RASTERIZER_DESC rd = {};
			rd.FillMode = D3D11_FILL_SOLID;
			rd.CullMode = D3D11_CULL_NONE;
			rd.DepthClipEnable = TRUE;
			hr = HW.pDevice->CreateRasterizerState(&rd, &s_rs);
		}
		if (SUCCEEDED(hr))
		{
			D3D11_DEPTH_STENCIL_DESC dd = {};
			hr = HW.pDevice->CreateDepthStencilState(&dd, &s_ds);
		}
		if (SUCCEEDED(hr))
		{
			D3D11_BLEND_DESC bl = {};
			D3D11_RENDER_TARGET_BLEND_DESC& b = bl.RenderTarget[0];
			b.BlendEnable = TRUE;
			b.SrcBlend = D3D11_BLEND_SRC_ALPHA;
			b.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
			b.BlendOp = D3D11_BLEND_OP_ADD;
			b.SrcBlendAlpha = D3D11_BLEND_ZERO;
			b.DestBlendAlpha = D3D11_BLEND_ONE;
			b.BlendOpAlpha = D3D11_BLEND_OP_ADD;
			b.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
			hr = HW.pDevice->CreateBlendState(&bl, &s_bs);
		}
		if (FAILED(hr))
		{
			Msg("! RTX: blend setup failed: %s", err ? (const char*)err->GetBufferPointer() : "");
			s_blend_failed = true;
		}
		safe_release(vs);
		safe_release(ps);
		safe_release(err);
		return !s_blend_failed;
	}

	void release_blend()
	{
		safe_release(s_vs);
		safe_release(s_ps);
		safe_release(s_rs);
		safe_release(s_ds);
		safe_release(s_bs);
		s_blend_failed = false;
	}

	// Buffers and textures the passes read, in a combined raster + compute state; texture views track streaming
	struct Read
	{
		dx12::Resource* res;
		D3D12_RESOURCE_STATES state;
	};
	void scene_reads(std::vector<Read>& reads, bool include_all_mats)
	{
		reads.clear();
		for (BufferView& b : s_scene.buffers)
		{
			if (!include_all_mats && !b.alpha_used)
				continue;
			D3D12_RESOURCE_STATES st = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
			if (b.res->m_bind & D3D11_BIND_VERTEX_BUFFER)
				st |= D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER;
			if (b.res->m_bind & D3D11_BIND_INDEX_BUFFER)
				st |= D3D12_RESOURCE_STATE_INDEX_BUFFER;
			reads.push_back({ b.res, st });
		}
		bool waited = false;
		for (LeafTexture& t : s_scene.textures)
		{
			if (!include_all_mats && !t.used_in_alpha)
				continue;
			dx12::Resource* s = t.tex._get() ? t.tex->surface_get() : nullptr;
			if (s && (!s->Native() || s->m_dimension != D3D11_RESOURCE_DIMENSION_TEXTURE2D))
			{
				s->Release();
				s = nullptr;
			}
			ID3D12Resource* native = s ? s->Native() : nullptr;
			if (s != t.held || native != t.native)
			{
				if (!waited)
				{
					HW.pDevice->WaitIdle();
					waited = true;
				}
				texture_view(native, t.view.cpu);
				safe_release(t.held);
				t.held = s;
				t.native = native;
			}
			else if (s)
			{
				s->Release(); // duplicate ref; t.held keeps the live reference
			}
			if (t.held && t.native)
				reads.push_back({ t.held, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE });
		}
	}

	// Device-lifetime env constant buffers (b1) and sky/env cubemap SRVs on a 4-frame ring
	ID3D12Resource* s_env_cb_ring[Scene::kRing] = {};
	ID3D12Resource* s_mat_buf[Scene::kRing] = {};
	StaticView s_mat_views[Scene::kRing] = {};
	StaticView s_sky_views[Scene::kRing][4] = {};
	ID3D12Resource* s_sky_natives[Scene::kRing][4] = {};
	bool s_sky_views_alloc = false;
	u32 s_env_ring_slot = 0;
	u32 s_env_last_frame = u32(-1);
	D3D12_GPU_VIRTUAL_ADDRESS s_env_cb_va = 0;
	// RTX: local lights for hit shading / fog / ReSTIR, kLightsMax per env ring slot, persistently mapped
	ID3D12Resource* s_gi_lights_buf = nullptr;
	GILightGPU* s_gi_lights_ptr = nullptr;
	StaticView s_gi_lights_srv = {};
	bool s_gi_lights_view = false;
	u32 s_gi_lights_frame = u32(-1);
	u32 s_gi_lights_n = 0;
	u32 s_gi_lights_static_skipped = 0; // RTX: xrLC static lights left out (the R4 raster does not draw them)
	xr_vector<const light*> s_gi_lights_prev; // RTX: last frame's set, kept with a bonus so it does not reshuffle
	xr_vector<const light*> s_frame_lights_cpu; // RTX: lights uploaded this frame, indexed identically to GPU buffer
	std::unordered_set<const light*> s_restir_covered; // RTX: lights evaluated by ReSTIR DI (skipped on raster)
	float s_restir_ms = 0.f;

	// RTX: projector texture SRV cache for spot lights with custom cookie textures
	struct ProjTexEntry
	{
		StaticView view = {};
		dx12::Resource* held = nullptr;
		ID3D12Resource* native = nullptr;
	};
	std::unordered_map<CTexture*, ProjTexEntry> s_proj_cache;
	xr_vector<dx12::Resource*> s_proj_reads;

	u32 proj_tex_srv(CTexture* tx)
	{
		if (!tx)
			return 0xFFFFFFFFu;
		dx12::Resource* s = tx->surface_get();
		if (!s)
			return 0xFFFFFFFFu;
		if (!s->Native() || s->m_dimension != D3D11_RESOURCE_DIMENSION_TEXTURE2D)
		{
			s->Release();
			return 0xFFFFFFFFu;
		}
		auto it = s_proj_cache.find(tx);
		if (it == s_proj_cache.end())
		{
			ProjTexEntry e;
			if (!alloc_view(e.view))
			{
				s->Release();
				return 0xFFFFFFFFu;
			}
			texture_view(s->Native(), e.view.cpu);
			e.held = s;
			e.native = s->Native();
			it = s_proj_cache.emplace(tx, e).first;
		}
		else
		{
			if (it->second.native != s->Native())
			{
				if (it->second.held)
					it->second.held->Release();
				it->second.held = s;
				it->second.native = s->Native();
				texture_view(s->Native(), it->second.view.cpu);
			}
			else
			{
				s->Release();
			}
		}
		if (it->second.held && std::find(s_proj_reads.begin(), s_proj_reads.end(), it->second.held) == s_proj_reads.end())
			s_proj_reads.push_back(it->second.held);
		return it->second.view.index;
	}

	void release_proj_cache()
	{
		for (auto& kv : s_proj_cache)
		{
			if (kv.second.held)
				kv.second.held->Release();
			if (HW.pContext && kv.second.view.cpu.ptr)
				HW.pContext->FreeStaticDescriptor(kv.second.view.cpu);
		}
		s_proj_cache.clear();
		s_proj_reads.clear();
	}

	// RTX: GPU world-space light grid (32x16x32 = 16384 cells, 8 m each = +-128 m XZ / +-64 m Y)
	static constexpr u32 kLightGridDims[3] = { 32u, 16u, 32u };
	static constexpr u32 kLightGridCells = kLightGridDims[0] * kLightGridDims[1] * kLightGridDims[2]; // 16384
	static constexpr float kLightGridCell = 8.0f;
	static constexpr u32 kLightGridMaxIndices = 262144u;
	struct StructBuf
	{
		ID3DBuffer* buf = nullptr;
		StaticView srv = {};
		StaticView uav = {};
		bool alloc = false;
	};
	StructBuf s_lg_counts, s_lg_offsets, s_lg_group_sums, s_lg_indices;
	ID3D12PipelineState* s_lg_count_pso = nullptr;
	ID3D12PipelineState* s_lg_scan_pso = nullptr;
	ID3D12PipelineState* s_lg_fill_pso = nullptr;
	bool s_lg_count_failed = false, s_lg_scan_failed = false, s_lg_fill_failed = false;
	u32 s_lg_built_frame = u32(-1);
	float s_lg_origin[3] = { 0.f, 0.f, 0.f };

	bool make_struct_buf(StructBuf& sb, u32 count, u32 stride)
	{
		if (sb.buf && sb.alloc)
			return true;
		if (!sb.alloc)
		{
			if (!alloc_view(sb.srv) || !alloc_view(sb.uav))
				return false;
			sb.alloc = true;
		}
		safe_release(sb.buf);
		D3D11_BUFFER_DESC bd = {};
		bd.ByteWidth = count * stride;
		bd.Usage = D3D11_USAGE_DEFAULT;
		bd.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
		bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
		bd.StructureByteStride = stride;
		if (FAILED(HW.pDevice->CreateBuffer(&bd, nullptr, &sb.buf)) || !sb.buf)
			return false;
		struct_buffer_view(sb.buf->Native(), count, stride, sb.srv.cpu);
		struct_buffer_uav(sb.buf->Native(), count, stride, sb.uav.cpu);
		return true;
	}

	void release_struct_buf(StructBuf& sb)
	{
		safe_release(sb.buf);
		if (sb.alloc && HW.pContext)
		{
			HW.pContext->FreeStaticDescriptor(sb.srv.cpu);
			HW.pContext->FreeStaticDescriptor(sb.uav.cpu);
		}
		sb.alloc = false;
		sb.srv = sb.uav = {};
	}

	bool ensure_light_grid()
	{
		return make_struct_buf(s_lg_counts, kLightGridCells, 4u) &&
		       make_struct_buf(s_lg_offsets, kLightGridCells, 4u) &&
		       make_struct_buf(s_lg_group_sums, 64u, 4u) &&
		       make_struct_buf(s_lg_indices, kLightGridMaxIndices, 4u);
	}

	void release_light_grid()
	{
		release_struct_buf(s_lg_counts);
		release_struct_buf(s_lg_offsets);
		release_struct_buf(s_lg_group_sums);
		release_struct_buf(s_lg_indices);
		safe_release(s_lg_count_pso);
		safe_release(s_lg_scan_pso);
		safe_release(s_lg_fill_pso);
		s_lg_count_failed = s_lg_scan_failed = s_lg_fill_failed = false;
		s_lg_built_frame = u32(-1);
	}

	static constexpr u32 kAreaLightsMax = 128u;
	static constexpr u32 kAreaHashSize = 512u;
	ID3D12Resource* s_area_buf = nullptr;
	AreaEmitterGPU* s_area_ptr = nullptr;
	StaticView s_area_srv = {};
	bool s_area_view = false;
	ID3D12Resource* s_area_hash_buf = nullptr;
	u32* s_area_hash_ptr = nullptr;
	StaticView s_area_hash_srv = {};
	bool s_area_hash_view = false;
	u32 s_area_lights_n = 0;
	ID3D12Resource* s_res_remap_buf = nullptr;
	u32* s_res_remap_ptr = nullptr;
	StaticView s_res_remap_srv = {};
	bool s_res_remap_view = false;
	xr_vector<u64> s_prev_light_keys;

	bool ensure_area_lights_buf()
	{
		if (s_area_buf && s_area_view && s_area_hash_buf && s_area_hash_view)
			return true;
		if (!s_area_buf)
		{
			s_area_buf = create_buffer(u64(sizeof(AreaEmitterGPU)) * kAreaLightsMax * Scene::kRing, D3D12_HEAP_TYPE_UPLOAD,
			                           D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ);
			if (!s_area_buf) return false;
			void* p = nullptr;
			if (FAILED(s_area_buf->Map(0, nullptr, &p)) || !p) { safe_release(s_area_buf); return false; }
			s_area_ptr = static_cast<AreaEmitterGPU*>(p);
		}
		if (!s_area_view)
		{
			if (!alloc_view(s_area_srv)) return false;
			struct_buffer_view(s_area_buf, kAreaLightsMax * Scene::kRing, sizeof(AreaEmitterGPU), s_area_srv.cpu);
			s_area_view = true;
		}
		if (!s_area_hash_buf)
		{
			s_area_hash_buf = create_buffer(u64(kAreaHashSize) * 8u * Scene::kRing, D3D12_HEAP_TYPE_UPLOAD,
			                                D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ);
			if (!s_area_hash_buf) return false;
			void* p = nullptr;
			if (FAILED(s_area_hash_buf->Map(0, nullptr, &p)) || !p) { safe_release(s_area_hash_buf); return false; }
			s_area_hash_ptr = static_cast<u32*>(p);
			memset(s_area_hash_ptr, 0xFF, u64(kAreaHashSize) * 8u * Scene::kRing);
		}
		if (!s_area_hash_view)
		{
			if (!alloc_view(s_area_hash_srv)) return false;
			struct_buffer_view(s_area_hash_buf, kAreaHashSize * Scene::kRing, 8u, s_area_hash_srv.cpu);
			s_area_hash_view = true;
		}
		if (!s_res_remap_buf)
		{
			s_res_remap_buf = create_buffer(u64(kLightsMax) * 4u * Scene::kRing, D3D12_HEAP_TYPE_UPLOAD,
			                                D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ);
			if (s_res_remap_buf)
			{
				void* p = nullptr;
				if (SUCCEEDED(s_res_remap_buf->Map(0, nullptr, &p)) && p)
				{
					s_res_remap_ptr = static_cast<u32*>(p);
					memset(s_res_remap_ptr, 0xFF, u64(kLightsMax) * 4u * Scene::kRing);
				}
				else
				{
					safe_release(s_res_remap_buf);
				}
			}
		}
		if (s_res_remap_buf && !s_res_remap_view && alloc_view(s_res_remap_srv))
		{
			struct_buffer_view(s_res_remap_buf, kLightsMax * Scene::kRing, 4u, s_res_remap_srv.cpu);
			s_res_remap_view = true;
		}
		return true;
	}

	void release_area_lights_buf()
	{
		if (s_area_buf && s_area_ptr) s_area_buf->Unmap(0, nullptr);
		s_area_ptr = nullptr; safe_release(s_area_buf);
		if (s_area_view && HW.pContext) HW.pContext->FreeStaticDescriptor(s_area_srv.cpu);
		s_area_view = false; s_area_srv = {};
		if (s_area_hash_buf && s_area_hash_ptr) s_area_hash_buf->Unmap(0, nullptr);
		s_area_hash_ptr = nullptr; safe_release(s_area_hash_buf);
		if (s_area_hash_view && HW.pContext) HW.pContext->FreeStaticDescriptor(s_area_hash_srv.cpu);
		s_area_hash_view = false; s_area_hash_srv = {};
		if (s_res_remap_buf && s_res_remap_ptr) s_res_remap_buf->Unmap(0, nullptr);
		s_res_remap_ptr = nullptr; safe_release(s_res_remap_buf);
		if (s_res_remap_view && HW.pContext) HW.pContext->FreeStaticDescriptor(s_res_remap_srv.cpu);
		s_res_remap_view = false; s_res_remap_srv = {};
		s_prev_light_keys.clear();
		s_area_lights_n = 0;
	}

	bool ensure_gi_lights_buf()
	{
		ensure_area_lights_buf();
		if (s_gi_lights_buf && s_gi_lights_view)
			return true;
		if (!s_gi_lights_buf)
		{
			s_gi_lights_buf = create_buffer(u64(sizeof(GILightGPU)) * kLightsMax * Scene::kRing, D3D12_HEAP_TYPE_UPLOAD,
			                                D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ);
			if (!s_gi_lights_buf)
				return false;
			void* p = nullptr;
			if (FAILED(s_gi_lights_buf->Map(0, nullptr, &p)) || !p)
			{
				safe_release(s_gi_lights_buf);
				return false;
			}
			s_gi_lights_ptr = static_cast<GILightGPU*>(p);
		}
		if (!s_gi_lights_view)
		{
			if (!alloc_view(s_gi_lights_srv))
				return false;
			struct_buffer_view(s_gi_lights_buf, kLightsMax * Scene::kRing, sizeof(GILightGPU), s_gi_lights_srv.cpu);
			s_gi_lights_view = true;
		}
		return true;
	}

	void release_gi_lights_buf()
	{
		if (s_gi_lights_buf && s_gi_lights_ptr)
			s_gi_lights_buf->Unmap(0, nullptr);
		s_gi_lights_ptr = nullptr;
		safe_release(s_gi_lights_buf);
		if (s_gi_lights_view && HW.pContext)
			HW.pContext->FreeStaticDescriptor(s_gi_lights_srv.cpu);
		s_gi_lights_view = false;
		s_gi_lights_srv = {};
		s_gi_lights_frame = u32(-1);
		s_gi_lights_n = 0;
		s_frame_lights_cpu.clear();
		s_restir_covered.clear();
		release_proj_cache();
		release_light_grid();
		release_area_lights_buf();
	}

	// The lights near the camera, strongest first by a rough estimate of their reach. Lights are dynamic X-Ray objects in
	// g_SpatialSpaceLights; unshadowed ones (fires) count too: in GI they bounce whatever the raster does with them.
	// RTX: only the lights the raster draws. The level's static xrLC lights (bStatic) stay registered in the spatial
	// tree but R2+ renders them only with r2_allow_r1_lights; in GI they lit rooms from lamps that are not in the frame.
	// RTX: under rt_lights_grid 1 gather all active point/spot lights within 128 m (up to kLightsMax=1024) without the 32/64 cap.
	u32 gather_gi_lights(GILightGPU* out, UINT slot)
	{
		s_gi_lights_static_skipped = 0;
		s_frame_lights_cpu.clear();
		s_restir_covered.clear();
		s_proj_reads.clear();
		if (!g_SpatialSpaceLights)
			return 0;
		const bool grid_mode = ps_rtx_lights_grid != 0;
		const Fvector& cam = Device.vCameraPosition;
		const float query_r = grid_mode ? 128.f : 48.f;
		static xr_vector<ISpatialShared> s_lsp;
		s_lsp.clear();
		g_SpatialSpaceLights->q_sphere(s_lsp, 0, STYPE_LIGHTSOURCE, cam, query_r);
		struct Cand { light* L; float score; };
		static xr_vector<Cand> s_cand;
		s_cand.clear();
		const bool r1_lights = ps_r2_ls_flags.test(R2FLAG_R1LIGHTS);
		for (const ISpatialShared& sp : s_lsp)
		{
			if (!sp.get())
				continue;
			light* L = (light*)sp->dcast_Light();
			if (!L || !L->get_active() || L->range <= 0.05f)
				continue;
			if (!grid_mode && L->flags.bHudMode)
				continue;
			if (L->flags.bStatic && !r1_lights)
			{
				s_gi_lights_static_skipped++;
				continue;
			}
			const u32 type = L->flags.type;
			if (type != IRender_Light::POINT && type != IRender_Light::SPOT)
				continue;
			if (!grid_mode && !ps_rtx_gi_lights_player && !ps_rtx_fog_lights && L->sss_is_playerlight)
				continue;
			const float lum = _max(fabsf(L->color.r), _max(fabsf(L->color.g), fabsf(L->color.b)));
			if (lum <= (grid_mode ? 0.001f : 0.01f))
				continue;
			const float d = _max(cam.distance_to(L->position) - L->range, 0.f);
			float score = lum * L->range / (1.f + d);
			if (std::find(s_gi_lights_prev.begin(), s_gi_lights_prev.end(), L) != s_gi_lights_prev.end())
				score *= 1.5f;
			s_cand.push_back({ L, score });
		}
		std::sort(s_cand.begin(), s_cand.end(), [](const Cand& a, const Cand& b) { return a.score > b.score; });
		const u32 cap = grid_mode ? kLightsMax : (ps_rtx_fog_lights ? kGILightsMax : u32(_max(0, _min(ps_rtx_gi_lights_max, int(kGILightsMax)))));
		const u32 n = _min(cap, u32(s_cand.size()));
		if (grid_mode && n > 1u)
			std::sort(s_cand.begin(), s_cand.begin() + n, [](const Cand& a, const Cand& b) { return a.L < b.L; });
		s_gi_lights_prev.clear();
		for (u32 i = 0; i < n; ++i)
		{
			s_gi_lights_prev.push_back(s_cand[i].L);
			s_frame_lights_cpu.push_back(s_cand[i].L);
		}
		for (u32 i = 0; i < n; ++i)
		{
			const light* L = s_cand[i].L;
			GILightGPU& g = out[i];
			g = {};
			const float r = L->range * 0.95f; // as accum_point / accum_spot
			g.pos[0] = L->position.x; g.pos[1] = L->position.y; g.pos[2] = L->position.z;
			g.range_rsq = 1.f / (r * r);
			Fvector ldir = L->direction;
			ldir.normalize_safe();
			g.dir[0] = ldir.x; g.dir[1] = ldir.y; g.dir[2] = ldir.z;
			if (L->flags.type == IRender_Light::SPOT)
			{
				const float half = _min(L->cone * 0.5f, PI_DIV_2 * 0.98f);
				g.cos_half = cosf(half * 0.85f); // full strength inside 85% of the cone, fading to its edge
				g.cos_full = cosf(half);
			}
			else
			{
				g.cos_half = -2.f;
				g.cos_full = -3.f;
			}
			g.color[0] = L->color.r; g.color[1] = L->color.g; g.color[2] = L->color.b;
			// RTX: SSS distance fade is an input, evaluated here before raster accumulation can mutate it.
			const float fade = ps_ssfx_volumetric.x > 0.f ? ps_ssfx_volumetric.y * (1.f - _min(_max((cam.distance_to(L->position) - 20.f) * 0.01f, 0.f), 1.f)) : L->m_volumetric_intensity;
			g.haze = L->flags.bVolumetric ? _max(fade, 0.f) : 0.f;
			g.haze_range = _max(0.f, _min(L->m_volumetric_distance, 1.f));
			// RTX: only explicit player lights (Torch/Flashlight light_render + light_omni); never hijack world lamps/campfires by proximity
			g.player = L->sss_is_playerlight ? 1u : 0u;
			const bool hud = L->flags.bHudMode != 0;
			const bool gi_allow = grid_mode ? (!hud && (ps_rtx_gi_lights_player || !L->sss_is_playerlight))
			                                : (i < u32(_max(ps_rtx_gi_lights_max, 0)) && (ps_rtx_gi_lights_player || !L->sss_is_playerlight));
			g.gi_enabled = (ps_rtx_gi_lights && gi_allow) ? 1u : 0u;

			g.range = r;
			g.radius = (L->flags.type == IRender_Light::SPOT) ? _min(ps_rtx_light_radius * 0.5f, 0.35f) : _min(ps_rtx_light_radius * 0.7f, 0.35f);
			g.exclude = g.player ? _max(_max(ps_rtx_light_exclude, 0.f), ps_rtx_light_exclude_player) : _max(ps_rtx_light_exclude, 0.f);
			g.proj_srv = 0xFFFFFFFFu;
			u32 fl = 0u;
			if (L->flags.type == IRender_Light::SPOT) fl |= kLightFlagSpot;
			if (hud) fl |= kLightFlagHud;
			if (L->flags.bShadow) fl |= kLightFlagShadow;
			if (L->flags.bVolumetric) fl |= kLightFlagVolumetric;
			if (grid_mode && L->flags.type == IRender_Light::SPOT && L->s_spot._get())
			{
				const ref_shader& sh = L->s_spot;
				if (sh->E[0]._get() && !sh->E[0]->passes.empty() && sh->E[0]->passes[0]->T._get() && !sh->E[0]->passes[0]->T->empty())
				{
					CTexture* ptex = (*sh->E[0]->passes[0]->T)[0].second._get();
					const u32 psrv = proj_tex_srv(ptex);
					if (psrv != 0xFFFFFFFFu)
					{
						g.proj_srv = psrv;
						fl |= kLightFlagHasProj;
					}
				}
			}
			g.flags = fl;
			g.power = _max(fabsf(L->color.r), _max(fabsf(L->color.g), fabsf(L->color.b))) * L->range;
			const float l_spec = u_diffuse2s(L->color.r, L->color.g, L->color.b);
			memcpy(&g.pad, &l_spec, sizeof(float));
			if (grid_mode && ps_rtx_restir_di && !hud && g.player == 0u && (fl & kLightFlagHasProj) == 0u)
			{
				g.flags |= kLightFlagRestir;
				s_restir_covered.insert(L);
			}
		}
		s_area_lights_n = 0;
		if (s_area_hash_ptr)
			memset(s_area_hash_ptr + u64(slot) * kAreaHashSize * 2u, 0xFF, u64(kAreaHashSize) * 8u);
		u32 total = n;
		if (grid_mode && ps_rtx_emissive && ps_rtx_emissive_lights && ps_rtx_emissive_lights_max > 0 &&
		    s_area_ptr && s_area_hash_ptr && total < kLightsMax)
		{
			const float pda_mult = g_pGamePersistent ? _max(g_pGamePersistent->pda_shader_data.pda_display_factor, 0.f) : 0.f;
			struct EmCand { const AreaEmitterCPU* em; float score; float power; float range; float mult; };
			static xr_vector<EmCand> s_em_cand;
			s_em_cand.clear();
			auto consider_em = [&](const AreaEmitterCPU& em) {
				const float mult = (em.flags & kGeomEmissivePda) ? pda_mult : 16.f;
				if (mult <= 0.05f) return;
				const float d = cam.distance_to(em.center);
				if (d > 48.f + em.radius) return;
				// Exclude emitters co-located with an active analytical light so we never double-count lamp fixtures
				const float co_r = _max(em.radius + 0.9f, 1.25f);
				const float co_r2 = co_r * co_r;
				for (u32 j = 0; j < n; ++j)
				{
					const light* AL = s_cand[j].L;
					if (AL->flags.bHudMode || AL->sss_is_playerlight)
						continue;
					if (em.center.distance_to_sqr(AL->position) <= co_r2)
						return;
				}
				const float power = mult * _min(_max(em.total_area, 0.02f), 4.f);
				const float eff_r = clampr(sqrtf(power * 6.f) + em.radius, 4.f, 24.f);
				const float score = power / (1.f + _max(d - em.radius, 0.f) * _max(d - em.radius, 0.f));
				s_em_cand.push_back({ &em, score, power, eff_r, mult });
			};
			for (const AreaEmitterCPU& em : s_scene.static_emitters) consider_em(em);
			for (const AreaEmitterCPU& em : s_scene.dyn_emitters) consider_em(em);
			std::sort(s_em_cand.begin(), s_em_cand.end(), [](const EmCand& a, const EmCand& b) { return a.score > b.score; });
			const u32 cap_em = _min(u32(s_em_cand.size()), _min(u32(_max(ps_rtx_emissive_lights_max, 0)), _min(kAreaLightsMax, kLightsMax - total)));
			AreaEmitterGPU* aout = s_area_ptr + u64(slot) * kAreaLightsMax;
			u32* htbl = s_area_hash_ptr + u64(slot) * kAreaHashSize * 2u;
			for (u32 k = 0; k < cap_em; ++k)
			{
				const EmCand& ec = s_em_cand[k];
				const AreaEmitterCPU& em = *ec.em;
				AreaEmitterGPU& ag = aout[k];
				ag.geom_idx = em.geom_idx;
				ag.is_dyn = em.is_dyn;
				ag.tri_count = em.tri_count;
				ag.cdf_offset = em.cdf_offset;
				ag.xform_row0[0] = em.xform._11; ag.xform_row0[1] = em.xform._21; ag.xform_row0[2] = em.xform._31; ag.xform_row0[3] = em.xform._41;
				ag.xform_row1[0] = em.xform._12; ag.xform_row1[1] = em.xform._22; ag.xform_row1[2] = em.xform._32; ag.xform_row1[3] = em.xform._42;
				ag.xform_row2[0] = em.xform._13; ag.xform_row2[1] = em.xform._23; ag.xform_row2[2] = em.xform._33; ag.xform_row2[3] = em.xform._43;
				ag.total_area = em.total_area;
				ag.est_power = ec.power;
				ag.inst_id = em.inst_id;
				ag.geom_local_idx = em.local_geom_idx;

				// Hash (inst_id, local_geom_idx) for O(1) rt_gip exclusion
				u32 h = (em.inst_id * 73856093u ^ em.local_geom_idx * 19349663u) & (kAreaHashSize - 1u);
				for (u32 p = 0; p < 16u; ++p)
				{
					const u32 idx = (h + p) & (kAreaHashSize - 1u);
					if (htbl[idx * 2u] == 0xFFFFFFFFu)
					{
						htbl[idx * 2u] = em.inst_id;
						htbl[idx * 2u + 1u] = em.local_geom_idx;
						break;
					}
				}

				GILightGPU& g = out[total + k];
				g = {};
				g.pos[0] = em.center.x; g.pos[1] = em.center.y; g.pos[2] = em.center.z;
				g.range_rsq = 1.f / (ec.range * ec.range);
				g.dir[1] = 1.f;
				g.cos_half = -2.f;
				g.cos_full = -3.f;
				const float c_est = clampr(ec.mult * 0.1f, 0.2f, 2.f);
				g.color[0] = g.color[1] = g.color[2] = c_est;
				g.range = ec.range;
				g.radius = em.radius;
				g.exclude = 0.05f;
				g.flags = kLightFlagArea | kLightFlagShadow | kLightFlagRestir;
				g.proj_srv = 0xFFFFFFFFu;
				g.aux_idx = slot * kAreaLightsMax + k;
				g.power = ec.power;
			}
			s_area_lights_n = cap_em;
			total += cap_em;
		}
		if (s_res_remap_ptr)
		{
			u32* rmap = s_res_remap_ptr + u64(slot) * kLightsMax;
			memset(rmap, 0xFF, u64(kLightsMax) * 4u);
			struct KeyIdx { u64 key; u32 idx; };
			static xr_vector<KeyIdx> s_cur_map;
			static xr_vector<u64> s_cur_keys;
			s_cur_map.clear();
			s_cur_keys.clear();
			s_cur_map.reserve(total);
			s_cur_keys.reserve(total);
			for (u32 i = 0; i < n; ++i)
			{
				const u64 k = u64(reinterpret_cast<uintptr_t>(s_cand[i].L)) & ~(1ull << 63);
				s_cur_keys.push_back(k);
				s_cur_map.push_back({ k, i });
			}
			const AreaEmitterGPU* aout_ro = s_area_ptr ? (s_area_ptr + u64(slot) * kAreaLightsMax) : nullptr;
			for (u32 k = 0; k < s_area_lights_n && aout_ro; ++k)
			{
				const u64 key = (1ull << 63) | (u64(aout_ro[k].inst_id) << 32) | u64(aout_ro[k].geom_local_idx);
				s_cur_keys.push_back(key);
				s_cur_map.push_back({ key, n + k });
			}
			std::sort(s_cur_map.begin(), s_cur_map.end(), [](const KeyIdx& a, const KeyIdx& b) { return a.key < b.key; });
			const u32 pn = _min(u32(s_prev_light_keys.size()), kLightsMax);
			for (u32 pi = 0; pi < pn; ++pi)
			{
				const u64 pk = s_prev_light_keys[pi];
				auto it = std::lower_bound(s_cur_map.begin(), s_cur_map.end(), pk,
				                           [](const KeyIdx& a, u64 v) { return a.key < v; });
				if (it != s_cur_map.end() && it->key == pk)
					rmap[pi] = it->idx;
			}
			s_prev_light_keys.swap(s_cur_keys);
		}
		return total;
	}

	//---------------------------------------------------------------------------------------------------------------
	// DDGI probe volume (2 toroidal cascades, 4352 probes total: 16x9x16 near + 16x8x16 far)

	static constexpr int kGI0Dims[3] = { 16, 9, 16 };
	static constexpr int kGI1Dims[3] = { 16, 8, 16 };
	static constexpr u32 kGI0Count = u32(kGI0Dims[0] * kGI0Dims[1] * kGI0Dims[2]); // 2304
	static constexpr u32 kGI1Count = u32(kGI1Dims[0] * kGI1Dims[1] * kGI1Dims[2]); // 2048
	static constexpr u32 kGI0Base = 0u;
	static constexpr u32 kGI1Base = kGI0Count;
	static constexpr u32 kGITotalProbes = kGI0Count + kGI1Count; // 4352
	static constexpr u32 kGIAtlasCols = 64u;
	static constexpr u32 kGIAtlasRows = (kGITotalProbes + kGIAtlasCols - 1u) / kGIAtlasCols; // 68
	static_assert(kGIAtlasCols * kGIAtlasRows >= kGITotalProbes, "GI atlas too small");
	static constexpr u32 kGIIrrAtlasW = kGIAtlasCols * 10u; // 640
	static constexpr u32 kGIIrrAtlasH = kGIAtlasRows * 10u; // 680
	static constexpr u32 kGIDistAtlasW = kGIAtlasCols * 18u; // 1152
	static constexpr u32 kGIDistAtlasH = kGIAtlasRows * 18u; // 1224
	static constexpr u32 kGIMaxBatchProbes = 1024u;
	static constexpr u32 kGIMaxRaysPerProbe = 128u;

	const char* kGIIrrName = "$user$rtx_gi_irr";
	const char* kGIDistName = "$user$rtx_gi_dist";
	const char* kGIStateName = "$user$rtx_gi_state";

	ID3DTexture2D* s_gi_irr = nullptr;
	ID3DTexture2D* s_gi_dist = nullptr;
	ID3DTexture2D* s_gi_state = nullptr;
	ref_texture s_gi_irr_tex, s_gi_dist_tex, s_gi_state_tex;
	StaticView s_gi_irr_uav = {}, s_gi_irr_srv = {};
	StaticView s_gi_dist_uav = {}, s_gi_dist_srv = {};
	StaticView s_gi_state_uav = {}, s_gi_state_srv = {};
	bool s_gi_views_alloc = false;

	ID3D12Resource* s_gi_rays = nullptr;
	D3D12_RESOURCE_STATES s_gi_rays_state = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
	StaticView s_gi_rays_uav = {}, s_gi_rays_srv = {};
	bool s_gi_rays_views_alloc = false;

	ID3D12Resource* s_gi_tasks_ring[Scene::kRing] = {};
	StaticView s_gi_tasks_srv[Scene::kRing] = {};
	bool s_gi_tasks_views_alloc = false;
	u32 s_gi_task_slot = 0;

	ID3D12Resource* s_gi_stat_rb[Scene::kRing] = {};
	bool s_gi_stat_pending[Scene::kRing] = {};
	UINT s_gi_stat_pitch = 0;
	u32 s_gi_stat_next_ms = 0;

	StaticView s_gbuf_col_srv = {};
	bool s_gbuf_col_alloc = false;
	ID3D12Resource* s_gbuf_col_res = nullptr;
	bool s_gi_screen9_ready = false;

	struct GIProbeMetaCPU
	{
		Ivector3 cell = { 0, 0, 0 };
		bool valid = false;
		bool queued = false;
		u8 cascade = 0;
	};
	std::vector<GIProbeMetaCPU> s_gi_meta;
	struct GIUrgentEntry
	{
		u32 pid;
		Ivector3 cell;
		u8 cascade;
	};
	std::vector<GIUrgentEntry> s_gi_urgent;
	u32 s_gi_cursor[2] = { 0u, 0u };
	Ivector3 s_gi_origin[2] = { { 0, 0, 0 }, { 0, 0, 0 } };
	float s_gi_last_spacing = 0.f;
	u32 s_gi_frame = 0;
	bool s_gi_active = false;

	void reset_gi_volume_state()
	{
		if (s_gi_meta.size() != kGITotalProbes)
			s_gi_meta.resize(kGITotalProbes);
		for (GIProbeMetaCPU& m : s_gi_meta)
		{
			m.valid = false;
			m.queued = false;
		}
		s_gi_urgent.clear();
		s_gi_cursor[0] = 0u;
		s_gi_cursor[1] = 0u;
		s_gi_last_spacing = 0.f;
		s_gi_screen9_ready = false;
		s_gi_active = false;
	}

	void release_gi_volume()
	{
		if (s_gi_irr_tex._get()) s_gi_irr_tex->surface_set(nullptr);
		if (s_gi_dist_tex._get()) s_gi_dist_tex->surface_set(nullptr);
		if (s_gi_state_tex._get()) s_gi_state_tex->surface_set(nullptr);
		s_gi_irr_tex = s_gi_dist_tex = s_gi_state_tex = nullptr;
		safe_release(s_gi_irr);
		safe_release(s_gi_dist);
		safe_release(s_gi_state);
		safe_release(s_gi_rays);
		s_gi_rays_state = D3D12_RESOURCE_STATE_COMMON;
		for (UINT i = 0; i < Scene::kRing; ++i)
		{
			safe_release(s_gi_tasks_ring[i]);
			safe_release(s_gi_stat_rb[i]);
			s_gi_stat_pending[i] = false;
		}
		if (s_gi_views_alloc && HW.pContext)
		{
			HW.pContext->FreeStaticDescriptor(s_gi_irr_uav.cpu);
			HW.pContext->FreeStaticDescriptor(s_gi_irr_srv.cpu);
			HW.pContext->FreeStaticDescriptor(s_gi_dist_uav.cpu);
			HW.pContext->FreeStaticDescriptor(s_gi_dist_srv.cpu);
			HW.pContext->FreeStaticDescriptor(s_gi_state_uav.cpu);
			HW.pContext->FreeStaticDescriptor(s_gi_state_srv.cpu);
		}
		s_gi_views_alloc = false;
		if (s_gi_rays_views_alloc && HW.pContext)
		{
			HW.pContext->FreeStaticDescriptor(s_gi_rays_uav.cpu);
			HW.pContext->FreeStaticDescriptor(s_gi_rays_srv.cpu);
		}
		s_gi_rays_views_alloc = false;
		if (s_gi_tasks_views_alloc && HW.pContext)
		{
			for (UINT i = 0; i < Scene::kRing; ++i)
				HW.pContext->FreeStaticDescriptor(s_gi_tasks_srv[i].cpu);
		}
		s_gi_tasks_views_alloc = false;
		if (s_gbuf_col_alloc && HW.pContext)
			HW.pContext->FreeStaticDescriptor(s_gbuf_col_srv.cpu);
		s_gbuf_col_alloc = false;
		s_gbuf_col_res = nullptr;
		s_gi_stat_next_ms = 0;
		reset_gi_volume_state();
	}

	bool ensure_gi_volume()
	{
		if (s_gi_irr && s_gi_dist && s_gi_state && s_gi_rays)
			return true;
		if (!s_gi_views_alloc)
		{
			if (!alloc_view(s_gi_irr_uav) || !alloc_view(s_gi_irr_srv) ||
			    !alloc_view(s_gi_dist_uav) || !alloc_view(s_gi_dist_srv) ||
			    !alloc_view(s_gi_state_uav) || !alloc_view(s_gi_state_srv))
				return false;
			s_gi_views_alloc = true;
		}
		if (!s_gi_rays_views_alloc)
		{
			if (!alloc_view(s_gi_rays_uav) || !alloc_view(s_gi_rays_srv))
				return false;
			s_gi_rays_views_alloc = true;
		}
		if (!s_gi_tasks_views_alloc)
		{
			for (UINT i = 0; i < Scene::kRing; ++i)
				if (!alloc_view(s_gi_tasks_srv[i]))
					return false;
			s_gi_tasks_views_alloc = true;
		}

		ID3D12Device* dev = HW.pDevice->Native();

		auto make_atlas_tex = [&](u32 w, u32 h, DXGI_FORMAT fmt, u32 bpp, ID3DTexture2D*& out_tex,
		                          const StaticView& uav_v, const StaticView& srv_v) -> bool {
			std::vector<u8> zeros(size_t(w) * h * bpp, 0);
			D3D11_TEXTURE2D_DESC td = {};
			td.Width = w;
			td.Height = h;
			td.MipLevels = td.ArraySize = 1;
			td.Format = fmt;
			td.SampleDesc.Count = 1;
			td.Usage = D3D11_USAGE_DEFAULT;
			td.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
			D3D11_SUBRESOURCE_DATA init = { zeros.data(), w * bpp, 0 };
			if (FAILED(HW.pDevice->CreateTexture2D(&td, &init, &out_tex)))
				return false;
			D3D12_UNORDERED_ACCESS_VIEW_DESC uv = {};
			uv.Format = fmt;
			uv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D == D3D12_SRV_DIMENSION_TEXTURE2D ? D3D12_UAV_DIMENSION_TEXTURE2D : D3D12_UAV_DIMENSION_TEXTURE2D;
			dev->CreateUnorderedAccessView(out_tex->Native(), nullptr, &uv, uav_v.cpu);
			D3D12_SHADER_RESOURCE_VIEW_DESC sv = {};
			sv.Format = fmt;
			sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
			sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
			sv.Texture2D.MipLevels = 1;
			dev->CreateShaderResourceView(out_tex->Native(), &sv, srv_v.cpu);
			return true;
		};

		if (!make_atlas_tex(kGIIrrAtlasW, kGIIrrAtlasH, DXGI_FORMAT_R16G16B16A16_FLOAT, 8, s_gi_irr, s_gi_irr_uav, s_gi_irr_srv) ||
		    !make_atlas_tex(kGIDistAtlasW, kGIDistAtlasH, DXGI_FORMAT_R16G16_FLOAT, 4, s_gi_dist, s_gi_dist_uav, s_gi_dist_srv) ||
		    !make_atlas_tex(kGIAtlasCols, kGIAtlasRows, DXGI_FORMAT_R16G16B16A16_FLOAT, 8, s_gi_state, s_gi_state_uav, s_gi_state_srv))
		{
			Msg("! RTX: failed to create DDGI atlas textures");
			release_gi_volume();
			return false;
		}

		s_gi_irr_tex = DEV->_CreateTexture(kGIIrrName);
		s_gi_irr_tex->surface_set(s_gi_irr);
		s_gi_dist_tex = DEV->_CreateTexture(kGIDistName);
		s_gi_dist_tex->surface_set(s_gi_dist);
		s_gi_state_tex = DEV->_CreateTexture(kGIStateName);
		s_gi_state_tex->surface_set(s_gi_state);

		const u32 max_rays = kGIMaxBatchProbes * kGIMaxRaysPerProbe;
		s_gi_rays = create_buffer(u64(max_rays) * 16, D3D12_HEAP_TYPE_DEFAULT,
		                          D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COMMON);
		if (!s_gi_rays)
		{
			release_gi_volume();
			return false;
		}
		s_gi_rays_state = D3D12_RESOURCE_STATE_COMMON;
		{
			D3D12_UNORDERED_ACCESS_VIEW_DESC uv = {};
			uv.Format = DXGI_FORMAT_UNKNOWN;
			uv.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
			uv.Buffer.NumElements = max_rays;
			uv.Buffer.StructureByteStride = 16;
			dev->CreateUnorderedAccessView(s_gi_rays, nullptr, &uv, s_gi_rays_uav.cpu);
			struct_buffer_view(s_gi_rays, max_rays, 16, s_gi_rays_srv.cpu);
		}

		for (UINT i = 0; i < Scene::kRing; ++i)
		{
			s_gi_tasks_ring[i] = create_buffer(u64(kGIMaxBatchProbes) * sizeof(GIProbeTask), D3D12_HEAP_TYPE_UPLOAD,
			                                   D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ);
			if (!s_gi_tasks_ring[i])
			{
				release_gi_volume();
				return false;
			}
			struct_buffer_view(s_gi_tasks_ring[i], kGIMaxBatchProbes, sizeof(GIProbeTask), s_gi_tasks_srv[i].cpu);
		}

		const D3D12_RESOURCE_DESC st_desc = s_gi_state->Native()->GetDesc();
		D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp = {};
		u64 rb_bytes = 0;
		dev->GetCopyableFootprints(&st_desc, 0, 1, 0, &fp, nullptr, nullptr, &rb_bytes);
		s_gi_stat_pitch = fp.Footprint.RowPitch;
		for (UINT i = 0; i < Scene::kRing; ++i)
			s_gi_stat_rb[i] = create_buffer(rb_bytes, D3D12_HEAP_TYPE_READBACK,
			                                D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST);

		reset_gi_volume_state();
		Msg("* RTX: DDGI volume ready (%u probes: %dx%dx%d + %dx%dx%d, %.2f MB atlases + 2.0 MB ray buffer)",
		    kGITotalProbes, kGI0Dims[0], kGI0Dims[1], kGI0Dims[2], kGI1Dims[0], kGI1Dims[1], kGI1Dims[2],
		    (double(kGIIrrAtlasW) * kGIIrrAtlasH * 8 + double(kGIDistAtlasW) * kGIDistAtlasH * 4 + double(kGIAtlasCols) * kGIAtlasRows * 8) / 1048576.0);
		return true;
	}

	bool ensure_gbuf_color_srv(dx12::Resource* col)
	{
		if (!col || !col->Native())
			return false;
		if (!s_gbuf_col_alloc)
		{
			if (!alloc_view(s_gbuf_col_srv))
				return false;
			s_gbuf_col_alloc = true;
		}
		if (s_gbuf_col_res == col->Native())
			return true;
		if (s_gbuf_col_res)
			HW.pDevice->WaitIdle();
		D3D12_SHADER_RESOURCE_VIEW_DESC d = {};
		d.Format = srv_format(col->Native()->GetDesc().Format);
		d.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
		d.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
		d.Texture2D.MipLevels = 1;
		HW.pDevice->Native()->CreateShaderResourceView(col->Native(), &d, s_gbuf_col_srv.cpu);
		s_gbuf_col_res = col->Native();
		return true;
	}

	float half_to_float(u16 h)
	{
		const u32 sign = (h & 0x8000u) << 16;
		const u32 exp = (h >> 10) & 0x1Fu;
		const u32 mant = h & 0x3FFu;
		u32 f;
		if (exp == 0)
			f = mant ? (sign | ((127 - 15 + 1) << 23) | (mant << 13)) : sign;
		else if (exp == 31)
			f = sign | 0x7F800000u | (mant << 13);
		else
			f = sign | ((exp + 127 - 15) << 23) | (mant << 13);
		float out;
		memcpy(&out, &f, 4);
		return out;
	}

	void release_env_resources()
	{
		release_gi_volume();
		release_gi_lights_buf();
		for (UINT i = 0; i < Scene::kRing; ++i)
		{
			safe_release(s_env_cb_ring[i]);
			safe_release(s_mat_buf[i]);
			if (s_mat_views[i].cpu.ptr && HW.pContext) HW.pContext->FreeStaticDescriptor(s_mat_views[i].cpu);
			s_mat_views[i] = {};
			for (int k = 0; k < 4; ++k)
			{
				if (s_sky_views_alloc && HW.pContext)
					HW.pContext->FreeStaticDescriptor(s_sky_views[i][k].cpu);
				s_sky_views[i][k] = {};
				s_sky_natives[i][k] = nullptr;
			}
		}
		s_sky_views_alloc = false;
		s_env_ring_slot = 0;
		s_env_last_frame = u32(-1);
		s_env_cb_va = 0;
	}

	float srgb_to_linear_ch(float c)
	{
		if (c <= 0.f)
			return 0.f;
		return (c <= 0.04045f) ? (c / 12.92f) : powf((c + 0.055f) / 1.055f, 2.4f);
	}

	static u32 ao_out_srv_index();

	D3D12_GPU_VIRTUAL_ADDRESS update_env_constants(std::vector<Read>& reads, bool include_sky_reads)
	{
		if (!s_sky_views_alloc)
		{
			for (UINT i = 0; i < Scene::kRing; ++i)
			{
				for (int k = 0; k < 4; ++k)
				{
					if (!alloc_view(s_sky_views[i][k]))
						return 0;
					texture_view(nullptr, s_sky_views[i][k].cpu, true);
					s_sky_natives[i][k] = nullptr;
				}
			}
			s_sky_views_alloc = true;
		}
		if (s_env_last_frame != Device.dwFrame)
		{
			s_env_last_frame = Device.dwFrame;
			s_env_ring_slot = (s_env_ring_slot + 1) % Scene::kRing;
		}
		const UINT slot = s_env_ring_slot;
		if (!s_env_cb_ring[slot])
		{
			s_env_cb_ring[slot] = create_buffer(sizeof(EnvConstants), D3D12_HEAP_TYPE_UPLOAD,
			                                    D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ);
			if (!s_env_cb_ring[slot])
				return 0;
		}

		mat_load();
		if (!s_mat_buf[slot]) {
			s_mat_buf[slot] = create_buffer(sizeof(s_mat_classes), D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ);
			if (!s_mat_buf[slot] || !alloc_view(s_mat_views[slot])) return 0;
			struct_buffer_view(s_mat_buf[slot], kMatRows, sizeof(RTMatClass), s_mat_views[slot].cpu);
		}
		void* mat_ptr = nullptr;
		if (FAILED(s_mat_buf[slot]->Map(0, nullptr, &mat_ptr))) return 0;
		// RTX: the per-texture adjustments by heap index (sorted for the GPU's binary search) and the global sliders
		u32 n_tweaks = 0;
		{
			static size_t s_idx_n = size_t(-1);
			static std::map<xr_string, std::vector<u32>> s_idx;
			if (s_idx_n != s_scene.textures.size()) {
				s_idx.clear();
				for (const auto& t : s_scene.textures) if (t.tex._get()) s_idx[mat_name(*t.tex->cName)].push_back(t.view.index);
				s_idx_n = s_scene.textures.size();
			}
			std::vector<RTTexTweak> rows;
			for (const auto& t : s_tweaks) {
				if (t.second.empty()) continue;
				const auto it = s_idx.find(t.first);
				if (it == s_idx.end()) continue;
				const MatTweak& m = t.second;
				for (u32 idx : it->second)
					rows.push_back({ idx, u32(_max(m.recipe, 0)), (m.off ? 1u : 0u) | (m.recipe >= 0 ? 2u : 0u) | (m.levels ? 4u : 0u) | (m.metal ? 8u : 0u),
						m.g_lo, m.g_hi, m.gamma, m.r_lo, m.r_hi, m.strength, m.m_prior, m.m_gw, m.m_thr, m.m_soft, m.m_rust, m.m_dark, m.m_bright });
			}
			std::sort(rows.begin(), rows.end(), [](const RTTexTweak& x, const RTTexTweak& y) { return x.tex < y.tex; });
			n_tweaks = u32(_min(rows.size(), size_t(kMatMaxTweaks / 2)));
			if (n_tweaks) memcpy(&s_mat_classes[kMatRowTweaks], rows.data(), n_tweaks * sizeof(RTTexTweak));
			reinterpret_cast<u32*>(&s_mat_classes[12])[0] = n_tweaks;
			const float globals[8] = { clampr(ps_rtx_mat_rough_bias, -1.f, 1.f), clampr(ps_rtx_mat_rough_contrast, 0.f, 2.f),
				clampr(ps_rtx_mat_metal_bias, -1.f, 1.f), clampr(ps_rtx_mat_metal_contrast, 0.f, 2.f),
				clampr(ps_rtx_mat_hud_metal_bias, -1.f, 1.f), clampr(ps_rtx_mat_hud_metal_contrast, 0.f, 2.f), 0.f, 0.f };
			memcpy(&s_mat_classes[13], globals, sizeof(globals));
			reinterpret_cast<u32*>(&s_mat_classes[13])[6] = u32(_max(recipe_index("trim"), 0)); // metal without a recipe
		}
		memcpy(mat_ptr, s_mat_classes, sizeof(RTMatClass) * (kMatRowTweaks + n_tweaks * 2));
		s_mat_buf[slot]->Unmap(0, nullptr);
		EnvConstants ec = {};
		ec.mat_classes_srv = heap_index(s_mat_views[slot].cpu);
		// turning ANY of the three controls off must restore the task-image.
		ec.mat_enabled = ps_rtx_mat_classes && ps_rtx_mat_detail > 0.f && ps_rtx_mat_raster;
		ec.mat_detail = ps_rtx_mat_detail;
		ec.mat_screen_srv = s_mat_screen_frame == Device.dwFrame ? s_mat_screen_srv : 0xFFFFFFFFu;
		ec.mat_debug_srv = s_mat_screen_frame == Device.dwFrame ? s_mat_debug_srv : 0xFFFFFFFFu;
		ec.mat_refl_debug = ps_rtx_refl_debug;
		ec.mat_metal = (ps_rtx_mat_metal ? 1u : 0u) | (ps_rtx_mat_metal && ps_rtx_mat_metal_hud ? 2u : 0u);
		light* sun_light = (light*)RImplementation.Lights.sun_adapted._get();
		if (sun_light)
		{
			Fvector to_sun = sun_light->direction;
			to_sun.invert().normalize();
			ec.to_sun[0] = to_sun.x; ec.to_sun[1] = to_sun.y; ec.to_sun[2] = to_sun.z;
			ec.sun_color_lin[0] = srgb_to_linear_ch(sun_light->color.r);
			ec.sun_color_lin[1] = srgb_to_linear_ch(sun_light->color.g);
			ec.sun_color_lin[2] = srgb_to_linear_ch(sun_light->color.b);
			// RTX: Atmospherics' roughpow reads Ldynamic_color.w, which combine_1 sets to this (phase_combine sunclr.w)
			const float sun_spec = u_diffuse2s(sun_light->color.r, sun_light->color.g, sun_light->color.b);
			memcpy(&ec.env_pad0[0], &sun_spec, sizeof(float));
		}
		else
		{
			ec.to_sun[1] = 1.f;
		}
		{
			// RTX: three UNORM10 shares plus the enable bit in the existing DWORD; keep the EnvCB ABI.
			const auto quantize = [](float v) -> u32 { return u32(_max(0.f, _min(v, 0.95f)) * 1023.f + 0.5f); };
			ec.env_pad0[1] = ps_rtx_foliage_trans ? (1u << 30u) | quantize(ps_rtx_foliage_trans_tree) |
			    (quantize(ps_rtx_foliage_trans_grass) << 10u) | (quantize(ps_rtx_foliage_trans_self) << 20u) : 0u;
		}
		ec.rr_flags = rr_raw() ? 1u : 0u;
		ec.prim_hits_srv = ((ps_rtx_primary_shared || (ps_rtx_mat_classes && ps_rtx_mat_detail > 0.f && ps_rtx_mat_raster)) && s_ph_frame == Device.dwFrame && s_ph_frame != 0) ? s_ph_srv : 0xFFFFFFFFu;
		ec.env_pad0[2] = u32(ps_rtx_fog_phase_g * 1024.f + 0.5f) |
		    (u32(ps_rtx_fog_torch * 256.f + 0.5f) << 10u) | (u32(ps_rtx_fog_debug) << 19u) | (u32(ps_rtx_fog_fixes) << 24u);
		ec.sun_max_dist = ps_rtx_sun_bias.z;
		ec.sun_shadow_bias = ps_rtx_sun_bias.x;
		ec.sun_depth_bias = ps_rtx_sun_bias.y;
		ec.dyn_geoms_srv = s_scene.last_dyn_geoms_srv;
		ec.sky0_srv = 0xFFFFFFFFu;
		ec.sky1_srv = 0xFFFFFFFFu;
		ec.env0_srv = 0xFFFFFFFFu;
		ec.env1_srv = 0xFFFFFFFFu;
		ec.tonemap_scale = 1.f;
		ec.env_frame = Device.dwFrame;

		ec.gi_origin0[0] = s_gi_origin[0].x; ec.gi_origin0[1] = s_gi_origin[0].y; ec.gi_origin0[2] = s_gi_origin[0].z;
		ec.gi_origin1[0] = s_gi_origin[1].x; ec.gi_origin1[1] = s_gi_origin[1].y; ec.gi_origin1[2] = s_gi_origin[1].z;
		ec.gi_spacing0 = _max(ps_rtx_gi_spacing, 0.5f);
		ec.gi_spacing1 = ec.gi_spacing0 * 3.5f;
		ec.gi_irr_srv = (s_gi_irr && s_gi_views_alloc) ? s_gi_irr_srv.index : 0xFFFFFFFFu;
		ec.gi_dist_srv = (s_gi_dist && s_gi_views_alloc) ? s_gi_dist_srv.index : 0xFFFFFFFFu;
		ec.gi_state_srv = (s_gi_state && s_gi_views_alloc) ? s_gi_state_srv.index : 0xFFFFFFFFu;
		ec.gi_enabled = (ps_rtx_gi_probes != 0 && s_gi_irr && s_gi_dist && s_gi_state) ? 1u : 0u;
		ec.gi_intensity = ps_rtx_gi_intensity;
		ec.sky_cie = _min(_max(ps_rtx_gi_sky_cie, 0.f), 1.f); // RTX
		ec.probe_sky_vis = ps_rtx_gi_probe_sky ? 1u : 0u;
		ec.gi_color_gbuf_srv = s_gbuf_col_alloc ? s_gbuf_col_srv.index : 0xFFFFFFFFu;
		ec.ao_srv = ao_out_srv_index();
		ec.gi_cam[0] = Device.vCameraPosition.x; ec.gi_cam[1] = Device.vCameraPosition.y; ec.gi_cam[2] = Device.vCameraPosition.z;
		ec.gi_lights_srv = 0xFFFFFFFFu;
		ec.gi_lights_scale = ps_rtx_gi_lights ? 1.f : 0.f;
		ec.light_grid_origin[0] = s_lg_origin[0];
		ec.light_grid_origin[1] = s_lg_origin[1];
		ec.light_grid_origin[2] = s_lg_origin[2];
		ec.light_grid_cell = kLightGridCell;
		ec.light_grid_dims[0] = kLightGridDims[0];
		ec.light_grid_dims[1] = kLightGridDims[1];
		ec.light_grid_dims[2] = kLightGridDims[2];
		ec.light_grid_counts_srv = (s_lg_counts.alloc && s_lg_counts.buf) ? s_lg_counts.srv.index : 0xFFFFFFFFu;
		ec.light_grid_offsets_srv = (s_lg_offsets.alloc && s_lg_offsets.buf) ? s_lg_offsets.srv.index : 0xFFFFFFFFu;
		ec.light_grid_indices_srv = (s_lg_indices.alloc && s_lg_indices.buf) ? s_lg_indices.srv.index : 0xFFFFFFFFu;
		ec.area_emitters_srv = 0xFFFFFFFFu;
		ec.area_cdf_srv = 0xFFFFFFFFu;
		ec.area_hash_srv = 0xFFFFFFFFu;
		if (ps_rtx_emissive)
		{
			ec.light_grid_active |= 2u;
			ec.emissive_scale = 1.f;
			ec.emissive_pda = g_pGamePersistent ? _max(g_pGamePersistent->pda_shader_data.pda_display_factor, 0.f) : 0.f;
		}
		if ((ps_rtx_gi_lights || ps_rtx_fog_lights || ps_rtx_lights_grid) && ensure_gi_lights_buf())
		{
			// gathered once per frame into this frame's ring slot (the ring keeps frames in flight intact)
			if (s_gi_lights_frame != Device.dwFrame)
			{
				s_gi_lights_frame = Device.dwFrame;
				s_gi_lights_n = gather_gi_lights(s_gi_lights_ptr + slot * kLightsMax, slot);
			}
			ec.gi_lights_srv = s_gi_lights_srv.index;
			ec.gi_lights_base = slot * kLightsMax;
			ec.gi_lights_count = s_gi_lights_n;
			ec.lights_total_count = s_gi_lights_n;
		}
		if (ps_rtx_lights_grid && ps_rtx_emissive && ps_rtx_emissive_lights && s_area_lights_n > 0u && s_area_view && s_area_hash_view)
		{
			ec.light_grid_active |= 4u;
			ec.area_emitters_srv = s_area_srv.index;
			ec.area_cdf_srv = s_scene.area_cdf_view ? s_scene.area_cdf_srv.index : 0xFFFFFFFFu;
			ec.area_count = s_area_lights_n;
			ec.area_hash_srv = s_area_hash_srv.index;
			ec.area_hash_base = slot * kAreaHashSize;
		}
		if (ps_rtx_lights_grid && ps_rtx_restir_di && s_lg_built_frame == Device.dwFrame)
			ec.light_grid_active |= 8u;
		const Fmatrix& iv = Device.mInvView;
		ec.v2w0[0] = iv._11; ec.v2w0[1] = iv._12; ec.v2w0[2] = iv._13; ec.v2w0[3] = 0.f;
		ec.v2w1[0] = iv._21; ec.v2w1[1] = iv._22; ec.v2w1[2] = iv._23; ec.v2w1[3] = 0.f;
		ec.v2w2[0] = iv._31; ec.v2w2[1] = iv._32; ec.v2w2[2] = iv._33; ec.v2w2[3] = 0.f;
		ec.restir_pbr[0] = ps_ssfx_lightsetup_1.x;
		ec.restir_pbr[1] = ps_ssfx_lightsetup_1.y;
		ec.restir_pbr[2] = ps_ssfx_florafixes_2.x;
		ec.restir_pbr[3] = ps_ssfx_florafixes_2.y;
		if (ps_rtx_lights_grid && s_lg_built_frame == Device.dwFrame && s_lg_counts.buf && s_lg_offsets.buf && s_lg_indices.buf)
		{
			ec.light_grid_active |= 1u;
			const D3D12_RESOURCE_STATES srv_st = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
			auto add_rd = [&](dx12::Resource* r) {
				if (!r) return;
				for (const Read& ex : reads) if (ex.res == r) return;
				reads.push_back({ r, srv_st });
			};
			add_rd(s_lg_counts.buf);
			add_rd(s_lg_offsets.buf);
			add_rd(s_lg_indices.buf);
		}
		for (dx12::Resource* pr : s_proj_reads)
		{
			bool dup = false;
			for (const Read& ex : reads) if (ex.res == pr) { dup = true; break; }
			if (!dup)
				reads.push_back({ pr, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE });
		}

		if (g_pGamePersistent && g_pGamePersistent->Environment().CurrentEnv)
		{
			CEnvDescriptorMixer& envdesc = *g_pGamePersistent->Environment().CurrentEnv;
			const float lumscale_hemi = ps_r2_sun_lumscale_hemi;
			const float lumscale_amb = ps_r2_sun_lumscale_amb + g_pGamePersistent->nv_shader_data.lum_factor;
			ec.env_color_lin[0] = (envdesc.hemi_color.x * 2.f + EPS) * 2.f * lumscale_hemi;
			ec.env_color_lin[1] = (envdesc.hemi_color.y * 2.f + EPS) * 2.f * lumscale_hemi;
			ec.env_color_lin[2] = (envdesc.hemi_color.z * 2.f + EPS) * 2.f * lumscale_hemi;
			ec.env_weight = envdesc.weight;

			const float minamb = 0.001f;
			ec.amb_color_lin[0] = srgb_to_linear_ch(_max(envdesc.ambient.x * 2.f, minamb) * lumscale_amb);
			ec.amb_color_lin[1] = srgb_to_linear_ch(_max(envdesc.ambient.y * 2.f, minamb) * lumscale_amb);
			ec.amb_color_lin[2] = srgb_to_linear_ch(_max(envdesc.ambient.z * 2.f, minamb) * lumscale_amb);

			// RTX: the raster sky (sky2.vs: tint = vertex colour * 1.525) gets sky_color through a D3DCOLOR vertex
			// colour, which this engine's DX10+ layer reads as R8G8B8A8 (dx10BufferUtils.cpp): red and blue arrive swapped,
			// and GAMMA's weathers are tuned to that. Swap them here too, or RT reflections showed a blue sky at sunset.
			ec.sky_tint[0] = envdesc.sky_color.z * 1.525f;
			ec.sky_tint[1] = envdesc.sky_color.y * 1.525f;
			ec.sky_tint[2] = envdesc.sky_color.x * 1.525f;
			ec.sky_rotation = envdesc.sky_rotation;
			ec.is_underground = ps_ssfx_is_underground ? 1u : 0u;
			ec.wetness = _min(_max(g_pGamePersistent->Environment().wetness_factor, 0.f), 1.f);
			ec.rain_density = _min(_max(envdesc.rain_density, 0.f), 1.f);

			if (envdesc.m_pDescriptorMixer)
			{
				dxEnvDescriptorMixerRender& mixRen = *(dxEnvDescriptorMixerRender*)(&*envdesc.m_pDescriptorMixer);
				CTexture* cubes[4] = {
					mixRen.sky_r_textures.size() > 0 ? mixRen.sky_r_textures[0].second._get() : nullptr,
					mixRen.sky_r_textures.size() > 1 ? mixRen.sky_r_textures[1].second._get() : nullptr,
					mixRen.sky_r_textures_env.size() > 0 ? mixRen.sky_r_textures_env[0].second._get() : nullptr,
					mixRen.sky_r_textures_env.size() > 1 ? mixRen.sky_r_textures_env[1].second._get() : nullptr,
				};
				u32* srv_out[4] = { &ec.sky0_srv, &ec.sky1_srv, &ec.env0_srv, &ec.env1_srv };
				for (int k = 0; k < 4; ++k)
				{
					if (!cubes[k])
						continue;
					dx12::Resource* s = cubes[k]->surface_get();
					if (s)
						s->Release();
					ID3D12Resource* native = s ? s->Native() : nullptr;
					const bool is_cube = (native && native->GetDesc().DepthOrArraySize >= 6);
					if (native != s_sky_natives[slot][k])
					{
						texture_view(is_cube ? native : nullptr, s_sky_views[slot][k].cpu, true);
						s_sky_natives[slot][k] = native;
					}
					if (s && is_cube)
					{
						*srv_out[k] = s_sky_views[slot][k].index;
						if (include_sky_reads)
						{
							bool dup = false;
							for (const Read& rd : reads)
								if (rd.res == s) { dup = true; break; }
							if (!dup)
								reads.push_back({ s, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE });
						}
					}
				}
			}
		}

		void* p = nullptr;
		if (SUCCEEDED(s_env_cb_ring[slot]->Map(0, nullptr, &p)))
		{
			memcpy(p, &ec, sizeof(ec));
			s_env_cb_ring[slot]->Unmap(0, nullptr);
		}
		s_env_cb_va = s_env_cb_ring[slot]->GetGPUVirtualAddress();
		return s_env_cb_va;
	}

	void release_scene()
	{
		if (s_scene.tlas || s_pending)
			HW.pDevice->WaitIdle();
		s_pending.reset();
		s_scene.release();
		s_sun_hist_reset = true;
		reset_gi_volume_state();
	}

	//---------------------------------------------------------------------------------------------------------------
	// Dynamic objects (per frame): spatial query around the camera -> cache rigid BLAS -> rebuild TLAS on a ring

	struct DynStats
	{
		u32 instances = 0;
		u32 rigid_instances = 0;
		u32 cached_blas = 0;
		u32 new_blas = 0;
		u32 skin_objects = 0;
		u32 skin_meshes = 0;
		u32 hud_instances = 0; // 
		u32 skin_builds = 0;
		u32 skin_refits = 0;
		u32 wind_trees = 0;
		u32 wind_builds = 0;
		u32 wind_refits = 0;
		u32 wind_grass = 0;
		float wind_probe_disp = 0.f;
		float wind_probe_h = 0.f;
		u32 grass_instances = 0;
		u32 grass_visible = 0;
		u32 grass_behind = 0;
		u32 sun_hist_resets = 0;
		u32 skipped_skinned = 0;
		u32 skipped_badfmt = 0;
		u32 dyn_nomat = 0;
		u32 dyn_geoms = 0;
		u32 gi_probes_total = 0;
		u32 gi_probes_disabled = 0;
		u32 gi_probes_relocated = 0;
		u32 gi_probe_flips = 0;
		u32 gi_probe_moved = 0;
		u32 gi_batch = 0;
		u32 gi_rays_per_frame = 0;
		float gi_cpu_ms = 0.f;
		float cpu_ms = 0.f;
		u32 next_log_ms = 0;
		u32 refl_traced = 0;
		u32 refl_total = 0;
		u32 refl_ssr_skipped = 0;
		float refl_ms[3] = {};
		u32 ao_ssfx_skipped = 0;
		float ao_ms[3] = {};
	};
	DynStats s_dyn_stats;

	void log_gip_stats();
}
bool restir_active();
namespace
{

	void log_dyn_stats()
	{
		Msg("* RTX: neXt-Ray RT %s (based on neXt-Ray %s)", NEXTRAY_RT_VERSION, NEXTRAY_RT_BASE);
		const u32 level_nomat = s_scene.stat_nomat_no_uv + s_scene.stat_nomat_no_tex + s_scene.stat_nomat_no_surf +
		                        s_scene.stat_nomat_no_desc + s_scene.stat_nomat_badfmt;
		const u32 desc_views = u32(s_scene.textures.size() + s_scene.buffers.size()) +
		                       (s_sky_views_alloc ? u32(Scene::kRing * 4) : 0u);
		const double gi_mb = s_gi_irr ? ((double(kGIIrrAtlasW) * kGIIrrAtlasH * 8 + double(kGIDistAtlasW) * kGIDistAtlasH * 4 +
		                                  double(kGIAtlasCols) * kGIAtlasRows * 8 + double(kGIMaxBatchProbes) * kGIMaxRaysPerProbe * 16) /
		                                 1048576.0)
		                              : 0.0;
		Msg("* RTX: dyn %u rigid / %u total (%u cached BLAS, %u new), skin %u objs / %u meshes (%u build, %u refit, %u cached), hud %u (rt_hud_shadows %d), "
		    "wind %u trees (%u build, %u refit, %u cached, disp %.4f m @ H=%.1f m) / %u grass, "
		    "grass %u/%u (%u behind), sun_resets %u, sun_denoiser %s (SIGMA %.3f ms GPU), %.2f ms CPU, skipped %u skinned / %u badfmt",
		    s_dyn_stats.rigid_instances, s_dyn_stats.instances, s_dyn_stats.cached_blas, s_dyn_stats.new_blas,
		    s_dyn_stats.skin_objects, s_dyn_stats.skin_meshes, s_dyn_stats.skin_builds, s_dyn_stats.skin_refits,
		    u32(s_scene.skin_cache.size()), s_dyn_stats.hud_instances, ps_rtx_hud_shadows,
		    s_dyn_stats.wind_trees, s_dyn_stats.wind_builds, s_dyn_stats.wind_refits, u32(s_scene.tree_wind_cache.size()),
		    s_dyn_stats.wind_probe_disp, s_dyn_stats.wind_probe_h, s_dyn_stats.wind_grass,
		    s_dyn_stats.grass_instances, s_dyn_stats.grass_visible, s_dyn_stats.grass_behind,
		    s_dyn_stats.sun_hist_resets,
#ifdef XR_NRD_SDK
		    (ps_rtx_sun_soft && ps_rtx_sun_angle > 0.001f) ? (s_sun_prev_denoiser ? "SIGMA" : "legacy") : "hard",
		    s_nrd_gpu_ms,
#else
		    ps_rtx_sun_soft ? "legacy" : "hard", 0.f,
#endif
		    s_dyn_stats.cpu_ms, s_dyn_stats.skipped_skinned, s_dyn_stats.skipped_badfmt);
		Msg("* RTX: mats: geoms %u base (%u static, %u tree, %u grass, %.1f KB) + %u dyn, textures %u, scene_views %u, "
		    "nomat level %u (uv %u, tex %u, surf %u, desc %u, badfmt %u) / dyn %u",
		    s_scene.stat_geom_total, s_scene.stat_geom_static, s_scene.stat_geom_trees, s_scene.stat_geom_grass,
		    s_scene.stat_geom_table_bytes / 1024.0, s_dyn_stats.dyn_geoms,
		    u32(s_scene.textures.size()), desc_views,
		    level_nomat, s_scene.stat_nomat_no_uv, s_scene.stat_nomat_no_tex, s_scene.stat_nomat_no_surf,
		    s_scene.stat_nomat_no_desc, s_scene.stat_nomat_badfmt, s_dyn_stats.dyn_nomat);
		Msg("* RTX: gi: probes %s, apply %s (int %.2f), probes %u (%u disabled, %u relocated; per last second %u flipped, %u moved), batch %u/frame (%u rays/frame), volume %.2f MB, %.2f ms CPU; local lights %u (%u area / %u static+dyn emitters, rt_gi_lights %d, rt_lights_grid %d, grid %s); ReSTIR %s (%u covered, %.3f ms GPU)",
		    s_gi_active ? "on" : "off", gi_active() ? "on" : "off", ps_rtx_gi_intensity,
		    s_dyn_stats.gi_probes_total, s_dyn_stats.gi_probes_disabled,
		    s_dyn_stats.gi_probes_relocated, s_dyn_stats.gi_probe_flips, s_dyn_stats.gi_probe_moved, s_dyn_stats.gi_batch, s_dyn_stats.gi_rays_per_frame, gi_mb, s_dyn_stats.gi_cpu_ms, s_gi_lights_n, s_area_lights_n, u32(s_scene.static_emitters.size() + s_scene.dyn_emitters.size()), ps_rtx_gi_lights, ps_rtx_lights_grid, (s_lg_built_frame == Device.dwFrame) ? "on" : "off", restir_active() ? "on" : "off", u32(s_restir_covered.size()), s_restir_ms);
		log_gip_stats();
		const double refl_pct = s_dyn_stats.refl_total ? (100.0 * double(s_dyn_stats.refl_traced) / double(s_dyn_stats.refl_total)) : 0.0;
		const float wet = g_pGamePersistent ? _min(_max(g_pGamePersistent->Environment().wetness_factor, 0.f), 1.f) : 0.f;
		Msg("* RTX: refl (rt_refl %d): %s (%s, max_rough %.2f, wet %.2f, traced %.1f%% of pixels, GPU %.3f ms [trace %.3f, temp %.3f, spat %.3f], ssfx_ssr skipped %u frames)",
		    ps_rtx_refl, refl_active() ? "on" : "off", ps_rtx_refl_half ? "half" : "full", ps_rtx_refl_max_roughness,
		    wet, refl_pct, s_dyn_stats.refl_ms[0] + s_dyn_stats.refl_ms[1] + s_dyn_stats.refl_ms[2],
		    s_dyn_stats.refl_ms[0], s_dyn_stats.refl_ms[1], s_dyn_stats.refl_ms[2],
		    s_dyn_stats.refl_ssr_skipped);
		Msg("* RTX: ao (rt_ao %d): %s (%s, rays %d, radius %.2f m, int %.2f, gi %.2f, GPU %.3f ms [trace %.3f, temp %.3f, spat %.3f], ssfx_ao skipped %u frames)",
		    ps_rtx_ao, ao_active() ? "on" : "off", ps_rtx_ao_half ? "half" : "full", ps_rtx_ao_rays, ps_rtx_ao_radius, ps_rtx_ao_intensity, ps_rtx_ao_gi,
		    s_dyn_stats.ao_ms[0] + s_dyn_stats.ao_ms[1] + s_dyn_stats.ao_ms[2],
		    s_dyn_stats.ao_ms[0], s_dyn_stats.ao_ms[1], s_dyn_stats.ao_ms[2],
		    s_dyn_stats.ao_ssfx_skipped);
	}

	bool decl_geom_info(const IRender_Mesh* mesh, VBInfo& info)
	{
		info = {};
		if (!mesh || !mesh->rm_geom._get() || !mesh->rm_geom->dcl._get() || mesh->rm_geom->dcl->dcl_code.empty())
			return false;
		const D3DVERTEXELEMENT9* dcl = mesh->rm_geom->dcl->dcl_code.data();
		const u32 stride = mesh->rm_geom->vb_stride ? mesh->rm_geom->vb_stride : 0;
		parse_decl(dcl, stride, info);
		return info.ok;
	}

	GeomInfo resolve_dyn_geom_info(dxRender_Visual* V, const IRender_Mesh* mesh, u32 ibase, float uv_scale, u32 extra_flags, u32& nomat_cnt)
	{
		if (!V || !mesh)
		{
			nomat_cnt++;
			GeomInfo g = {};
			g.flags = extra_flags;
			return g;
		}
		const u64 key = u64(V) ^ (u64(V->shader._get()) * 0x9e3779b97f4a7c15ULL) ^
		                (u64(mesh->p_rm_Vertices) * 0xbf58476d1ce4e5b9ULL) ^ (u64(ibase) << 32) ^ u64(mesh->vBase);
		auto it = s_scene.vis_mat_cache.find(key);
		if (it != s_scene.vis_mat_cache.end())
		{
			if (!it->second.ok)
				nomat_cnt++;
			return it->second.gi;
		}
		VBInfo vi;
		VisMatCache entry;
		if (!decl_geom_info(mesh, vi))
		{
			entry.gi.flags = extra_flags;
			entry.ok = false;
			entry.reason = 5;
		}
		else
		{
			entry.reason = build_visual_geom_info(V->shader, mesh, ibase, vi, uv_scale, extra_flags, false, false, entry.gi);
			entry.ok = (entry.reason == 0);
			mat_assign(V, entry.gi, mesh, vi, ibase, mesh->dwPrimitives, false, false);

		}
		if (!entry.ok)
			nomat_cnt++;
		s_scene.vis_mat_cache.emplace(key, entry);
		return entry.gi;
	}

	bool dyn_mesh_range(dxRender_Visual* V, bool allow_fast, const IRender_Mesh*& mesh, u32& ibase, u32& icount)
	{
		mesh = nullptr;
		ibase = icount = 0;
		switch (V->Type)
		{
		case MT_NORMAL:
		case MT_SKELETON_GEOMDEF_ST:
		{
			Fvisual* F = static_cast<Fvisual*>(V);
			mesh = (allow_fast && F->m_fast && ps_rtx_fast_geom) ? F->m_fast : F;
			ibase = mesh->iBase;
			icount = mesh->dwPrimitives * 3;
			return mesh && icount >= 3;
		}
		case MT_PROGRESSIVE:
		case MT_SKELETON_GEOMDEF_PM:
		{
			FProgressive* P = static_cast<FProgressive*>(V);
			const bool fast = allow_fast && P->m_fast && P->rtx_swi_fast() && ps_rtx_fast_geom;
			const FSlideWindowItem* sw = fast ? P->rtx_swi_fast() : &P->rtx_swi();
			mesh = fast ? P->m_fast : P;
			if (!sw || !sw->sw || !sw->count)
				return false;
			ibase = mesh->iBase + sw->sw[0].offset;
			icount = u32(sw->sw[0].num_tris) * 3;
			return mesh && icount >= 3;
		}
		default:
			return false;
		}
	}

	struct DynBuild
	{
		struct NewBlas
		{
			D3D12_RAYTRACING_GEOMETRY_DESC geom;
			ID3D12Resource* result = nullptr;
		};
		struct SkinDispatch
		{
			u32 vcount;
			u32 vb_offset;
			u32 stride;
			u32 mode;
			u32 out_offset;
			u32 bone_offset;
			D3D12_GPU_VIRTUAL_ADDRESS vb_va;
			D3D12_GPU_VIRTUAL_ADDRESS out_va;
		};
		struct SkinPosBarrier
		{
			ID3D12Resource* res = nullptr;
			D3D12_RESOURCE_STATES before = D3D12_RESOURCE_STATE_COMMON;
		};
		struct SkinBlasOp
		{
			ID3D12Resource* blas = nullptr;
			std::vector<D3D12_RAYTRACING_GEOMETRY_DESC> geoms;
			bool is_update = false;
			u64 scratch = 0; // build or update scratch of this op
		};
		struct WindTreeDispatch
		{
			u32 vcount, vb_offset, stride, pos_offset, uv_offset, mode, uv_short;
			Fmatrix xform;
			D3D12_GPU_VIRTUAL_ADDRESS vb_va;
			D3D12_GPU_VIRTUAL_ADDRESS out_va;
		};
		struct WindBlasOp
		{
			ID3D12Resource* blas = nullptr;
			D3D12_RAYTRACING_GEOMETRY_DESC geom = {};
			u64 build_scratch = 0;
			u64 update_scratch = 0;
			bool is_update = false;
			bool updatable = true; // RTX: ALLOW_UPDATE in the build flags
		};
		std::vector<NewBlas> new_blas;
		std::vector<SkinPosBarrier> skin_barriers;
		std::vector<SkinDispatch> skin_dispatches;
		std::vector<SkinBlasOp> skin_blas;
		std::vector<SkinPosBarrier> wind_barriers;
		std::vector<WindTreeDispatch> wind_tree_dispatches;
		std::vector<WindBlasOp> wind_blas;
		std::vector<Read> reads; // VB/IB of new BLAS, skinned and wind meshes (AddRef'd), moved to combined read states
		ID3D12Resource* bones = nullptr;
		ID3D12RootSignature* skin_root = nullptr;
		ID3D12PipelineState* skin_pso = nullptr;
		ID3D12RootSignature* wind_root = nullptr;
		ID3D12PipelineState* wind_tree_pso = nullptr;
		ID3D12PipelineState* wind_grass_pso = nullptr;
		ID3D12DescriptorHeap* heap = nullptr;
		Fvector4 wind_params = { 0, 0, 0, 0 };
		Fvector4 wsetup_trees = { 0, 0, 0, 0 };
		Fvector4 wsetup_grass = { 0, 0, 0, 0 };
		Fvector4 wind_anim = { 0, 0, 0, 0 };
		u32 waves_srv_idx = 0;
		ID3D12Resource* wind_probe_buf = nullptr;
		ID3D12Resource* wind_probe_zero = nullptr;
		ID3D12Resource* wind_probe_rb = nullptr;
		bool do_wind_probe = false;
		ID3D12Resource* instances = nullptr;
		ID3D12Resource* tlas_instances = nullptr;
		D3D12_RESOURCE_STATES tlas_instances_before = D3D12_RESOURCE_STATE_COMMON;
		u64 base_dyn_bytes = 0;
		u64 grass_bytes = 0;
		u64 grass_heights_bytes = 0;
		u32 grass_cnt = 0;
		bool upload_grass = false;
		bool wind_grass = false;
		ID3D12Resource* grass_base_upload = nullptr;
		ID3D12Resource* grass_heights_upload = nullptr;
		ID3D12Resource* grass_base_buf = nullptr;
		ID3D12Resource* grass_heights_buf = nullptr;
		D3D12_RESOURCE_STATES grass_base_before = D3D12_RESOURCE_STATE_COMMON;
		D3D12_RESOURCE_STATES grass_heights_before = D3D12_RESOURCE_STATE_COMMON;
		ID3D12Resource* tlas = nullptr;
		ID3D12Resource* scratch = nullptr;
		u64 scratch_cap = 0;
		UINT instance_count = 0;
		~DynBuild()
		{
			for (const Read& rd : reads)
				rd.res->Release();
		}
	};

	void update_frame_scene()
	{
		if (!s_scene.ready || !s_scene.tlas || s_scene.dyn_frame == Device.dwFrame)
			return;
		s_scene.dyn_frame = Device.dwFrame;
		const bool wind_wanted = ps_rtx_wind != 0 && s_scene.wind_ssfx;
		if (!ps_rtx_dyn && !ps_rtx_skin && !ps_rtx_grass && !wind_wanted && !s_scene.tlas_has_dyn)
			return;

		ID3D12Device5* d5 = nullptr;
		if (FAILED(HW.pDevice->Native()->QueryInterface(IID_PPV_ARGS(&d5))))
			return;

		CTimer timer;
		timer.Start();

		static xr_vector<ISpatialShared> s_spatial;
		static std::vector<D3D12_RAYTRACING_INSTANCE_DESC> s_dyn_inst;
		static std::vector<GeomInfo> s_dyn_geoms;
		static std::vector<float> s_bone_upload;
		s_dyn_inst.clear();
		s_dyn_geoms.clear();
		s_hud_texs.clear();
		s_bone_upload.clear();
		s_scene.dyn_emitters.clear();
		auto batch = std::make_shared<DynBuild>();
		u64 max_blas_scratch = 0;
		u64 skin_blas_scratch_total = 0; // skin builds/refits packed side by side in the scratch (no barrier between them)
		u32 n_skinned = 0, n_badfmt = 0, n_dyn_nomat = 0;
		u32 n_skin_objs = 0, n_skin_meshes = 0, n_skin_builds = 0, n_skin_refits = 0;
		u32 n_hud_inst = 0;
		bool collecting_hud = false; // the visuals collected now are the HUD's (mask kMaskHud)
		++s_scene.skin_gen;

		auto add_read = [&](dx12::Resource* r, D3D12_RESOURCE_STATES st) {
			for (const Read& ex : batch->reads)
				if (ex.res == r)
					return;
			r->AddRef();
			batch->reads.push_back({ r, st });
		};

		auto add_mesh = [&](dxRender_Visual* V, bool allow_fast, const Fmatrix& xform) {
			// RTX: glow\* shaders are not surfaces: lamp halos and the engine's invisible "ghost" boxes around stashes
			// (glow_ghost, 12 triangles). The raster never shows them; opaque in the RT scene they hid the stash under a
			// "GLOW TRANS" placeholder (its bounce coloured the walls red), cast shadows and blocked GI rays.
			if (CTexture* gt = find_base_texture(V->shader, false))
				if (!strnicmp(*gt->cName, "glow\\", 5))
					return;
			const IRender_Mesh* mesh = nullptr;
			u32 ibase = 0, icount = 0;
			if (!dyn_mesh_range(V, allow_fast, mesh, ibase, icount))
				return;
			dx12::Resource* vb = mesh->p_rm_Vertices;
			dx12::Resource* ib = mesh->p_rm_Indices;
			VBInfo vi;
			if (!vb || !ib || !vb->Native() || !ib->Native() ||
			    vb->m_usage == D3D11_USAGE_DYNAMIC || ib->m_usage == D3D11_USAGE_DYNAMIC ||
			    !decl_geom_info(mesh, vi))
			{
				n_badfmt++;
				return;
			}
			const u32 stride = vi.stride, pos_off = vi.pos_offset;
			const u64 vb_size = vb->Native()->GetDesc().Width;
			const u64 v_start = u64(mesh->vBase) * stride + pos_off;
			if (v_start + 12 > vb_size || u64(ibase) * 2 + u64(icount) * 2 > ib->Native()->GetDesc().Width)
			{
				n_badfmt++;
				return;
			}
			const u64 v_count = (vb_size - v_start + pos_off) / stride;
			const std::array<u64, 5> key = { u64(vb), u64(ib), mesh->vBase, ibase, icount };
			auto it = s_scene.dyn_cache.find(key);
			ID3D12Resource* blas = nullptr;
			if (it != s_scene.dyn_cache.end())
			{
				blas = it->second.blas;
				it->second.last_gen = s_scene.skin_gen;
			}
			else
			{
				D3D12_RAYTRACING_GEOMETRY_DESC g = {};
				g.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
				g.Flags = D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE;
				g.Triangles.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT;
				g.Triangles.VertexBuffer = { vb->Native()->GetGPUVirtualAddress() + v_start, stride };
				g.Triangles.VertexCount = UINT(_min(v_count, u64(65536)));
				g.Triangles.IndexFormat = DXGI_FORMAT_R16_UINT;
				g.Triangles.IndexBuffer = ib->Native()->GetGPUVirtualAddress() + u64(ibase) * 2;
				g.Triangles.IndexCount = icount - icount % 3;

				D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS in = {};
				in.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
				in.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
				in.NumDescs = 1;
				in.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
				in.pGeometryDescs = &g;
				D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO info = {};
				d5->GetRaytracingAccelerationStructurePrebuildInfo(&in, &info);
				blas = create_buffer(info.ResultDataMaxSizeInBytes, D3D12_HEAP_TYPE_DEFAULT,
				                     D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
				                     D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE);
				if (!blas)
				{
					n_badfmt++;
					return;
				}
				vb->AddRef();
				ib->AddRef();
				s_scene.dyn_cache.emplace(key, DynBlas{ blas, vb, ib, s_scene.skin_gen });
				add_read(vb, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
				add_read(ib, D3D12_RESOURCE_STATE_INDEX_BUFFER | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
				batch->new_blas.push_back({ g, blas });
				max_blas_scratch = _max(max_blas_scratch, info.ScratchDataSizeInBytes);
			}

			const u32 dg_idx = u32(s_dyn_geoms.size());
			const GeomInfo gi = resolve_dyn_geom_info(V, mesh, ibase, 1.f / 1024.f, kGeomDyn, n_dyn_nomat);
			s_dyn_geoms.push_back(gi);
			if (collecting_hud && gi.tex != 0xFFFFFFFFu) s_hud_texs.push_back({ gi.tex, gi.flags });
			if (!collecting_hud && (gi.flags & kGeomEmissive) != 0u && (gi.flags & kGeomHasMat) != 0u && icount >= 3)
			{
				AreaEmitterCPU em;
				em.inst_id = kGeomDynBit | dg_idx;
				em.local_geom_idx = 0u;
				em.geom_idx = dg_idx;
				em.is_dyn = 1u;
				em.tri_count = icount / 3;
				em.cdf_offset = 0xFFFFFFFFu;
				em.flags = gi.flags;
				em.xform = xform;
				xform.transform_tiny(em.center, V->vis.sphere.P);
				em.radius = _max(V->vis.sphere.R, 0.1f);
				em.total_area = _max(4.f * PI * em.radius * em.radius * 0.25f, 0.05f);
				s_scene.dyn_emitters.push_back(em);
			}

			D3D12_RAYTRACING_INSTANCE_DESC d = {};
			write_instance_xform(d, xform);
			d.InstanceID = kGeomDynBit | dg_idx;
			d.InstanceMask = collecting_hud ? kMaskHud : kMaskDyn;
			if (collecting_hud)
				n_hud_inst++;
			d.Flags = D3D12_RAYTRACING_INSTANCE_FLAG_NONE;
			d.AccelerationStructure = blas->GetGPUVirtualAddress();
			s_dyn_inst.push_back(d);
		};

		struct SkinnedMeshPart
		{
			dxRender_Visual* vis;
			const IRender_Mesh* mesh;
			u32 ibase;
			u32 icount;
			u32 stride;
			u32 mode; // 1..4
		};
		struct SkinCandidate
		{
			CKinematics* K;
			Fmatrix xform;
			float dist_sq;
			std::vector<SkinnedMeshPart> parts;
			bool hud = false;
		};
		std::vector<SkinCandidate> skin_candidates;
		std::vector<CKinematics*> seen_kinematics;

		const float dyn_r_sq = ps_rtx_dyn_radius * ps_rtx_dyn_radius;
		const float skin_r_sq = ps_rtx_skin_radius * ps_rtx_skin_radius;

		std::function<void(dxRender_Visual*, const Fmatrix&, float)> collect_visual =
			[&](dxRender_Visual* V, const Fmatrix& xform, float dist_sq) {
			// the HUD's own models carry the hud flag (and may be marked shadowless for the raster): taken while collecting_hud
			if (!V || (!collecting_hud && (V->hud || V->flags.test(IRenderVisualFlags::eNoShadow))))
				return;
			switch (V->Type)
			{
			case MT_NORMAL:
			case MT_PROGRESSIVE:
				if (ps_rtx_dyn && dist_sq <= dyn_r_sq)
					add_mesh(V, true, xform);
				break;
			case MT_HIERRARHY:
			{
				FHierrarhyVisual* H = static_cast<FHierrarhyVisual*>(V);
				for (IRenderVisual* ch : H->children)
					collect_visual(static_cast<dxRender_Visual*>(ch), xform, dist_sq);
				break;
			}
			case MT_SKELETON_ANIM:
			case MT_SKELETON_RIGID:
			{
				CKinematics* K = static_cast<CKinematics*>(V->dcast_PKinematics());
				if (!K)
					break;
				if (std::find(seen_kinematics.begin(), seen_kinematics.end(), K) != seen_kinematics.end())
					break;
				seen_kinematics.push_back(K);

				const bool want_dyn = ps_rtx_dyn && (dist_sq <= dyn_r_sq);
				const bool want_skin = ps_rtx_skin && (dist_sq <= skin_r_sq);
				if (!want_dyn && !want_skin)
					break;

				K->CalculateBones(TRUE);
				const u16 bone_cnt = K->LL_BoneCount();
				SkinCandidate cand;
				cand.K = K;
				cand.xform = xform;
				cand.dist_sq = dist_sq;
				cand.hud = collecting_hud;

				for (IRenderVisual* ch_base : K->children)
				{
					dxRender_Visual* ch = static_cast<dxRender_Visual*>(ch_base);
					if (!ch || (!collecting_hud && (ch->hud || ch->flags.test(IRenderVisualFlags::eNoShadow))))
						continue;
					CSkeletonX* sx = nullptr;
					if (ch->Type == MT_SKELETON_GEOMDEF_ST)
						sx = static_cast<CSkeletonX_ST*>(ch);
					else if (ch->Type == MT_SKELETON_GEOMDEF_PM)
						sx = static_cast<CSkeletonX_PM*>(ch);
					else
						continue;
					if (!sx->has_visible_bones())
						continue;
					const u16 rm = sx->rtx_render_mode();
					if (rm == CSkeletonX::rtx_rm_single)
					{
						if (!want_dyn)
							continue;
						const u32 bid = sx->rtx_single_bone();
						if (bid >= bone_cnt || !K->LL_GetBoneVisible(u16(bid)))
							continue;
						Fmatrix w;
						w.mul_43(xform, K->LL_GetTransform_R(u16(bid)));
						add_mesh(ch, false, w);
						continue;
					}
					u32 mode = 0, expected_stride = 0;
					if (rm == CSkeletonX::rtx_rm_1b) { mode = 1; expected_stride = 36; }
					else if (rm == CSkeletonX::rtx_rm_2b) { mode = 2; expected_stride = 44; }
					else if (rm == CSkeletonX::rtx_rm_3b) { mode = 3; expected_stride = 44; }
					else if (rm == CSkeletonX::rtx_rm_4b) { mode = 4; expected_stride = 40; }
					else
					{
						n_skinned++;
						continue;
					}
					if (!want_skin)
					{
						n_skinned++;
						continue;
					}
					const IRender_Mesh* mesh = nullptr;
					u32 ibase = 0, icount = 0;
					if (!dyn_mesh_range(ch, false, mesh, ibase, icount))
						continue;
					dx12::Resource* vb = mesh->p_rm_Vertices;
					dx12::Resource* ib = mesh->p_rm_Indices;
					VBInfo svi;
					if (!vb || !ib || !vb->Native() || !ib->Native() ||
					    vb->m_usage == D3D11_USAGE_DYNAMIC || ib->m_usage == D3D11_USAGE_DYNAMIC ||
					    !decl_geom_info(mesh, svi) || svi.pos_offset != 0 || svi.stride != expected_stride ||
					    !mesh->vCount ||
					    u64(mesh->vBase) * svi.stride + u64(mesh->vCount) * svi.stride > vb->Native()->GetDesc().Width ||
					    u64(ibase) * 2 + u64(icount) * 2 > ib->Native()->GetDesc().Width)
					{
						n_badfmt++;
						continue;
					}
					cand.parts.push_back({ ch, mesh, ibase, icount, svi.stride, mode });
				}
				if (!cand.parts.empty())
					skin_candidates.push_back(std::move(cand));
				break;
			}
			default:
				break;
			}
		};

		if ((ps_rtx_dyn || ps_rtx_skin) && g_SpatialSpace)
		{
			const float query_r = (ps_rtx_dyn && ps_rtx_skin) ? _max(ps_rtx_dyn_radius, ps_rtx_skin_radius)
			                                                  : (ps_rtx_dyn ? ps_rtx_dyn_radius : ps_rtx_skin_radius);
			g_SpatialSpace->q_sphere(s_spatial, 0, STYPE_RENDERABLE, Device.vCameraPosition, query_r);
			CObject* view_obj = g_pGameLevel ? g_pGameLevel->CurrentViewEntity() : nullptr;
			IRenderable* view_ren = view_obj ? view_obj->dcast_Renderable() : nullptr;
			for (const ISpatialShared& sp : s_spatial)
			{
				if (!sp.get() || (sp->spatial.type & STYPE_PARTICLE))
					continue;
				CObject* obj = sp->dcast_CObject();
				if (obj && !obj->getVisible())
					continue;
				IRenderable* ren = sp->dcast_Renderable();
				if (!ren || !ren->renderable.visual)
					continue;
				// Skip the camera's own entity (first-person body) and items attached to it
				if (view_obj && (ren == view_ren || (obj && obj->H_Parent() == view_obj)))
					continue;
				const float dist_sq = ren->renderable.xform.c.distance_to_sqr(Device.vCameraPosition);
				collect_visual(static_cast<dxRender_Visual*>(ren->renderable.visual), ren->renderable.xform, dist_sq);
			}
		}

		// RTX: the HUD models of this frame, mask kMaskHud: only the shadow rays of HUD pixels see them. A skinned
		// leaf brings in its whole skeleton (seen_kinematics keeps one per skeleton); rigid leaves come with their transform
		if (ps_rtx_hud_shadows && s_hud_frame == Device.dwFrame && !Device.m_SecondViewport.IsSVPFrame())
		{
			collecting_hud = true;
			for (const HudItem& h : s_hud_items)
			{
				dxRender_Visual* V = h.V;
				if (V->Type == MT_SKELETON_GEOMDEF_ST || V->Type == MT_SKELETON_GEOMDEF_PM)
				{
					CSkeletonX* sx = (V->Type == MT_SKELETON_GEOMDEF_ST) ? static_cast<CSkeletonX*>(static_cast<CSkeletonX_ST*>(V))
					                                                    : static_cast<CSkeletonX*>(static_cast<CSkeletonX_PM*>(V));
					CKinematics* K = sx->rtx_parent();
					if (K)
						collect_visual(static_cast<dxRender_Visual*>(K), h.xform, 0.f);
				}
				else if (V->Type == MT_NORMAL || V->Type == MT_PROGRESSIVE)
					collect_visual(V, h.xform, 0.f);
			}
			collecting_hud = false;
		}

		// Retire unused rigid dynamic BLAS entries well past the in-flight frame ring (safe without WaitIdle)
		for (auto it = s_scene.dyn_cache.begin(); it != s_scene.dyn_cache.end();)
		{
			if (s_scene.skin_gen - it->second.last_gen > Scene::kRing + 300)
			{
				safe_release(it->second.blas);
				if (it->second.vb)
					it->second.vb->Release();
				if (it->second.ib)
					it->second.ib->Release();
				it = s_scene.dyn_cache.erase(it);
			}
			else
				++it;
		}

		bool waited = false;
		auto wait_once = [&]() {
			if (!waited)
			{
				HW.pDevice->WaitIdle();
				waited = true;
			}
		};
		const u32 slot = s_scene.ring_idx++ % Scene::kRing;
		const D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAGS kSkinBlasFlags =
			D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_UPDATE |
			D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;

		if (!skin_candidates.empty())
		{
			if (!create_skin_pipeline())
			{
				for (const SkinCandidate& cand : skin_candidates)
					n_skinned += u32(cand.parts.size());
				skin_candidates.clear();
			}
			else
			{
				std::sort(skin_candidates.begin(), skin_candidates.end(),
				          [](const SkinCandidate& a, const SkinCandidate& b) { return a.dist_sq < b.dist_sq; });
				const size_t cap = _min(skin_candidates.size(), size_t(_max(ps_rtx_skin_max, 0)));
				for (size_t i = cap; i < skin_candidates.size(); ++i)
					n_skinned += u32(skin_candidates[i].parts.size());
				skin_candidates.resize(cap);
			}
		}

		const u32 n_dyn_rigid = u32(s_dyn_inst.size());
		for (size_t ci = 0; ci < skin_candidates.size(); ++ci)
		{
			const SkinCandidate& cand = skin_candidates[ci];
			const u16 bone_cnt = cand.K->LL_BoneCount();
			if (!bone_cnt)
				continue;

			u64 total_verts = 0;
			std::vector<std::array<u64, 5>> sig;
			sig.reserve(cand.parts.size());
			for (const SkinnedMeshPart& p : cand.parts)
			{
				sig.push_back({ u64(p.mesh->p_rm_Vertices), u64(p.mesh->p_rm_Indices), p.mesh->vBase, p.ibase, p.icount });
				total_verts += p.mesh->vCount;
			}
			if (!total_verts)
				continue;

			SkinObject& obj = s_scene.skin_cache[u64(cand.K)];
			if (!obj.out_pos || !obj.blas || obj.sig != sig)
			{
				if (obj.out_pos || obj.blas)
					wait_once();
				obj.release_resources();
				obj.out_pos_bytes = total_verts * 12;
				obj.out_pos = create_buffer(obj.out_pos_bytes, D3D12_HEAP_TYPE_DEFAULT,
				                            D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COMMON);
				if (!obj.out_pos)
				{
					n_badfmt += u32(cand.parts.size());
					continue;
				}
				if (!obj.out_pos_srv_alloc && alloc_view(obj.out_pos_srv))
				{
					raw_buffer_view(obj.out_pos, obj.out_pos_srv.cpu);
					obj.out_pos_srv_alloc = true;
				}
				obj.sig = std::move(sig);
				obj.geoms.reserve(cand.parts.size());
				u64 v_off_bytes = 0;
				const D3D12_GPU_VIRTUAL_ADDRESS out_va = obj.out_pos->GetGPUVirtualAddress();
				for (const SkinnedMeshPart& p : cand.parts)
				{
					dx12::Resource* vb = p.mesh->p_rm_Vertices;
					dx12::Resource* ib = p.mesh->p_rm_Indices;
					auto retain = [&](dx12::Resource* r) {
						if (std::find(obj.refs.begin(), obj.refs.end(), r) == obj.refs.end())
						{
							r->AddRef();
							obj.refs.push_back(r);
						}
					};
					retain(vb);
					retain(ib);

					D3D12_RAYTRACING_GEOMETRY_DESC g = {};
					g.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
					g.Flags = D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE;
					g.Triangles.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT;
					g.Triangles.VertexBuffer = { out_va + v_off_bytes, 12 };
					g.Triangles.VertexCount = p.mesh->vCount;
					g.Triangles.IndexFormat = DXGI_FORMAT_R16_UINT;
					g.Triangles.IndexBuffer = ib->Native()->GetGPUVirtualAddress() + u64(p.ibase) * 2;
					g.Triangles.IndexCount = p.icount - p.icount % 3;
					obj.geoms.push_back(g);
					v_off_bytes += u64(p.mesh->vCount) * 12;
				}

				D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS in = {};
				in.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
				in.Flags = kSkinBlasFlags;
				in.NumDescs = UINT(obj.geoms.size());
				in.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
				in.pGeometryDescs = obj.geoms.data();
				D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO info = {};
				d5->GetRaytracingAccelerationStructurePrebuildInfo(&in, &info);
				obj.blas = create_buffer(info.ResultDataMaxSizeInBytes, D3D12_HEAP_TYPE_DEFAULT,
				                         D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
				                         D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE);
				if (!obj.blas)
				{
					obj.release_resources();
					n_badfmt += u32(cand.parts.size());
					continue;
				}
				obj.build_scratch = info.ScratchDataSizeInBytes;
				obj.update_scratch = info.UpdateScratchDataSizeInBytes;
				obj.pos_state = D3D12_RESOURCE_STATE_COMMON;
				obj.blas_built = false;
				obj.refit_count = u32(ci) % 60;
			}

			// Periodic full rebuild (staggered) keeps BVH quality high after repeated refits
			const bool need_full_build = !obj.blas_built || (obj.last_gen + 1 != s_scene.skin_gen) || (obj.refit_count >= 60);
			const bool is_update = !need_full_build;
			if (is_update)
			{
				obj.refit_count++;
				n_skin_refits++;
				max_blas_scratch = _max(max_blas_scratch, obj.update_scratch);
			}
			else
			{
				obj.refit_count = 0;
				obj.blas_built = true;
				n_skin_builds++;
				max_blas_scratch = _max(max_blas_scratch, obj.build_scratch);
			}
			obj.last_gen = s_scene.skin_gen;

			const u32 bone_float4_off = u32(s_bone_upload.size() / 4);
			const size_t base_f = s_bone_upload.size();
			s_bone_upload.resize(base_f + size_t(bone_cnt) * 12);
			for (u16 b = 0; b < bone_cnt; ++b)
			{
				const Fmatrix& M = cand.K->LL_GetTransform_R(b);
				float* dst = &s_bone_upload[base_f + size_t(b) * 12];
				dst[0] = M._11; dst[1] = M._21; dst[2] = M._31; dst[3] = M._41;
				dst[4] = M._12; dst[5] = M._22; dst[6] = M._32; dst[7] = M._42;
				dst[8] = M._13; dst[9] = M._23; dst[10] = M._33; dst[11] = M._43;
			}

			batch->skin_barriers.push_back({ obj.out_pos, obj.pos_state });
			obj.pos_state = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;

			u32 out_off_bytes = 0;
			const D3D12_GPU_VIRTUAL_ADDRESS out_va = obj.out_pos->GetGPUVirtualAddress();
			for (const SkinnedMeshPart& p : cand.parts)
			{
				dx12::Resource* vb = p.mesh->p_rm_Vertices;
				dx12::Resource* ib = p.mesh->p_rm_Indices;
				add_read(vb, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
				add_read(ib, D3D12_RESOURCE_STATE_INDEX_BUFFER | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
				batch->skin_dispatches.push_back({
					p.mesh->vCount,
					p.mesh->vBase * p.stride,
					p.stride,
					p.mode,
					out_off_bytes,
					bone_float4_off,
					vb->Native()->GetGPUVirtualAddress(),
					out_va
				});
				out_off_bytes += p.mesh->vCount * 12;
			}
			{
				const u64 sc = is_update ? obj.update_scratch : obj.build_scratch;
				batch->skin_blas.push_back({ obj.blas, obj.geoms, is_update, sc });
				skin_blas_scratch_total += (sc + 255) & ~u64(255);
			}

			const u32 dyn_base_idx = u32(s_dyn_geoms.size());
			u32 part_out_off = 0;
			for (const SkinnedMeshPart& p : cand.parts)
			{
				GeomInfo gi = resolve_dyn_geom_info(p.vis, p.mesh, p.ibase, 1.f / 1024.f, kGeomDyn, n_dyn_nomat);
				if (obj.out_pos_srv_alloc)
				{
					gi.pos_vb = obj.out_pos_srv.index;
					gi.pos_vb_offset = part_out_off;
					gi.pos_stride = 12;
					gi.pos_offset = 0;
				}
				else
				{
					gi.pos_vb = 0xFFFFFFFFu;
				}
				s_dyn_geoms.push_back(gi);
				if (cand.hud && gi.tex != 0xFFFFFFFFu) s_hud_texs.push_back({ gi.tex, gi.flags });
				part_out_off += p.mesh->vCount * 12;
			}

			D3D12_RAYTRACING_INSTANCE_DESC d = {};
			write_instance_xform(d, cand.xform);
			d.InstanceID = obj.out_pos_srv_alloc ? (kGeomDynBit | dyn_base_idx) : kInstanceDyn;
			d.InstanceMask = cand.hud ? kMaskHud : kMaskDyn;
			if (cand.hud)
				n_hud_inst++;
			d.Flags = D3D12_RAYTRACING_INSTANCE_FLAG_NONE;
			d.AccelerationStructure = obj.blas->GetGPUVirtualAddress();
			s_dyn_inst.push_back(d);

			n_skin_objs++;
			n_skin_meshes += u32(cand.parts.size());
		}

		// Retire skinned cache entries unused well past the in-flight frame ring (safe without WaitIdle)
		for (auto it = s_scene.skin_cache.begin(); it != s_scene.skin_cache.end();)
		{
			if (s_scene.skin_gen - it->second.last_gen > Scene::kRing + 60)
			{
				it->second.release_resources();
				it = s_scene.skin_cache.erase(it);
			}
			else
				++it;
		}

		// Grass instances from CDetailManager's 360-degree slot cache (cached and refreshed on camera move/turn or every 8 frames)
		u32 n_grass_visible = 0;
		CDetailManager* dm = RImplementation.Details;
		if (ps_rtx_grass && ps_rtx_grass_max > 0 && dm && dm == s_scene.grass_mgr && dm->hw_VB == s_scene.grass_vb &&
		    dm->dtFS && dm->cache && psDeviceFlags.is(rsDetails) && !s_scene.grass_types.empty())
		{
			const bool moved = Device.vCameraPosition.distance_to_sqr(s_scene.grass_cam_pos) > 0.25f;
			const bool turned = Device.vCameraDirection.dotproduct(s_scene.grass_cam_dir) < 0.985f;
			const bool aged = (Device.dwFrame - s_scene.grass_update_frame) >= 8;
			const bool params = (s_scene.grass_last_radius != ps_rtx_grass_radius) || (s_scene.grass_last_max != ps_rtx_grass_max);
			if (s_scene.grass_dirty || moved || turned || aged || params)
			{
				s_scene.grass_instances.clear();
				s_scene.grass_heights.clear();
				const Fvector cam_pos = Device.vCameraPosition;
				const Fvector cam_dir = Device.vCameraDirection;
				const float grass_r_sq = ps_rtx_grass_radius * ps_rtx_grass_radius;
				struct GrassSlotRef
				{
					float dist_sq;
					const CDetailManager::Slot* slot;
				};
				static std::vector<GrassSlotRef> s_grass_slots;
				s_grass_slots.clear();
				const size_t obj_cnt = _min(size_t(dm->objects.size()), s_scene.grass_types.size());
				for (u32 gz = 0; gz < dm_cache_line; ++gz)
				{
					for (u32 gx = 0; gx < dm_cache_line; ++gx)
					{
						const CDetailManager::Slot* S = dm->cache[gz][gx];
						if (!S || S->empty || S->type != CDetailManager::stReady)
							continue;
						const float slot_d = S->vis.sphere.P.distance_to_sqr(cam_pos);
						const float slot_lim = ps_rtx_grass_radius + S->vis.sphere.R;
						if (slot_d <= slot_lim * slot_lim)
							s_grass_slots.push_back({ slot_d, S });
					}
				}
				std::sort(s_grass_slots.begin(), s_grass_slots.end(),
				          [](const GrassSlotRef& a, const GrassSlotRef& b) { return a.dist_sq < b.dist_sq; });
				const size_t cap = size_t(_max(ps_rtx_grass_max, 0));
				u32 n_grass_behind = 0;
				for (const GrassSlotRef& sr : s_grass_slots)
				{
					if (s_scene.grass_instances.size() >= cap)
						break;
					for (u32 sp_id = 0; sp_id < dm_obj_in_slot; ++sp_id)
					{
						const CDetailManager::SlotPart& sp = sr.slot->G[sp_id];
						if (sp.id == DetailSlot::ID_Empty || sp.id >= obj_cnt)
							continue;
						const GrassType& gt = s_scene.grass_types[sp.id];
						if (!gt.blas_va)
							continue;
						n_grass_visible += u32(sp.items.size());
						for (const CDetailManager::SlotItem* si : sp.items)
						{
							if (!si || si->scale <= 0.f)
								continue;
							const Fvector& pos = si->mRotY.c;
							const float dx = pos.x - cam_pos.x;
							const float dy = pos.y - cam_pos.y;
							const float dz = pos.z - cam_pos.z;
							if (dx * dx + dy * dy + dz * dz > grass_r_sq)
								continue;
							// RTX: the blade as the raster draws it (DetailManager.cpp, deffer_grass.vs): shrunk with the
							// slot's distance (scale * alpha_i, unless r__no_scale_on_fade) and, with ssfx_terrain_grass_align,
							// pushed halfway back up from the terrain normal (P.xz -= 0.5 N.xz H). Without them the RT blades
							// leaned and stood taller than the raster ones and the rays from a grass pixel found another blade.
							Fmatrix M = si->mRotY;
							float s = si->scale;
							if (!psDeviceFlags2.test(rsNoScale))
							{
								const float fade_lim = dm_fade * dm_fade;
								const float a_fade = sr.dist_sq < 1.f ? 0.f : (sr.dist_sq - 1.f) / _max(fade_lim - 1.f, 1.f);
								s *= _max(0.f, 1.f - a_fade);
							}
							M._11 *= s; M._21 *= s; M._31 *= s;
							M._12 *= s; M._22 *= s; M._32 *= s;
							M._13 *= s; M._23 *= s; M._33 *= s;
							if (ps_ssfx_terrain_grass_align > 0)
							{
								const float kx = 0.5f * si->normal.x, kz = 0.5f * si->normal.z;
								M._11 -= kx * M._12; M._21 -= kx * M._22; M._31 -= kx * M._32;
								M._13 -= kz * M._12; M._23 -= kz * M._22; M._33 -= kz * M._32;
							}
							if (dx * cam_dir.x + dy * cam_dir.y + dz * cam_dir.z < 0.f)
								n_grass_behind++;
							D3D12_RAYTRACING_INSTANCE_DESC d = {};
							write_instance_xform(d, M);
							d.InstanceID = gt.instance_id;
							d.InstanceMask = kMaskGrass;
							d.Flags = D3D12_RAYTRACING_INSTANCE_FLAG_TRIANGLE_CULL_DISABLE;
							d.AccelerationStructure = gt.blas_va;
							s_scene.grass_instances.push_back(d);
							s_scene.grass_heights.push_back(gt.height);
							if (s_scene.grass_instances.size() >= cap)
								break;
						}
						if (s_scene.grass_instances.size() >= cap)
							break;
					}
				}
				s_scene.grass_cam_pos = cam_pos;
				s_scene.grass_cam_dir = cam_dir;
				s_scene.grass_update_frame = Device.dwFrame;
				s_scene.grass_last_radius = ps_rtx_grass_radius;
				s_scene.grass_last_max = ps_rtx_grass_max;
				s_scene.grass_dirty = false;
				s_scene.grass_gpu_dirty = true;
				s_dyn_stats.grass_visible = n_grass_visible;
				s_dyn_stats.grass_behind = n_grass_behind;
			}
		}
		else
		{
			if (!s_scene.grass_instances.empty())
				s_scene.grass_gpu_dirty = true;
			s_scene.grass_instances.clear();
			s_scene.grass_heights.clear();
			s_scene.grass_dirty = true;
			s_dyn_stats.grass_visible = 0;
			s_dyn_stats.grass_behind = 0;
			if (ps_rtx_grass && dm && (dm != s_scene.grass_mgr || dm->hw_VB != s_scene.grass_vb))
				s_level_dirty = true;
		}

		// Wind: near trees (deformed per-vertex copy + ALLOW_UPDATE BLAS) and GPU grass shear
		if (s_scene.wind_probe_pending[slot] && s_scene.wind_probe_rb[slot])
		{
			float* pdata = nullptr;
			if (SUCCEEDED(s_scene.wind_probe_rb[slot]->Map(0, nullptr, reinterpret_cast<void**>(&pdata))))
			{
				s_dyn_stats.wind_probe_disp = pdata[0];
				s_dyn_stats.wind_probe_h = pdata[1];
				s_scene.wind_probe_rb[slot]->Unmap(0, nullptr);
				if (wind_wanted)
					Msg("* RTX: wind probe: tree[0] disp %.4f m (H=%.1f m), grass %u",
					    s_dyn_stats.wind_probe_disp, s_dyn_stats.wind_probe_h, u32(s_scene.grass_instances.size()));
			}
			s_scene.wind_probe_pending[slot] = false;
		}

		u32 waves_srv_idx = 0;
		if (wind_wanted && s_scene.wind_wave_alloc && s_scene.wind_wave.tex._get())
		{
			dx12::Resource* s = s_scene.wind_wave.tex->surface_get();
			if (s)
				s->Release();
			ID3D12Resource* native = s ? s->Native() : nullptr;
			if (native != s_scene.wind_wave.native)
			{
				wait_once();
				if (native)
					texture_view(native, s_scene.wind_wave.view.cpu);
				s_scene.wind_wave.native = native;
			}
			if (s && native)
			{
				add_read(s, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
				waves_srv_idx = s_scene.wind_wave.view.index;
			}
		}

		const bool wind_ready = wind_wanted && waves_srv_idx != 0;
		const bool wind_tree_ok = wind_ready && ps_rtx_trees && ps_rtx_wind_trees_max > 0 && !s_scene.wind_trees.empty() &&
		                          create_wind_pipeline(L"rt_wind_tree.hlsl", s_wind_tree_pso, s_wind_tree_failed);
		const bool wind_grass_ok = wind_ready && !s_scene.grass_instances.empty() &&
		                           create_wind_pipeline(L"rt_wind_grass.hlsl", s_wind_grass_pso, s_wind_grass_failed);

		++s_scene.wind_gen;
		struct WindPatch
		{
			u32 base_inst_idx;
			D3D12_GPU_VIRTUAL_ADDRESS blas_va;
			u32 instance_id;
		};
		static std::vector<WindPatch> s_wind_patches;
		s_wind_patches.clear();
		u32 n_wind_trees = 0, n_wind_builds = 0, n_wind_refits = 0;
		u64 wind_blas_scratch_total = 0;
		const D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAGS kWindBlasFlags =
			D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_UPDATE |
			D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;

		if (wind_tree_ok)
		{
			struct WindCand
			{
				u32 idx;
				float dist_sq;
			};
			static std::vector<WindCand> s_wind_cands;
			s_wind_cands.clear();
			for (u32 i = 0; i < u32(s_scene.wind_trees.size()); ++i)
			{
				const TreeWindSource& tw = s_scene.wind_trees[i];
				const float lim = ps_rtx_wind_trees_radius + tw.radius;
				const float dsq = tw.center.distance_to_sqr(Device.vCameraPosition);
				if (dsq <= lim * lim)
					s_wind_cands.push_back({ i, dsq });
			}
			std::sort(s_wind_cands.begin(), s_wind_cands.end(),
			          [](const WindCand& a, const WindCand& b) { return a.dist_sq < b.dist_sq; });
			const size_t cap = _min(s_wind_cands.size(), size_t(_max(ps_rtx_wind_trees_max, 0)));
			s_wind_cands.resize(cap);

			if (!s_wind_cands.empty() && (!s_scene.wind_probe_buf || !s_scene.wind_probe_zero))
			{
				if (!s_scene.wind_probe_buf)
					s_scene.wind_probe_buf = create_buffer(16, D3D12_HEAP_TYPE_DEFAULT,
					                                       D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COMMON);
				if (!s_scene.wind_probe_zero)
				{
					s_scene.wind_probe_zero = create_buffer(16, D3D12_HEAP_TYPE_UPLOAD,
					                                        D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ);
					void* zp = nullptr;
					if (s_scene.wind_probe_zero && SUCCEEDED(s_scene.wind_probe_zero->Map(0, nullptr, &zp)))
					{
						memset(zp, 0, 16);
						s_scene.wind_probe_zero->Unmap(0, nullptr);
					}
				}
			}
			if (!s_wind_cands.empty() && !s_scene.wind_probe_rb[slot])
				s_scene.wind_probe_rb[slot] = create_buffer(16, D3D12_HEAP_TYPE_READBACK,
				                                            D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST);

			for (size_t ci = 0; ci < s_wind_cands.size(); ++ci)
			{
				const TreeWindSource& tw = s_scene.wind_trees[s_wind_cands[ci].idx];
				TreeWindObject& obj = s_scene.tree_wind_cache[tw.base_inst_idx];
				const u64 need_bytes = u64(tw.vcount) * 12;
				if (!obj.out_pos || !obj.blas || obj.out_pos_bytes != need_bytes)
				{
					if (obj.out_pos || obj.blas)
						wait_once();
					obj.release_resources();
					obj.out_pos = create_buffer(need_bytes, D3D12_HEAP_TYPE_DEFAULT,
					                            D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COMMON);
					if (!obj.out_pos)
						continue;
					if (!obj.out_pos_srv_alloc && alloc_view(obj.out_pos_srv))
					{
						raw_buffer_view(obj.out_pos, obj.out_pos_srv.cpu);
						obj.out_pos_srv_alloc = true;
					}
					obj.out_pos_bytes = need_bytes;
					obj.geom = {};
					obj.geom.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
					obj.geom.Flags = (tw.instance_id != 0xFFFFFF) ? D3D12_RAYTRACING_GEOMETRY_FLAG_NONE : D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE;
					obj.geom.Triangles.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT;
					obj.geom.Triangles.VertexBuffer = { obj.out_pos->GetGPUVirtualAddress(), 12 };
					obj.geom.Triangles.VertexCount = tw.vcount;
					obj.geom.Triangles.IndexFormat = DXGI_FORMAT_R16_UINT;
					obj.geom.Triangles.IndexBuffer = tw.ib->Native()->GetGPUVirtualAddress() + u64(tw.ibase) * 2;
					obj.geom.Triangles.IndexCount = tw.icount;

					D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS in = {};
					in.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
					in.Flags = kWindBlasFlags;
					in.NumDescs = 1;
					in.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
					in.pGeometryDescs = &obj.geom;
					D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO info = {};
					d5->GetRaytracingAccelerationStructurePrebuildInfo(&in, &info);
					{
						// RTX: sized for both build flavours (rt_wind_rebuild 0 builds without ALLOW_UPDATE; the test
						// hung the GPU with buffers sized for the updatable build only)
						D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS in2 = in;
						in2.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
						D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO info2 = {};
						d5->GetRaytracingAccelerationStructurePrebuildInfo(&in2, &info2);
						info.ResultDataMaxSizeInBytes = _max(info.ResultDataMaxSizeInBytes, info2.ResultDataMaxSizeInBytes);
						info.ScratchDataSizeInBytes = _max(info.ScratchDataSizeInBytes, info2.ScratchDataSizeInBytes);
					}
					obj.blas = create_buffer(info.ResultDataMaxSizeInBytes, D3D12_HEAP_TYPE_DEFAULT,
					                         D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
					                         D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE);
					if (!obj.blas)
					{
						obj.release_resources();
						continue;
					}
					obj.build_scratch = info.ScratchDataSizeInBytes;
					obj.update_scratch = info.UpdateScratchDataSizeInBytes;
					obj.pos_state = D3D12_RESOURCE_STATE_COMMON;
					obj.blas_built = false;
					obj.refit_count = u32(ci) % u32(_max(ps_rtx_wind_rebuild, 1));
				}

				// RTX: rt_wind_rebuild 0: a full build every frame without ALLOW_UPDATE (a BVH built to be refit traces
				// slower); a BLAS built that way cannot be refit, so the mode switch forces a build
				const bool wind_updatable = ps_rtx_wind_rebuild != 0;
				const bool need_full_build = !obj.blas_built || (obj.last_gen + 1 != s_scene.wind_gen) || !wind_updatable ||
				                             !obj.built_updatable || (obj.refit_count >= u32(_max(ps_rtx_wind_rebuild, 1)));
				const bool is_update = !need_full_build;
				if (is_update)
				{
					obj.refit_count++;
					n_wind_refits++;
					const u64 s = (obj.update_scratch + 255) & ~u64(255);
					max_blas_scratch = _max(max_blas_scratch, s);
					wind_blas_scratch_total += s;
				}
				else
				{
					obj.refit_count = 0;
					obj.blas_built = true;
					obj.built_updatable = wind_updatable;
					n_wind_builds++;
					const u64 s = (obj.build_scratch + 255) & ~u64(255);
					max_blas_scratch = _max(max_blas_scratch, s);
					wind_blas_scratch_total += s;
				}
				obj.last_gen = s_scene.wind_gen;

				add_read(tw.vb, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
				add_read(tw.ib, D3D12_RESOURCE_STATE_INDEX_BUFFER | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
				batch->wind_barriers.push_back({ obj.out_pos, obj.pos_state });
				obj.pos_state = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;

				batch->wind_tree_dispatches.push_back({
					tw.vcount,
					tw.vbase * tw.stride,
					tw.stride,
					tw.pos_offset,
					tw.uv_offset,
					tw.wind_mode,
					tw.uv_short ? 1u : 0u,
					tw.xform,
					tw.vb->Native()->GetGPUVirtualAddress(),
					obj.out_pos->GetGPUVirtualAddress()
				});
				batch->wind_blas.push_back({ obj.blas, obj.geom, obj.build_scratch, obj.update_scratch, is_update, wind_updatable });
				u32 wind_inst_id = tw.base_geom_idx;
				if (obj.out_pos_srv_alloc && tw.base_geom_idx < s_scene.base_geoms.size())
				{
					GeomInfo gi = s_scene.base_geoms[tw.base_geom_idx];
					gi.pos_vb = obj.out_pos_srv.index;
					gi.pos_vb_offset = 0;
					gi.pos_stride = 12;
					gi.pos_offset = 0;
					const u32 dg_idx = u32(s_dyn_geoms.size());
					s_dyn_geoms.push_back(gi);
					wind_inst_id = kGeomDynBit | dg_idx;
				}
				s_wind_patches.push_back({ tw.base_inst_idx, obj.blas->GetGPUVirtualAddress(), wind_inst_id });
				n_wind_trees++;
			}
		}

		for (auto it = s_scene.tree_wind_cache.begin(); it != s_scene.tree_wind_cache.end();)
		{
			if (s_scene.wind_gen - it->second.last_gen > Scene::kRing + 60)
			{
				it->second.release_resources();
				it = s_scene.tree_wind_cache.erase(it);
			}
			else
				++it;
		}
		if (!wind_wanted)
		{
			s_dyn_stats.wind_probe_disp = 0.f;
			s_dyn_stats.wind_probe_h = 0.f;
		}

		const UINT base_cnt = UINT(s_scene.base_instances.size());
		const UINT dyn_cnt = UINT(s_dyn_inst.size());
		const UINT grass_cnt = UINT(s_scene.grass_instances.size());
		const UINT total_cnt = base_cnt + dyn_cnt + grass_cnt;
		s_scene.tlas_has_dyn = (dyn_cnt > 0) || (grass_cnt > 0) || (n_wind_trees > 0);

		D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS tl = {};
		tl.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
		tl.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
		tl.NumDescs = total_cnt;
		tl.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
		D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO ti = {};
		d5->GetRaytracingAccelerationStructurePrebuildInfo(&tl, &ti);
		d5->Release();

		const u64 base_bytes = u64(base_cnt) * sizeof(D3D12_RAYTRACING_INSTANCE_DESC);
		const u64 dyn_bytes = u64(dyn_cnt) * sizeof(D3D12_RAYTRACING_INSTANCE_DESC);
		const u64 grass_bytes = u64(grass_cnt) * sizeof(D3D12_RAYTRACING_INSTANCE_DESC);
		const u64 grass_h_bytes = u64(grass_cnt) * sizeof(float);
		const u64 need_base_dyn = base_bytes + dyn_bytes;
		const u64 need_total_inst = need_base_dyn + grass_bytes;
		const u64 need_bones = u64(s_bone_upload.size()) * sizeof(float);
		// skin and wind BLAS ops share one packed scratch region (the skin builds ran one after another behind a
		// UAV barrier each, 1.55 ms on 16 NPCs); capped, an overflow only adds a barrier and starts over
		const u64 desired_wind_scratch = _min(wind_blas_scratch_total + skin_blas_scratch_total, u64(12 * 1024 * 1024));
		const u64 need_scratch = _max(ti.ScratchDataSizeInBytes, _max(max_blas_scratch, desired_wind_scratch));
		if (need_base_dyn > s_scene.instances_cap[slot])
		{
			wait_once();
			safe_release(s_scene.instances_ring[slot]);
			const u64 alloc = u64(base_cnt + dyn_cnt + 1024) * sizeof(D3D12_RAYTRACING_INSTANCE_DESC);
			s_scene.instances_ring[slot] = create_buffer(alloc, D3D12_HEAP_TYPE_UPLOAD,
			                                             D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ);
			s_scene.instances_cap[slot] = s_scene.instances_ring[slot] ? alloc : 0;
		}
		if (need_total_inst > s_scene.tlas_instances_cap)
		{
			wait_once();
			safe_release(s_scene.tlas_instances);
			const u64 alloc = u64(total_cnt + 2048) * sizeof(D3D12_RAYTRACING_INSTANCE_DESC);
			s_scene.tlas_instances = create_buffer(alloc, D3D12_HEAP_TYPE_DEFAULT,
			                                       D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COMMON);
			s_scene.tlas_instances_cap = s_scene.tlas_instances ? alloc : 0;
			s_scene.tlas_instances_state = D3D12_RESOURCE_STATE_COMMON;
		}
		if (grass_cnt > 0)
		{
			if (grass_cnt > s_scene.grass_buf_cap)
			{
				wait_once();
				safe_release(s_scene.grass_base_buf);
				safe_release(s_scene.grass_heights_buf);
				const u64 alloc_cnt = u64(grass_cnt) + 2048;
				s_scene.grass_base_buf = create_buffer(alloc_cnt * sizeof(D3D12_RAYTRACING_INSTANCE_DESC), D3D12_HEAP_TYPE_DEFAULT,
				                                       D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COMMON);
				s_scene.grass_heights_buf = create_buffer(alloc_cnt * sizeof(float), D3D12_HEAP_TYPE_DEFAULT,
				                                          D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COMMON);
				s_scene.grass_buf_cap = (s_scene.grass_base_buf && s_scene.grass_heights_buf) ? alloc_cnt : 0;
				s_scene.grass_base_state = s_scene.grass_heights_state = D3D12_RESOURCE_STATE_COMMON;
				s_scene.grass_gpu_dirty = true;
			}
			if (s_scene.grass_gpu_dirty && grass_cnt > s_scene.grass_upload_cap[slot])
			{
				wait_once();
				safe_release(s_scene.grass_base_upload[slot]);
				safe_release(s_scene.grass_heights_upload[slot]);
				const u64 alloc_cnt = u64(grass_cnt) + 2048;
				s_scene.grass_base_upload[slot] = create_buffer(alloc_cnt * sizeof(D3D12_RAYTRACING_INSTANCE_DESC), D3D12_HEAP_TYPE_UPLOAD,
				                                                D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ);
				s_scene.grass_heights_upload[slot] = create_buffer(alloc_cnt * sizeof(float), D3D12_HEAP_TYPE_UPLOAD,
				                                                   D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ);
				s_scene.grass_upload_cap[slot] = (s_scene.grass_base_upload[slot] && s_scene.grass_heights_upload[slot]) ? alloc_cnt : 0;
			}
		}
		if (need_bones > s_scene.bones_cap[slot])
		{
			wait_once();
			safe_release(s_scene.bones_ring[slot]);
			const u64 alloc = _max(need_bones + 32 * 1024, u64(128 * 1024));
			s_scene.bones_ring[slot] = create_buffer(alloc, D3D12_HEAP_TYPE_UPLOAD,
			                                         D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ);
			s_scene.bones_cap[slot] = s_scene.bones_ring[slot] ? alloc : 0;
		}
		if (ti.ResultDataMaxSizeInBytes > s_scene.tlas_cap)
		{
			wait_once();
			safe_release(s_scene.tlas);
			const u64 alloc = ti.ResultDataMaxSizeInBytes + 512 * 1024;
			s_scene.tlas = create_buffer(alloc, D3D12_HEAP_TYPE_DEFAULT,
			                             D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
			                             D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE);
			s_scene.tlas_cap = s_scene.tlas ? alloc : 0;
		}
		if (need_scratch > s_scene.scratch_cap)
		{
			wait_once();
			safe_release(s_scene.scratch);
			const u64 alloc = need_scratch + 256 * 1024;
			s_scene.scratch = create_buffer(alloc, D3D12_HEAP_TYPE_DEFAULT,
			                                D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COMMON);
			s_scene.scratch_cap = s_scene.scratch ? alloc : 0;
		}

		ID3D12Resource* inst_buf = s_scene.instances_ring[slot];
		ID3D12Resource* bone_buf = need_bones ? s_scene.bones_ring[slot] : nullptr;
		if (!inst_buf || !s_scene.tlas || !s_scene.scratch || !s_scene.tlas_instances || (need_bones && !bone_buf))
			return;
		if (grass_cnt > 0 && (!s_scene.grass_base_buf || !s_scene.grass_heights_buf))
			return;

		BYTE* mapped = nullptr;
		if (FAILED(inst_buf->Map(0, nullptr, reinterpret_cast<void**>(&mapped))))
			return;
		if (base_bytes)
			memcpy(mapped, s_scene.base_instances.data(), base_bytes);
		for (const WindPatch& wp : s_wind_patches)
		{
			D3D12_RAYTRACING_INSTANCE_DESC* d = reinterpret_cast<D3D12_RAYTRACING_INSTANCE_DESC*>(mapped) + wp.base_inst_idx;
			d->Transform[0][0] = 1.f; d->Transform[0][1] = 0.f; d->Transform[0][2] = 0.f; d->Transform[0][3] = 0.f;
			d->Transform[1][0] = 0.f; d->Transform[1][1] = 1.f; d->Transform[1][2] = 0.f; d->Transform[1][3] = 0.f;
			d->Transform[2][0] = 0.f; d->Transform[2][1] = 0.f; d->Transform[2][2] = 1.f; d->Transform[2][3] = 0.f;
			d->InstanceID = wp.instance_id;
			d->AccelerationStructure = wp.blas_va;
		}
		if (dyn_bytes)
			memcpy(mapped + base_bytes, s_dyn_inst.data(), dyn_bytes);
		inst_buf->Unmap(0, nullptr);

		s_scene.last_dyn_geoms_srv = 0xFFFFFFFFu;
		if (!s_dyn_geoms.empty())
		{
			const u64 need_dg = u64(s_dyn_geoms.size()) * sizeof(GeomInfo);
			if (!s_scene.dyn_geoms_srv_alloc[slot])
			{
				if (alloc_view(s_scene.dyn_geoms_srv[slot]))
					s_scene.dyn_geoms_srv_alloc[slot] = true;
			}
			if (s_scene.dyn_geoms_srv_alloc[slot])
			{
				if (need_dg > s_scene.dyn_geoms_cap[slot])
				{
					wait_once();
					safe_release(s_scene.dyn_geoms_ring[slot]);
					const u64 alloc = _max(need_dg + 128 * sizeof(GeomInfo), u64(256 * sizeof(GeomInfo)));
					s_scene.dyn_geoms_ring[slot] = create_buffer(alloc, D3D12_HEAP_TYPE_UPLOAD,
					                                             D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ);
					s_scene.dyn_geoms_cap[slot] = s_scene.dyn_geoms_ring[slot] ? alloc : 0;
					if (s_scene.dyn_geoms_ring[slot])
						struct_buffer_view(s_scene.dyn_geoms_ring[slot], UINT(alloc / sizeof(GeomInfo)), sizeof(GeomInfo),
						                   s_scene.dyn_geoms_srv[slot].cpu);
				}
				if (s_scene.dyn_geoms_ring[slot])
				{
					void* dgmap = nullptr;
					if (SUCCEEDED(s_scene.dyn_geoms_ring[slot]->Map(0, nullptr, &dgmap)))
					{
						memcpy(dgmap, s_dyn_geoms.data(), need_dg);
						s_scene.dyn_geoms_ring[slot]->Unmap(0, nullptr);
						s_scene.last_dyn_geoms_srv = s_scene.dyn_geoms_srv[slot].index;
					}
				}
			}
		}

		if (grass_cnt > 0 && s_scene.grass_gpu_dirty && s_scene.grass_base_upload[slot] && s_scene.grass_heights_upload[slot])
		{
			BYTE* gmap = nullptr;
			if (SUCCEEDED(s_scene.grass_base_upload[slot]->Map(0, nullptr, reinterpret_cast<void**>(&gmap))))
			{
				memcpy(gmap, s_scene.grass_instances.data(), grass_bytes);
				s_scene.grass_base_upload[slot]->Unmap(0, nullptr);
			}
			if (SUCCEEDED(s_scene.grass_heights_upload[slot]->Map(0, nullptr, reinterpret_cast<void**>(&gmap))))
			{
				memcpy(gmap, s_scene.grass_heights.data(), grass_h_bytes);
				s_scene.grass_heights_upload[slot]->Unmap(0, nullptr);
			}
			batch->upload_grass = true;
			batch->grass_base_upload = s_scene.grass_base_upload[slot];
			batch->grass_heights_upload = s_scene.grass_heights_upload[slot];
			batch->grass_base_buf = s_scene.grass_base_buf;
			batch->grass_heights_buf = s_scene.grass_heights_buf;
			batch->grass_base_before = s_scene.grass_base_state;
			batch->grass_heights_before = s_scene.grass_heights_state;
			s_scene.grass_base_state = s_scene.grass_heights_state = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
			s_scene.grass_gpu_dirty = false;
		}

		if (need_bones)
		{
			BYTE* bmap = nullptr;
			if (FAILED(bone_buf->Map(0, nullptr, reinterpret_cast<void**>(&bmap))))
				return;
			memcpy(bmap, s_bone_upload.data(), need_bones);
			bone_buf->Unmap(0, nullptr);
			batch->bones = bone_buf;
			batch->skin_root = s_skin_root;
			batch->skin_pso = s_skin_pso;
		}

		if (!batch->wind_tree_dispatches.empty() || wind_grass_ok)
		{
			batch->wind_root = s_wind_root;
			batch->wind_tree_pso = s_wind_tree_pso;
			batch->wind_grass_pso = s_wind_grass_pso;
			batch->heap = HW.pContext->ShaderVisibleHeap();
			batch->waves_srv_idx = waves_srv_idx;
			batch->wsetup_trees = ps_ssfx_wind_trees;
			batch->wsetup_grass = ps_ssfx_wind_grass;
			if (g_pGamePersistent)
			{
				batch->wind_anim = g_pGamePersistent->Environment().wind_anim;
				if (g_pGamePersistent->Environment().CurrentEnv)
				{
					const CEnvDescriptor& E = *g_pGamePersistent->Environment().CurrentEnv;
					batch->wind_params = { E.wind_direction, E.wind_velocity, 0.f, 0.f };
				}
			}
		}

		if (!batch->wind_tree_dispatches.empty() && s_scene.wind_probe_buf)
		{
			batch->wind_probe_buf = s_scene.wind_probe_buf;
			if (s_scene.wind_probe_zero && s_scene.wind_probe_rb[slot] && Device.dwTimeGlobal >= s_scene.wind_probe_next_ms)
			{
				s_scene.wind_probe_next_ms = Device.dwTimeGlobal + 1000;
				batch->wind_tree_dispatches[0].mode |= 0x100u;
				batch->wind_probe_zero = s_scene.wind_probe_zero;
				batch->wind_probe_rb = s_scene.wind_probe_rb[slot];
				batch->do_wind_probe = true;
				s_scene.wind_probe_pending[slot] = true;
			}
		}

		batch->instances = inst_buf;
		batch->tlas_instances = s_scene.tlas_instances;
		batch->tlas_instances_before = s_scene.tlas_instances_state;
		s_scene.tlas_instances_state = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
		batch->base_dyn_bytes = need_base_dyn;
		batch->grass_bytes = grass_bytes;
		batch->grass_heights_bytes = grass_h_bytes;
		batch->grass_cnt = grass_cnt;
		batch->grass_base_buf = s_scene.grass_base_buf;
		batch->grass_heights_buf = s_scene.grass_heights_buf;
		batch->wind_grass = wind_grass_ok;
		batch->tlas = s_scene.tlas;
		batch->scratch = s_scene.scratch;
		batch->scratch_cap = s_scene.scratch_cap;
		batch->instance_count = total_cnt;

		RCache.OnFrameEnd();
		HW.pContext->ExecuteNative([batch, kSkinBlasFlags, kWindBlasFlags](dx12::Context::NativeRecorder& r) {
			for (const Read& rd : batch->reads)
				r.Transition(rd.res, rd.state);
			ID3D12GraphicsCommandList* base = r.List();
			ID3D12GraphicsCommandList4* l = nullptr;
			if (FAILED(base->QueryInterface(IID_PPV_ARGS(&l))))
				return;

			auto push_trans = [](std::vector<D3D12_RESOURCE_BARRIER>& v, ID3D12Resource* res,
			                     D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
				if (res && before != after)
				{
					D3D12_RESOURCE_BARRIER b = {};
					b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
					b.Transition = { res, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, before, after };
					v.push_back(b);
				}
			};

			// Upload grass instances/heights when CPU cache was rebuilt
			if (batch->upload_grass)
			{
				std::vector<D3D12_RESOURCE_BARRIER> pre_up, post_up;
				push_trans(pre_up, batch->grass_base_buf, batch->grass_base_before, D3D12_RESOURCE_STATE_COPY_DEST);
				push_trans(pre_up, batch->grass_heights_buf, batch->grass_heights_before, D3D12_RESOURCE_STATE_COPY_DEST);
				if (!pre_up.empty())
					l->ResourceBarrier(UINT(pre_up.size()), pre_up.data());
				l->CopyBufferRegion(batch->grass_base_buf, 0, batch->grass_base_upload, 0, batch->grass_bytes);
				l->CopyBufferRegion(batch->grass_heights_buf, 0, batch->grass_heights_upload, 0, batch->grass_heights_bytes);
				push_trans(post_up, batch->grass_base_buf, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
				push_trans(post_up, batch->grass_heights_buf, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
				l->ResourceBarrier(UINT(post_up.size()), post_up.data());
			}

			// Copy base + dynamic instances (and static grass if wind is off) into default-heap tlas_instances
			{
				D3D12_RESOURCE_BARRIER pre_cp = {};
				if (batch->tlas_instances_before != D3D12_RESOURCE_STATE_COPY_DEST)
				{
					pre_cp.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
					pre_cp.Transition = { batch->tlas_instances, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
					                      batch->tlas_instances_before, D3D12_RESOURCE_STATE_COPY_DEST };
					l->ResourceBarrier(1, &pre_cp);
				}
				if (batch->base_dyn_bytes)
					l->CopyBufferRegion(batch->tlas_instances, 0, batch->instances, 0, batch->base_dyn_bytes);
				if (batch->grass_cnt > 0 && !batch->wind_grass)
				{
					D3D12_RESOURCE_BARRIER gb_src = {};
					gb_src.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
					gb_src.Transition = { batch->grass_base_buf, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
					                      D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_SOURCE };
					l->ResourceBarrier(1, &gb_src);
					l->CopyBufferRegion(batch->tlas_instances, batch->base_dyn_bytes, batch->grass_base_buf, 0, batch->grass_bytes);
					gb_src.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
					gb_src.Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
					l->ResourceBarrier(1, &gb_src);
				}

				const D3D12_RESOURCE_STATES after_cp = (batch->grass_cnt > 0 && batch->wind_grass)
					? D3D12_RESOURCE_STATE_UNORDERED_ACCESS
					: D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
				D3D12_RESOURCE_BARRIER post_cp = {};
				post_cp.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
				post_cp.Transition = { batch->tlas_instances, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
				                       D3D12_RESOURCE_STATE_COPY_DEST, after_cp };
				l->ResourceBarrier(1, &post_cp);
			}

			if (!batch->skin_dispatches.empty())
			{
				std::vector<D3D12_RESOURCE_BARRIER> pre_skin, post_skin;
				pre_skin.reserve(batch->skin_barriers.size());
				post_skin.reserve(batch->skin_barriers.size());
				for (const DynBuild::SkinPosBarrier& sb : batch->skin_barriers)
				{
					push_trans(pre_skin, sb.res, sb.before, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
					push_trans(post_skin, sb.res, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
				}
				if (!pre_skin.empty())
					l->ResourceBarrier(UINT(pre_skin.size()), pre_skin.data());

				l->SetComputeRootSignature(batch->skin_root);
				l->SetPipelineState(batch->skin_pso);
				l->SetComputeRootShaderResourceView(2, batch->bones->GetGPUVirtualAddress());
				for (const DynBuild::SkinDispatch& sd : batch->skin_dispatches)
				{
					const u32 c[6] = { sd.vcount, sd.vb_offset, sd.stride, sd.mode, sd.out_offset, sd.bone_offset };
					l->SetComputeRoot32BitConstants(0, 6, c, 0);
					l->SetComputeRootShaderResourceView(1, sd.vb_va);
					l->SetComputeRootUnorderedAccessView(3, sd.out_va);
					l->Dispatch((sd.vcount + 63) / 64, 1, 1);
				}
				l->ResourceBarrier(UINT(post_skin.size()), post_skin.data());
			}

			if (!batch->wind_tree_dispatches.empty() || (batch->grass_cnt > 0 && batch->wind_grass))
				l->SetDescriptorHeaps(1, &batch->heap);

			if (!batch->wind_tree_dispatches.empty())
			{
				std::vector<D3D12_RESOURCE_BARRIER> pre_w, post_w;
				pre_w.reserve(batch->wind_barriers.size() + 1);
				post_w.reserve(batch->wind_barriers.size() + 1);
				for (const DynBuild::SkinPosBarrier& wb : batch->wind_barriers)
				{
					push_trans(pre_w, wb.res, wb.before, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
					push_trans(post_w, wb.res, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
				}
				if (batch->do_wind_probe)
				{
					D3D12_RESOURCE_BARRIER pb = {};
					pb.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
					pb.Transition = { batch->wind_probe_buf, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
					                  D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST };
					l->ResourceBarrier(1, &pb);
					l->CopyBufferRegion(batch->wind_probe_buf, 0, batch->wind_probe_zero, 0, 8);
					push_trans(pre_w, batch->wind_probe_buf, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
				}
				if (!pre_w.empty())
					l->ResourceBarrier(UINT(pre_w.size()), pre_w.data());

				l->SetComputeRootSignature(batch->wind_root);
				l->SetPipelineState(batch->wind_tree_pso);
				if (batch->wind_probe_buf)
					l->SetComputeRootUnorderedAccessView(4, batch->wind_probe_buf->GetGPUVirtualAddress());

				float wc[36] = {};
				memcpy(wc + 0, &batch->wind_params, 16);
				memcpy(wc + 4, &batch->wsetup_trees, 16);
				memcpy(wc + 8, &batch->wsetup_grass, 16);
				memcpy(wc + 12, &batch->wind_anim, 16);
				u32* wcu = reinterpret_cast<u32*>(wc);
				wcu[34] = batch->waves_srv_idx;

				for (const DynBuild::WindTreeDispatch& wd : batch->wind_tree_dispatches)
				{
					const Fmatrix& m = wd.xform;
					wc[16] = m._11; wc[17] = m._21; wc[18] = m._31; wc[19] = m._41;
					wc[20] = m._12; wc[21] = m._22; wc[22] = m._32; wc[23] = m._42;
					wc[24] = m._13; wc[25] = m._23; wc[26] = m._33; wc[27] = m._43;
					wcu[28] = wd.vcount;
					wcu[29] = wd.vb_offset;
					wcu[30] = wd.stride;
					wcu[31] = wd.pos_offset;
					wcu[32] = wd.uv_offset;
					wcu[33] = wd.mode;
					wcu[35] = wd.uv_short;
					l->SetComputeRoot32BitConstants(0, 36, wc, 0);
					l->SetComputeRootShaderResourceView(1, wd.vb_va);
					l->SetComputeRootUnorderedAccessView(3, wd.out_va);
					l->Dispatch((wd.vcount + 63) / 64, 1, 1);
				}

				if (batch->do_wind_probe)
					push_trans(post_w, batch->wind_probe_buf, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
				l->ResourceBarrier(UINT(post_w.size()), post_w.data());
				if (batch->do_wind_probe)
				{
					l->CopyBufferRegion(batch->wind_probe_rb, 0, batch->wind_probe_buf, 0, 8);
					D3D12_RESOURCE_BARRIER pb = {};
					pb.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
					pb.Transition = { batch->wind_probe_buf, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
					                  D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COMMON };
					l->ResourceBarrier(1, &pb);
				}
			}

			if (batch->grass_cnt > 0 && batch->wind_grass)
			{
				l->SetComputeRootSignature(batch->wind_root);
				l->SetPipelineState(batch->wind_grass_pso);
				float gc[36] = {};
				memcpy(gc + 0, &batch->wind_params, 16);
				memcpy(gc + 4, &batch->wsetup_trees, 16);
				memcpy(gc + 8, &batch->wsetup_grass, 16);
				memcpy(gc + 12, &batch->wind_anim, 16);
				u32* gcu = reinterpret_cast<u32*>(gc);
				gcu[28] = batch->grass_cnt;
				gcu[29] = u32(batch->base_dyn_bytes);
				gcu[34] = batch->waves_srv_idx;
				l->SetComputeRoot32BitConstants(0, 36, gc, 0);
				l->SetComputeRootShaderResourceView(1, batch->grass_base_buf->GetGPUVirtualAddress());
				l->SetComputeRootShaderResourceView(2, batch->grass_heights_buf->GetGPUVirtualAddress());
				l->SetComputeRootUnorderedAccessView(3, batch->tlas_instances->GetGPUVirtualAddress());
				l->Dispatch((batch->grass_cnt + 63) / 64, 1, 1);

				D3D12_RESOURCE_BARRIER gb = {};
				gb.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
				gb.Transition = { batch->tlas_instances, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
				                  D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE };
				l->ResourceBarrier(1, &gb);
			}

			D3D12_RESOURCE_BARRIER scratch_barrier = {};
			scratch_barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
			scratch_barrier.UAV.pResource = batch->scratch;
			std::vector<D3D12_RESOURCE_BARRIER> blas_barriers;
			blas_barriers.reserve(batch->new_blas.size() + batch->skin_blas.size() + batch->wind_blas.size());
			for (const DynBuild::NewBlas& nb : batch->new_blas)
			{
				D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC d = {};
				d.Inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
				d.Inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
				d.Inputs.NumDescs = 1;
				d.Inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
				d.Inputs.pGeometryDescs = &nb.geom;
				d.DestAccelerationStructureData = nb.result->GetGPUVirtualAddress();
				d.ScratchAccelerationStructureData = batch->scratch->GetGPUVirtualAddress();
				l->BuildRaytracingAccelerationStructure(&d, 0, nullptr);
				l->ResourceBarrier(1, &scratch_barrier);
				D3D12_RESOURCE_BARRIER bb = {};
				bb.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
				bb.UAV.pResource = nb.result;
				blas_barriers.push_back(bb);
			}
			// skin and wind BLAS ops packed side by side in the scratch: they overlap on the GPU, one barrier at the end
			u64 scratch_off = 0;
			const D3D12_GPU_VIRTUAL_ADDRESS scratch_base = batch->scratch->GetGPUVirtualAddress();
			auto scratch_at = [&](u64 bytes) -> D3D12_GPU_VIRTUAL_ADDRESS {
				const u64 need = (bytes + 255) & ~u64(255);
				if (scratch_off + need > batch->scratch_cap)
				{
					l->ResourceBarrier(1, &scratch_barrier);
					scratch_off = 0;
				}
				const D3D12_GPU_VIRTUAL_ADDRESS va = scratch_base + scratch_off;
				scratch_off += need;
				return va;
			};
			for (const DynBuild::SkinBlasOp& sb : batch->skin_blas)
			{
				D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC d = {};
				d.Inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
				d.Inputs.Flags = kSkinBlasFlags | (sb.is_update ? D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PERFORM_UPDATE
				                                                : D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_NONE);
				d.Inputs.NumDescs = UINT(sb.geoms.size());
				d.Inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
				d.Inputs.pGeometryDescs = sb.geoms.data();
				d.SourceAccelerationStructureData = sb.is_update ? sb.blas->GetGPUVirtualAddress() : 0;
				d.DestAccelerationStructureData = sb.blas->GetGPUVirtualAddress();
				d.ScratchAccelerationStructureData = scratch_at(sb.scratch);
				l->BuildRaytracingAccelerationStructure(&d, 0, nullptr);
				D3D12_RESOURCE_BARRIER bb = {};
				bb.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
				bb.UAV.pResource = sb.blas;
				blas_barriers.push_back(bb);
			}
			if (!batch->wind_blas.empty())
			{
				for (const DynBuild::WindBlasOp& wb : batch->wind_blas)
				{
					D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC d = {};
					d.Inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
					d.Inputs.Flags = (wb.updatable ? kWindBlasFlags : D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE) | (wb.is_update ? D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PERFORM_UPDATE
					                                                : D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_NONE);
					d.Inputs.NumDescs = 1;
					d.Inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
					d.Inputs.pGeometryDescs = &wb.geom;
					d.SourceAccelerationStructureData = wb.is_update ? wb.blas->GetGPUVirtualAddress() : 0;
					d.DestAccelerationStructureData = wb.blas->GetGPUVirtualAddress();
					d.ScratchAccelerationStructureData = scratch_at(wb.is_update ? wb.update_scratch : wb.build_scratch);
					l->BuildRaytracingAccelerationStructure(&d, 0, nullptr);
					D3D12_RESOURCE_BARRIER bb = {};
					bb.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
					bb.UAV.pResource = wb.blas;
					blas_barriers.push_back(bb);
				}
			}
			if (!batch->skin_blas.empty() || !batch->wind_blas.empty())
				blas_barriers.push_back(scratch_barrier); // the TLAS build below reuses the scratch from offset 0
			if (!blas_barriers.empty())
				l->ResourceBarrier(UINT(blas_barriers.size()), blas_barriers.data());

			D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC t = {};
			t.Inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
			t.Inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
			t.Inputs.NumDescs = batch->instance_count;
			t.Inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
			t.Inputs.InstanceDescs = batch->tlas_instances->GetGPUVirtualAddress();
			t.DestAccelerationStructureData = batch->tlas->GetGPUVirtualAddress();
			t.ScratchAccelerationStructureData = batch->scratch->GetGPUVirtualAddress();
			l->BuildRaytracingAccelerationStructure(&t, 0, nullptr);
			D3D12_RESOURCE_BARRIER tb = {};
			tb.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
			tb.UAV.pResource = batch->tlas;
			l->ResourceBarrier(1, &tb);
			l->Release();
		});
		RCache.OnFrameEnd();

		s_dyn_stats.instances = dyn_cnt;
		s_dyn_stats.rigid_instances = n_dyn_rigid;
		s_dyn_stats.cached_blas = u32(s_scene.dyn_cache.size());
		s_dyn_stats.new_blas = u32(batch->new_blas.size());
		s_dyn_stats.skin_objects = n_skin_objs;
		s_dyn_stats.skin_meshes = n_skin_meshes;
		s_dyn_stats.hud_instances = n_hud_inst;
		s_hud_tlas_frame = n_hud_inst ? Device.dwFrame : u32(-1);
		s_dyn_stats.skin_builds = n_skin_builds;
		s_dyn_stats.skin_refits = n_skin_refits;
		s_dyn_stats.wind_trees = n_wind_trees;
		s_dyn_stats.wind_builds = n_wind_builds;
		s_dyn_stats.wind_refits = n_wind_refits;
		s_dyn_stats.wind_grass = wind_grass_ok ? grass_cnt : 0;
		s_dyn_stats.grass_instances = grass_cnt;
		s_dyn_stats.skipped_skinned = n_skinned;
		s_dyn_stats.skipped_badfmt = n_badfmt;
		s_dyn_stats.dyn_nomat = n_dyn_nomat;
		s_dyn_stats.dyn_geoms = u32(s_dyn_geoms.size());
		s_dyn_stats.cpu_ms = timer.GetElapsed_sec() * 1000.f;
		if ((ps_rtx_dyn || ps_rtx_skin || ps_rtx_grass || wind_wanted) && Device.dwTimeGlobal >= s_dyn_stats.next_log_ms)
		{
			s_dyn_stats.next_log_ms = Device.dwTimeGlobal + 5000;
			log_dyn_stats();
		}
	}

	//---------------------------------------------------------------------------------------------------------------
	// Local lights: shadow rays for the spot and point lights that cast shadows, in place of their shadow maps.
	// Every shadowed light (a spot, or each omnipart face of a point light) gets one compute pass right before its
	// accumulation draw, over the screen rectangle of its volume only, into one shared mask ($user$rtx_light, R8); the
	// patched accum_base.ps reads it where it read the shadow map. Memory is constant and the cost follows the lit
	// screen area, not the number of lights.

	const u32 kLightBufEntries = 1024; // light descriptions in flight (a pass each, a few frames)
	const char* kLightMaskName = "$user$rtx_light";

	struct LightInfo // matches rt_light_shadow.hlsl
	{
		float pos[3];
		float range;
		float dir[3];
		float cos_half; // below -0.5: the whole sphere
		float radius;   // size of the light for soft shadows (m)
		float exclude;  // distance around the light center excluded from shadow hits (m)
		float pad[2];
	};
	static_assert(sizeof(LightInfo) == 48, "LightInfo size must match rt_light_shadow.hlsl");

	ID3D12PipelineState* s_lights_pso = nullptr; // rt_light_shadow.hlsl
	bool s_lights_failed = false;
	ID3D12PipelineState* s_lsurf_pso = nullptr; // rt_light_surface.hlsl
	bool s_lsurf_failed = false;
	// The primary ray's hit distance of every pixel in the lights' rectangles (R32F): taken once for all the passes of a call
	ID3DTexture2D* s_lsurf = nullptr;
	D3D12_CPU_DESCRIPTOR_HANDLE s_lsurf_cpu = {};
	D3D12_GPU_DESCRIPTOR_HANDLE s_lsurf_gpu = {};
	bool s_lsurf_allocated = false;
	StaticView s_lsurf_srv = {};
	bool s_lsurf_srv_alloc = false;
	ID3DTexture2D* s_lights_mask = nullptr;
	ref_texture s_lights_tex;
	D3D12_CPU_DESCRIPTOR_HANDLE s_lights_cpu = {};
	D3D12_GPU_DESCRIPTOR_HANDLE s_lights_gpu = {};
	bool s_lights_allocated = false;
	u32 s_lights_w = 0, s_lights_h = 0;
	ID3D12Resource* s_lights_buf = nullptr; // upload, mapped for its whole life
	LightInfo* s_lights_buf_ptr = nullptr;
	StaticView s_lights_buf_srv = {};
	bool s_lights_buf_view = false;
	u32 s_lights_buf_idx = 0;
	u32 s_lights_frame_idx = 0;

	// What the passes of this frame share, set by light_shadows
	struct LightFrame
	{
		u32 frame = u32(-1);
		dx12::Resource* pos = nullptr;
		std::vector<Read> reads;
		D3D12_GPU_VIRTUAL_ADDRESS env_cb = 0;
		D3D12_GPU_VIRTUAL_ADDRESS geoms = 0;
		bool reads_done = false;
	};
	LightFrame s_lframe;

	struct LightGroup
	{
		light* key; // parent POINT light for OMNIPART faces, or the SPOT light itself
		LightInfo info;
		int x0, y0, x1, y1; // union screen rectangle across visible faces in this call
		bool rect_ok;
		int slot;   // history slot for soft shadows (-1: hard)
		bool reset; // history starts anew
		bool moving;
		bool traced_in_call; // soft: raw + temporal already filled s_lhist[cur] for this group in this call
	};
	struct LightRef
	{
		light* L;
		u32 group; // index into s_light_groups
		bool skip_smap;
		bool rect_ok;
	};
	std::vector<LightGroup> s_light_groups;
	std::vector<LightRef> s_light_call; // this call's shadowed lights that are ray traced
	u32 s_light_call_frame = u32(-1);
	bool s_lsurf_ready = false; // this call's primary hit distances are in s_lsurf
	u32 s_lsurf_frame = u32(-1); // the frame and the rectangle of pixels the primary ray pass has done
	int s_lsurf_rect[4] = {};
	int s_lsurf_call_rect[4] = {}; // union rectangle of this call's lights (for lights_surface_pass)
	light* s_light_mask_owner = nullptr; // the light the mask holds now
	light* s_light_mask_key = nullptr;   // the group key (parent point light or spot) in the mask now
	u32 s_light_mask_frame = u32(-1);

	struct LightDump
	{
		u32 type;
		float range, cone, dist;
		bool hud, vol;
		u32 faces;
	};
	struct LightStats
	{
		u32 shadowed = 0;      // shadow-casting lights (a point light counts once)
		u32 passes = 0;        // ray traced passes (a point light: one per face)
		u32 vol_kept = 0;      // traced, but their shadow map is still drawn for the volumetric light
		u32 maps_skipped = 0;  // shadow maps not drawn
		u32 unshadowed_point = 0, unshadowed_spot = 0;
		u32 unshadowed_traced = 0;
		u32 calls = 0;
		u64 pixels = 0;        // screen rectangle pixels of the passes
		u64 pixels_surface = 0; // of the primary ray passes
		u32 soft = 0;          // lights with soft shadows
		u32 hist_changes = 0;  // history slots taken by another light
	};
	LightStats s_lstat_cur, s_lstat_last;
	std::vector<LightDump> s_ldump_cur, s_ldump_last;
	u32 s_lstat_frame = u32(-1);

	void release_lights_mask()
	{
		if (s_lights_tex._get())
			s_lights_tex->surface_set(nullptr);
		s_lights_tex = nullptr;
		safe_release(s_lights_mask);
		safe_release(s_lsurf);
		s_lights_w = s_lights_h = 0;
	}

	bool ensure_lights_mask(u32 w, u32 h)
	{
		if (s_lights_mask && s_lights_w == w && s_lights_h == h)
			return true;
		if (s_lights_mask)
			HW.pDevice->WaitIdle();
		release_lights_mask();
		if (!s_lights_allocated)
		{
			if (!HW.pContext->AllocStaticDescriptor(&s_lights_cpu, &s_lights_gpu))
				return false;
			s_lights_allocated = true;
		}
		D3D11_TEXTURE2D_DESC d = {};
		d.Width = w;
		d.Height = h;
		d.MipLevels = d.ArraySize = 1;
		d.Format = DXGI_FORMAT_R8_UNORM;
		d.SampleDesc.Count = 1;
		d.Usage = D3D11_USAGE_DEFAULT;
		d.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
		if (FAILED(HW.pDevice->CreateTexture2D(&d, nullptr, &s_lights_mask)))
		{
			Msg("! RTX: local lights mask %ux%u failed", w, h);
			return false;
		}
		D3D12_UNORDERED_ACCESS_VIEW_DESC u = {};
		u.Format = DXGI_FORMAT_R8_UNORM;
		u.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
		HW.pDevice->Native()->CreateUnorderedAccessView(s_lights_mask->Native(), nullptr, &u, s_lights_cpu);
		// the primary ray's hit distance
		if (!s_lsurf_allocated)
		{
			if (!HW.pContext->AllocStaticDescriptor(&s_lsurf_cpu, &s_lsurf_gpu))
				return false;
			s_lsurf_allocated = true;
		}
		if (!s_lsurf_srv_alloc)
		{
			if (!alloc_view(s_lsurf_srv))
				return false;
			s_lsurf_srv_alloc = true;
		}
		d.Format = DXGI_FORMAT_R32_FLOAT;
		if (FAILED(HW.pDevice->CreateTexture2D(&d, nullptr, &s_lsurf)))
		{
			Msg("! RTX: local lights surface %ux%u failed", w, h);
			safe_release(s_lights_mask);
			return false;
		}
		u.Format = DXGI_FORMAT_R32_FLOAT;
		HW.pDevice->Native()->CreateUnorderedAccessView(s_lsurf->Native(), nullptr, &u, s_lsurf_cpu);
		D3D12_SHADER_RESOURCE_VIEW_DESC sv = {};
		sv.Format = DXGI_FORMAT_R32_FLOAT;
		sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
		sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
		sv.Texture2D.MipLevels = 1;
		HW.pDevice->Native()->CreateShaderResourceView(s_lsurf->Native(), &sv, s_lsurf_srv.cpu);
		s_lights_tex = DEV->_CreateTexture(kLightMaskName);
		s_lights_tex->surface_set(s_lights_mask);
		s_lights_w = w;
		s_lights_h = h;
		return true;
	}

	bool ensure_lights_buf()
	{
		if (s_lights_buf && s_lights_buf_view)
			return true;
		if (!s_lights_buf)
		{
			s_lights_buf = create_buffer(sizeof(LightInfo) * kLightBufEntries, D3D12_HEAP_TYPE_UPLOAD,
			                             D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ);
			if (!s_lights_buf)
				return false;
			void* p = nullptr;
			if (FAILED(s_lights_buf->Map(0, nullptr, &p)))
			{
				safe_release(s_lights_buf);
				return false;
			}
			s_lights_buf_ptr = static_cast<LightInfo*>(p);
		}
		if (!s_lights_buf_view)
		{
			if (!alloc_view(s_lights_buf_srv))
				return false;
			struct_buffer_view(s_lights_buf, kLightBufEntries, sizeof(LightInfo), s_lights_buf_srv.cpu);
			s_lights_buf_view = true;
		}
		return true;
	}

	void release_lights()
	{
		release_lights_mask();
		if (s_lights_buf)
			s_lights_buf->Unmap(0, nullptr);
		s_lights_buf_ptr = nullptr;
		safe_release(s_lights_buf);
		if (HW.pContext)
		{
			if (s_lights_buf_view)
				HW.pContext->FreeStaticDescriptor(s_lights_buf_srv.cpu);
			if (s_lights_allocated)
				HW.pContext->FreeStaticDescriptor(s_lights_cpu);
			if (s_lsurf_allocated)
				HW.pContext->FreeStaticDescriptor(s_lsurf_cpu);
			if (s_lsurf_srv_alloc)
				HW.pContext->FreeStaticDescriptor(s_lsurf_srv.cpu);
		}
		s_lsurf_allocated = false;
		s_lsurf_srv_alloc = false;
		s_lights_buf_view = false;
		s_lights_buf_srv = {};
		s_lights_allocated = false;
		s_lframe = LightFrame();
	}

	void reset_hist_slots();

	void reset_light_slots()
	{
		reset_hist_slots();
		s_light_groups.clear();
		s_light_call.clear();
		s_light_call_frame = u32(-1);
		s_light_mask_owner = nullptr;
		s_light_mask_key = nullptr;
	}

	const LightRef* find_light_ref(light* L)
	{
		if (!L || s_light_call_frame != Device.dwFrame)
			return nullptr;
		for (const LightRef& r : s_light_call)
			if (r.L == L)
				return &r;
		return nullptr;
	}

	// The screen rectangle (pixels, inclusive) a light's volume can cover (a cone of cos_half around dir, cut by its range, or
	// a sphere); false when it covers none. Points behind the near plane: the whole screen
	bool light_screen_rect(const LightInfo& li, u32 w, u32 h, int& x0, int& y0, int& x1, int& y1)
	{
		x0 = 0;
		y0 = 0;
		x1 = int(w) - 1;
		y1 = int(h) - 1;
		const Fmatrix& M = Device.mFullTransform;
		const float R = li.range;
		Fvector pts[16];
		u32 n = 0;
		const Fvector apex = { li.pos[0], li.pos[1], li.pos[2] };
		if (li.cos_half > -0.5f)
		{
			const Fvector d = { li.dir[0], li.dir[1], li.dir[2] };
			Fvector u, v;
			if (fabsf(d.y) < 0.99f)
				u.crossproduct(Fvector().set(0.f, 1.f, 0.f), d);
			else
				u.crossproduct(Fvector().set(1.f, 0.f, 0.f), d);
			u.normalize();
			v.crossproduct(d, u);
			const float cphi = li.cos_half, sphi = sqrtf(_max(0.f, 1.f - cphi * cphi));
			pts[n++] = apex;
			pts[n++].mad(apex, d, R * 1.02f); // the tip of the cap
			for (int k = 0; k < 12; ++k)
			{
				const float t = float(k) * (6.2831853f / 12.f);
				Fvector p;
				p.mad(apex, d, R * cphi);
				p.mad(u, cosf(t) * R * sphi * 1.08f);
				p.mad(v, sinf(t) * R * sphi * 1.08f);
				pts[n++] = p;
			}
			if (cphi < 0.f)
				return true; // wider than a half space: the whole screen
		}
		else
		{
			// a sphere: the 8 corners of its box
			for (int k = 0; k < 8; ++k)
			{
				pts[n++].set(apex.x + ((k & 1) ? R : -R), apex.y + ((k & 2) ? R : -R), apex.z + ((k & 4) ? R : -R));
			}
		}
		float nx0 = 1e9f, nx1 = -1e9f, ny0 = 1e9f, ny1 = -1e9f;
		for (u32 i = 0; i < n; ++i)
		{
			const Fvector& p = pts[i];
			const float cw = p.x * M._14 + p.y * M._24 + p.z * M._34 + M._44;
			if (cw < 0.3f)
				return true;
			const float cx = (p.x * M._11 + p.y * M._21 + p.z * M._31 + M._41) / cw;
			const float cy = (p.x * M._12 + p.y * M._22 + p.z * M._32 + M._42) / cw;
			nx0 = _min(nx0, cx);
			nx1 = _max(nx1, cx);
			ny0 = _min(ny0, cy);
			ny1 = _max(ny1, cy);
		}
		const float margin = 6.f;
		const int rx0 = iFloor((nx0 * 0.5f + 0.5f) * float(w) - margin), rx1 = iCeil((nx1 * 0.5f + 0.5f) * float(w) + margin);
		const int ry0 = iFloor((0.5f - ny1 * 0.5f) * float(h) - margin), ry1 = iCeil((0.5f - ny0 * 0.5f) * float(h) + margin);
		x0 = _max(rx0, 0);
		y0 = _max(ry0, 0);
		x1 = _min(rx1, int(w) - 1);
		y1 = _min(ry1, int(h) - 1);
		return x0 <= x1 && y0 <= y1;
	}

	// Every "shadow( PS )" call of an accum shader becomes the replacement; returns how many
	u32 replace_shadow_calls(const xr_string& text, const char* replacement, xr_string& out)
	{
		auto ident = [](char ch) { return isalnum(u8(ch)) || ch == '_'; };
		out.clear();
		out.reserve(text.size() + 512);
		u32 count = 0;
		size_t i = 0;
		while (i < text.size())
		{
			const size_t hit = text.find("shadow", i);
			if (hit == xr_string::npos)
			{
				out.append(text, i, xr_string::npos);
				break;
			}
			size_t j = hit + 6;
			const bool word = (hit == 0 || !ident(text[hit - 1])) && (j >= text.size() || !ident(text[j]));
			while (j < text.size() && (text[j] == ' ' || text[j] == '\t'))
				++j;
			bool call = word && j < text.size() && text[j] == '(';
			size_t k = j + 1;
			while (call && k < text.size() && (text[k] == ' ' || text[k] == '\t'))
				++k;
			call = call && !text.compare(k, 2, "PS");
			size_t m = k + 2;
			while (call && m < text.size() && (text[m] == ' ' || text[m] == '\t'))
				++m;
			call = call && m < text.size() && text[m] == ')';
			if (!call)
			{
				out.append(text, i, hit + 6 - i);
				i = hit + 6;
				continue;
			}
			out.append(text, i, hit - i);
			out += replacement;
			i = m + 1;
			++count;
		}
		return count;
	}

	//---------------------------------------------------------------------------------------------------------------
	// Soft shadows of local lights: the most important lights (rt_lights_hist, nearest and largest on screen, the
	// player's own first) get a history slot: a stochastic ray to a point on the light's disc (rt_light_radius, by type),
	// temporal accumulation in the slot, a penumbra-aware spatial filter into the shared mask. The others keep hard
	// shadows. A slot stays with its light between frames; the history of a slot starts anew when its light changes.

	const u32 kMaxHistSlots = 8;
	ID3D12PipelineState* s_ltemp_pso = nullptr; // rt_light_temporal.hlsl
	bool s_ltemp_failed = false;
	ID3D12PipelineState* s_lspat_pso = nullptr; // rt_light_spatial.hlsl
	bool s_lspat_failed = false;
	ID3DTexture2D* s_lraw = nullptr; // R16G16F, the raw (shadow, penumbra radius) of the pass that runs
	StaticView s_lraw_uav = {}, s_lraw_srv = {};
	bool s_lraw_views = false;
	ID3DTexture2D* s_lhist[2] = {}; // RGBA16F grids of history slots, ping-pong
	D3D12_CPU_DESCRIPTOR_HANDLE s_lhist_uav_cpu[2] = {};
	D3D12_GPU_DESCRIPTOR_HANDLE s_lhist_uav_gpu[2] = {};
	StaticView s_lhist_srv[2] = {};
	bool s_lhist_views = false;
	u32 s_lhist_w = 0, s_lhist_h = 0, s_lhist_rows = 0;
	u32 s_lh_idx = 0; // the history texture written this frame

	struct HistSlot
	{
		light* owner = nullptr;
		u32 frame = 0; // the last frame it was traced for
		float pos[3] = {};
		float dir[3] = {};
		bool moving = false;
	};
	HistSlot s_hist_slots[kMaxHistSlots];
	bool s_lh_force_reset = true; // level change, shader reload, new textures: every history starts anew
	bool s_lh_reset_all = true;   // this frame
	u32 s_lh_roll_frame = 0;
	Fmatrix s_lh_cur_vp = Fidentity, s_lh_prev_vp = Fidentity;
	Fvector s_lh_cur_pos = { 0.f, 0.f, 0.f }, s_lh_prev_pos = { 0.f, 0.f, 0.f };
	Fvector s_lh_cur_dir = { 0.f, 0.f, 1.f }, s_lh_prev_dir = { 0.f, 0.f, 1.f };
	u32 s_lstat_hist_changes_total = 0, s_lstat_hist_resets_total = 0;

	void reset_hist_slots()
	{
		s_lh_force_reset = true;
		for (HistSlot& h : s_hist_slots)
			h = HistSlot();
	}

	u32 hist_rows(int n)
	{
		return n <= 2 ? 1u : (n <= 4 ? 2u : 4u);
	}

	void release_lights_soft()
	{
		safe_release(s_lraw);
		safe_release(s_lhist[0]);
		safe_release(s_lhist[1]);
		s_lhist_w = s_lhist_h = s_lhist_rows = 0;
		s_lh_force_reset = true;
		for (HistSlot& h : s_hist_slots)
			h = HistSlot();
	}

	bool ensure_lights_soft(u32 w, u32 h, u32 rows)
	{
		if (s_lraw && s_lhist[0] && s_lhist[1] && s_lhist_w == w && s_lhist_h == h && s_lhist_rows == rows)
			return true;
		if (s_lraw || s_lhist[0] || s_lhist[1])
			HW.pDevice->WaitIdle();
		release_lights_soft();
		if (!s_lraw_views)
		{
			if (!alloc_view(s_lraw_uav) || !alloc_view(s_lraw_srv))
				return false;
			s_lraw_views = true;
		}
		if (!s_lhist_views)
		{
			for (int i = 0; i < 2; i++)
				if (!HW.pContext->AllocStaticDescriptor(&s_lhist_uav_cpu[i], &s_lhist_uav_gpu[i]) || !alloc_view(s_lhist_srv[i]))
					return false;
			s_lhist_views = true;
		}
		ID3D12Device* dev = HW.pDevice->Native();
		D3D11_TEXTURE2D_DESC dr = {};
		dr.Width = w;
		dr.Height = h;
		dr.MipLevels = dr.ArraySize = 1;
		dr.Format = DXGI_FORMAT_R16G16_FLOAT;
		dr.SampleDesc.Count = 1;
		dr.Usage = D3D11_USAGE_DEFAULT;
		dr.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
		if (FAILED(HW.pDevice->CreateTexture2D(&dr, nullptr, &s_lraw)))
		{
			Msg("! RTX: local lights raw %ux%u failed", w, h);
			return false;
		}
		D3D12_UNORDERED_ACCESS_VIEW_DESC u = {};
		u.Format = DXGI_FORMAT_R16G16_FLOAT;
		u.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
		dev->CreateUnorderedAccessView(s_lraw->Native(), nullptr, &u, s_lraw_uav.cpu);
		D3D12_SHADER_RESOURCE_VIEW_DESC sv = {};
		sv.Format = DXGI_FORMAT_R16G16_FLOAT;
		sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
		sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
		sv.Texture2D.MipLevels = 1;
		dev->CreateShaderResourceView(s_lraw->Native(), &sv, s_lraw_srv.cpu);

		D3D11_TEXTURE2D_DESC dh = dr;
		dh.Width = w * 2;
		dh.Height = h * rows;
		dh.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
		u.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
		sv.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
		for (int i = 0; i < 2; i++)
		{
			if (FAILED(HW.pDevice->CreateTexture2D(&dh, nullptr, &s_lhist[i])))
			{
				Msg("! RTX: local lights history %ux%u failed", dh.Width, dh.Height);
				release_lights_soft();
				return false;
			}
			dev->CreateUnorderedAccessView(s_lhist[i]->Native(), nullptr, &u, s_lhist_uav_cpu[i]);
			dev->CreateShaderResourceView(s_lhist[i]->Native(), &sv, s_lhist_srv[i].cpu);
		}
		s_lhist_w = w;
		s_lhist_h = h;
		s_lhist_rows = rows;
		Msg("* RTX: local lights soft shadows: %u history slots, %.1f MB", rows * 2, (double(dh.Width) * dh.Height * 8 * 2 + double(w) * h * 4) / 1048576.0);
		return true;
	}

	void release_lights_soft_views()
	{
		release_lights_soft();
		if (HW.pContext)
		{
			if (s_lraw_views)
			{
				HW.pContext->FreeStaticDescriptor(s_lraw_uav.cpu);
				HW.pContext->FreeStaticDescriptor(s_lraw_srv.cpu);
			}
			if (s_lhist_views)
				for (int i = 0; i < 2; i++)
				{
					HW.pContext->FreeStaticDescriptor(s_lhist_uav_cpu[i]);
					HW.pContext->FreeStaticDescriptor(s_lhist_srv[i].cpu);
				}
		}
		s_lraw_views = false;
		s_lhist_views = false;
	}
}

bool sun_active()
{
	return s_sun_active;
}

bool sun_sigma_active()
{
	return s_sun_active && s_sun_sigma_used;
}

// RTX: the HUD graph of this frame (hands, weapon, attachments), taken as it's drawn: the graph is cleared then

// RTX: kMaskHud for the shadow passes when this frame's TLAS has the HUD models (the shaders trace it only from
// HUD pixels, every other ray drops the bit), and the HUD's clip-space scale against the world projection (the HUD
// shares the world view, its own FOV): NDC * scale is the world-projection NDC of the same view ray
static u32 hud_shadow_mask()
{
	return (ps_rtx_hud_shadows && s_hud_tlas_frame == Device.dwFrame) ? kMaskHud : 0u;
}
static float hud_clip_scale_x() { return Device.mProject._11 / Device.mProjectHud._11; }
static float hud_clip_scale_y() { return Device.mProject._22 / Device.mProjectHud._22; }

void hud_begin()
{
	if (Device.m_SecondViewport.IsSVPFrame())
		return;
	s_hud_items.clear();
	s_hud_frame = Device.dwFrame;
}

void hud_add(dxRender_Visual* V, const Fmatrix* xform)
{
	if (Device.m_SecondViewport.IsSVPFrame() || !V || !xform || s_hud_frame != Device.dwFrame)
		return;
	s_hud_items.push_back({ V, *xform });
}

static void mat_check_settings();

void scene_update(CRenderTarget* t)
{
	mat_check_settings();
	// the same call the first RT pass of the frame would make (update_frame_scene runs once per frame), moved
	// to the start so its cost is a scope of its own instead of sticking to whichever pass came first
	if (!t || !ps_rtx_enable || Device.m_SecondViewport.IsSVPFrame() || !s_scene.ready || !s_scene.tlas || !check_device())
		return;
	update_frame_scene();
}

void prepare_lights()
{
	if (!ps_rtx_enable || Device.m_SecondViewport.IsSVPFrame() || !s_scene.ready || !s_scene.tlas || !check_device())
		return;
	if (!ps_rtx_lights_grid && !ps_rtx_gi_lights && !ps_rtx_fog_lights)
		return;
	if (!ensure_gi_lights_buf())
		return;
	if (s_env_last_frame != Device.dwFrame)
	{
		s_env_last_frame = Device.dwFrame;
		s_env_ring_slot = (s_env_ring_slot + 1) % Scene::kRing;
	}
	const UINT slot = s_env_ring_slot;
	if (s_gi_lights_frame != Device.dwFrame)
	{
		s_gi_lights_frame = Device.dwFrame;
		s_gi_lights_n = gather_gi_lights(s_gi_lights_ptr + slot * kLightsMax, slot);
	}
	s_lg_built_frame = u32(-1);
	if (!ps_rtx_lights_grid || s_gi_lights_n == 0u || !s_scene.geom_base_buf)
		return;
	if (!ensure_light_grid() ||
	    !create_pipeline(L"rt_light_grid_count.hlsl", s_lg_count_pso, s_lg_count_failed) ||
	    !create_pipeline(L"rt_light_grid_scan.hlsl", s_lg_scan_pso, s_lg_scan_failed) ||
	    !create_pipeline(L"rt_light_grid_fill.hlsl", s_lg_fill_pso, s_lg_fill_failed))
		return;
	const Fvector& cam = Device.vCameraPosition;
	const float half_xz = kLightGridCell * float(kLightGridDims[0]) * 0.5f;
	const float half_y = kLightGridCell * float(kLightGridDims[1]) * 0.5f;
	s_lg_origin[0] = floorf((cam.x - half_xz) / kLightGridCell) * kLightGridCell;
	s_lg_origin[1] = floorf((cam.y - half_y) / kLightGridCell) * kLightGridCell;
	s_lg_origin[2] = floorf((cam.z - half_xz) / kLightGridCell) * kLightGridCell;

	std::array<float, kConstants> c = {};
	u32* cu = reinterpret_cast<u32*>(c.data());
	cu[0] = 0u;
	cu[1] = s_lg_counts.uav.index;
	cu[2] = s_lg_offsets.uav.index;
	cu[3] = s_lg_group_sums.uav.index;
	cu[4] = s_lg_indices.uav.index;
	cu[5] = kLightGridMaxIndices;
	cu[6] = s_gi_lights_srv.index;
	cu[7] = slot * kLightsMax;
	cu[8] = s_gi_lights_n;
	c[12] = s_lg_origin[0];
	c[13] = s_lg_origin[1];
	c[14] = s_lg_origin[2];
	c[15] = kLightGridCell;

	ID3D12DescriptorHeap* heap = HW.pContext->ShaderVisibleHeap();
	ID3D12RootSignature* root = s_root;
	ID3D12PipelineState* pso_count = s_lg_count_pso;
	ID3D12PipelineState* pso_scan = s_lg_scan_pso;
	ID3D12PipelineState* pso_fill = s_lg_fill_pso;
	const D3D12_GPU_VIRTUAL_ADDRESS tlas_va = s_scene.tlas->GetGPUVirtualAddress();
	const D3D12_GPU_VIRTUAL_ADDRESS geom_va = s_scene.geom_base_buf->GetGPUVirtualAddress();
	const D3D12_GPU_VIRTUAL_ADDRESS lights_va = s_gi_lights_buf->GetGPUVirtualAddress();
	dx12::Resource* r_counts = s_lg_counts.buf;
	dx12::Resource* r_offsets = s_lg_offsets.buf;
	dx12::Resource* r_sums = s_lg_group_sums.buf;
	dx12::Resource* r_indices = s_lg_indices.buf;
	const u32 n_groups = (kLightGridCells + 255u) / 256u;

	RCache.OnFrameEnd();
	HW.pContext->ExecuteNative([=](dx12::Context::NativeRecorder& r) {
		r.Transition(r_counts, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		r.Transition(r_offsets, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		r.Transition(r_sums, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		r.Transition(r_indices, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		auto* l = r.List();
		l->SetDescriptorHeaps(1, &heap);
		l->SetComputeRootSignature(root);
		l->SetComputeRootShaderResourceView(1, tlas_va);
		l->SetComputeRootShaderResourceView(4, geom_va);
		l->SetComputeRootConstantBufferView(5, lights_va);

		D3D12_RESOURCE_BARRIER ub = {};
		ub.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
		ub.UAV.pResource = nullptr;

		std::array<float, kConstants> cp = c;
		u32* cpu = reinterpret_cast<u32*>(cp.data());

		l->SetPipelineState(pso_count);
		l->SetComputeRoot32BitConstants(0, kConstants, cp.data(), 0);
		l->Dispatch(n_groups, 1, 1);
		l->ResourceBarrier(1, &ub);

		l->SetPipelineState(pso_scan);
		cpu[0] = 0u;
		l->SetComputeRoot32BitConstants(0, kConstants, cp.data(), 0);
		l->Dispatch(n_groups, 1, 1);
		l->ResourceBarrier(1, &ub);

		cpu[0] = 1u;
		l->SetComputeRoot32BitConstants(0, kConstants, cp.data(), 0);
		l->Dispatch(1, 1, 1);
		l->ResourceBarrier(1, &ub);

		cpu[0] = 2u;
		l->SetComputeRoot32BitConstants(0, kConstants, cp.data(), 0);
		l->Dispatch(n_groups, 1, 1);
		l->ResourceBarrier(1, &ub);

		l->SetPipelineState(pso_fill);
		cpu[0] = 0u;
		l->SetComputeRoot32BitConstants(0, kConstants, cp.data(), 0);
		l->Dispatch(n_groups, 1, 1);

		const D3D12_RESOURCE_STATES srv_st = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
		r.Transition(r_counts, srv_st);
		r.Transition(r_offsets, srv_st);
		r.Transition(r_indices, srv_st);
	});
	RCache.OnFrameEnd();
	s_lg_built_frame = Device.dwFrame;
}

//---------------------------------------------------------------------------------------------------------------
// RTX: ReSTIR DI direct local lighting (temporal -> spatial -> shade -> bilateral denoise -> accum add)

namespace
{
	StructBuf s_res_tmp, s_res_ping, s_res_hist[2];
	struct RestirTex
	{
		ID3DTexture2D* tex = nullptr;
		StaticView uav = {};
		StaticView srv = {};
		ID3DShaderResourceView* d3d_srv = nullptr;
		bool alloc = false;
	};
	RestirTex s_restir_diff_raw, s_restir_spec_raw, s_restir_diff_h[2], s_restir_spec_h[2], s_restir_z_h[2], s_restir_surf_h[2];
	ref_texture s_restir_diff_ref, s_restir_spec_ref;
	ID3DShaderResourceView* s_restir_out_diff_srv = nullptr;
	ID3DShaderResourceView* s_restir_out_spec_srv = nullptr;
	u32 s_restir_w = 0, s_restir_h = 0, s_restir_iter = 0, s_restir_last_frame = 0, s_restir_active_frame = u32(-1);
	bool s_restir_reset = true, s_restir_prev_paused = false;
	Fmatrix s_restir_prev_vp = Fidentity;
	Fvector s_restir_prev_pos = { 0.f, 0.f, 0.f };
	Fvector s_restir_prev_dir = { 0.f, 0.f, 1.f };
	ID3D12PipelineState *s_restir_temp_pso = nullptr, *s_restir_spat_pso = nullptr, *s_restir_shade_pso = nullptr, *s_restir_denoise_pso = nullptr;
	bool s_restir_temp_fail = false, s_restir_spat_fail = false, s_restir_shade_fail = false, s_restir_denoise_fail = false;
	ID3D12QueryHeap* s_restir_qheap = nullptr;
	ID3D12Resource* s_restir_qread = nullptr;
	u64 s_restir_qfreq = 0;

	ID3DVertexShader* s_ra_vs = nullptr;
	ID3DPixelShader* s_ra_ps = nullptr;
	ID3DRasterizerState* s_ra_rs = nullptr;
	ID3DDepthStencilState* s_ra_ds = nullptr;
	ID3DBlendState* s_ra_bs = nullptr;
	bool s_ra_failed = false;

	bool make_restir_tex(RestirTex& rt, u32 w, u32 h, DXGI_FORMAT fmt, bool need_d3d_srv)
	{
		if (!rt.alloc)
		{
			if (!alloc_view(rt.srv) || !alloc_view(rt.uav))
				return false;
			rt.alloc = true;
		}
		safe_release(rt.d3d_srv);
		safe_release(rt.tex);
		D3D11_TEXTURE2D_DESC d = {};
		d.Width = w; d.Height = h; d.MipLevels = d.ArraySize = 1;
		d.Format = fmt; d.SampleDesc.Count = 1; d.Usage = D3D11_USAGE_DEFAULT;
		d.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
		if (FAILED(HW.pDevice->CreateTexture2D(&d, nullptr, &rt.tex)) || !rt.tex)
			return false;
		if (need_d3d_srv && FAILED(HW.pDevice->CreateShaderResourceView(rt.tex, nullptr, &rt.d3d_srv)))
			return false;
		D3D12_SHADER_RESOURCE_VIEW_DESC sv = {};
		sv.Format = fmt; sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
		sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
		sv.Texture2D.MipLevels = 1;
		HW.pDevice->Native()->CreateShaderResourceView(rt.tex->Native(), &sv, rt.srv.cpu);
		D3D12_UNORDERED_ACCESS_VIEW_DESC uv = {};
		uv.Format = fmt; uv.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
		HW.pDevice->Native()->CreateUnorderedAccessView(rt.tex->Native(), nullptr, &uv, rt.uav.cpu);
		return true;
	}

	void free_restir_tex(RestirTex& rt)
	{
		safe_release(rt.d3d_srv);
		safe_release(rt.tex);
		if (rt.alloc && HW.pContext)
		{
			HW.pContext->FreeStaticDescriptor(rt.srv.cpu);
			HW.pContext->FreeStaticDescriptor(rt.uav.cpu);
		}
		rt.alloc = false;
		rt.srv = rt.uav = {};
	}

	void release_restir()
	{
		release_struct_buf(s_res_tmp);
		release_struct_buf(s_res_ping);
		release_struct_buf(s_res_hist[0]);
		release_struct_buf(s_res_hist[1]);
		free_restir_tex(s_restir_diff_raw);
		free_restir_tex(s_restir_spec_raw);
		for (int i = 0; i < 2; ++i)
		{
			free_restir_tex(s_restir_diff_h[i]);
			free_restir_tex(s_restir_spec_h[i]);
			free_restir_tex(s_restir_z_h[i]);
			free_restir_tex(s_restir_surf_h[i]);
		}
		if (s_restir_diff_ref._get()) s_restir_diff_ref->surface_set(nullptr);
		if (s_restir_spec_ref._get()) s_restir_spec_ref->surface_set(nullptr);
		s_restir_diff_ref = nullptr;
		s_restir_spec_ref = nullptr;
		s_restir_out_diff_srv = s_restir_out_spec_srv = nullptr;
		s_restir_w = s_restir_h = 0;
		s_restir_active_frame = u32(-1);
		s_restir_reset = true;
		safe_release(s_restir_qheap);
		safe_release(s_restir_qread);
		s_restir_qfreq = 0;
		s_restir_ms = 0.f;
		safe_release(s_restir_temp_pso); safe_release(s_restir_spat_pso); safe_release(s_restir_shade_pso); safe_release(s_restir_denoise_pso);
		s_restir_temp_fail = s_restir_spat_fail = s_restir_shade_fail = s_restir_denoise_fail = false;
		safe_release(s_ra_vs); safe_release(s_ra_ps); safe_release(s_ra_rs); safe_release(s_ra_ds); safe_release(s_ra_bs);
		s_ra_failed = false;
	}

	bool ensure_restir(u32 w, u32 h)
	{
		if (s_restir_w == w && s_restir_h == h && s_res_hist[0].buf && s_restir_diff_raw.tex)
			return true;
		if (s_restir_w != 0 && HW.pDevice)
			HW.pDevice->WaitIdle();
		release_struct_buf(s_res_tmp);
		release_struct_buf(s_res_ping);
		release_struct_buf(s_res_hist[0]);
		release_struct_buf(s_res_hist[1]);
		free_restir_tex(s_restir_diff_raw);
		free_restir_tex(s_restir_spec_raw);
		for (int i = 0; i < 2; ++i)
		{
			free_restir_tex(s_restir_diff_h[i]);
			free_restir_tex(s_restir_spec_h[i]);
			free_restir_tex(s_restir_z_h[i]);
			free_restir_tex(s_restir_surf_h[i]);
		}
		const u32 n_pix = w * h;
		if (!make_struct_buf(s_res_tmp, n_pix, 32u) || !make_struct_buf(s_res_ping, n_pix, 32u) ||
		    !make_struct_buf(s_res_hist[0], n_pix, 32u) || !make_struct_buf(s_res_hist[1], n_pix, 32u) ||
		    !make_restir_tex(s_restir_diff_raw, w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, true) ||
		    !make_restir_tex(s_restir_spec_raw, w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, true) ||
		    !make_restir_tex(s_restir_diff_h[0], w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, true) ||
		    !make_restir_tex(s_restir_diff_h[1], w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, true) ||
		    !make_restir_tex(s_restir_spec_h[0], w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, true) ||
		    !make_restir_tex(s_restir_spec_h[1], w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, true) ||
		    !make_restir_tex(s_restir_z_h[0], w, h, DXGI_FORMAT_R32_FLOAT, false) ||
		    !make_restir_tex(s_restir_z_h[1], w, h, DXGI_FORMAT_R32_FLOAT, false) ||
		    !make_restir_tex(s_restir_surf_h[0], w, h, DXGI_FORMAT_R32G32_UINT, false) ||
		    !make_restir_tex(s_restir_surf_h[1], w, h, DXGI_FORMAT_R32G32_UINT, false))
			return false;
		if (!s_restir_diff_ref._get()) s_restir_diff_ref = DEV->_CreateTexture("$user$rtx_restir_diff");
		if (!s_restir_spec_ref._get()) s_restir_spec_ref = DEV->_CreateTexture("$user$rtx_restir_spec");
		if (!s_restir_qheap)
		{
			D3D12_QUERY_HEAP_DESC qd = { D3D12_QUERY_HEAP_TYPE_TIMESTAMP, Scene::kRing * 2u, 0 };
			if (SUCCEEDED(HW.pDevice->Native()->CreateQueryHeap(&qd, IID_PPV_ARGS(&s_restir_qheap))))
			{
				s_restir_qread = create_buffer(u64(Scene::kRing) * 16u, D3D12_HEAP_TYPE_READBACK,
				                               D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST);
				if (HW.pDevice->Queue())
					HW.pDevice->Queue()->GetTimestampFrequency(&s_restir_qfreq);
			}
		}
		s_restir_w = w; s_restir_h = h; s_restir_reset = true;
		return true;
	}

	bool create_restir_apply()
	{
		if (s_ra_ps) return true;
		if (s_ra_failed) return false;
		static const char* kApplySrc =
			"Texture2D<float4> src_diff : register(t0);\n"
			"Texture2D<float4> src_spec : register(t1);\n"
			"float4 vs(uint id : SV_VertexID) : SV_Position {\n"
			"    float2 uv = float2((id << 1) & 2, id & 2);\n"
			"    return float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);\n"
			"}\n"
			"float4 ps(float4 pos : SV_Position) : SV_Target {\n"
			"    int3 p = int3(pos.xy, 0);\n"
			"    return float4(max(src_diff.Load(p).rgb, 0) + max(src_spec.Load(p).rgb, 0), 0);\n"
			"}\n";
		ID3DBlob *vs = nullptr, *ps = nullptr, *err = nullptr;
		HRESULT hr = D3DCompile(kApplySrc, xr_strlen(kApplySrc), "rtx_restir_apply", nullptr, nullptr, "vs", "vs_5_0", 0, 0, &vs, &err);
		if (SUCCEEDED(hr)) hr = D3DCompile(kApplySrc, xr_strlen(kApplySrc), "rtx_restir_apply", nullptr, nullptr, "ps", "ps_5_0", 0, 0, &ps, &err);
		if (SUCCEEDED(hr)) hr = HW.pDevice->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &s_ra_vs);
		if (SUCCEEDED(hr)) hr = HW.pDevice->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &s_ra_ps);
		if (SUCCEEDED(hr)) { D3D11_RASTERIZER_DESC rd = {}; rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE; hr = HW.pDevice->CreateRasterizerState(&rd, &s_ra_rs); }
		if (SUCCEEDED(hr)) { D3D11_DEPTH_STENCIL_DESC dd = {}; hr = HW.pDevice->CreateDepthStencilState(&dd, &s_ra_ds); }
		if (SUCCEEDED(hr))
		{
			D3D11_BLEND_DESC bl = {};
			D3D11_RENDER_TARGET_BLEND_DESC& b = bl.RenderTarget[0];
			b.BlendEnable = TRUE;
			b.SrcBlend = D3D11_BLEND_ONE; b.DestBlend = D3D11_BLEND_ONE; b.BlendOp = D3D11_BLEND_OP_ADD;
			b.SrcBlendAlpha = D3D11_BLEND_ZERO; b.DestBlendAlpha = D3D11_BLEND_ONE; b.BlendOpAlpha = D3D11_BLEND_OP_ADD;
			b.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_BLUE;
			hr = HW.pDevice->CreateBlendState(&bl, &s_ra_bs);
		}
		if (FAILED(hr))
		{
			Msg("! RTX: restir apply setup failed: %s", err ? (const char*)err->GetBufferPointer() : "");
			s_ra_failed = true;
		}
		safe_release(vs); safe_release(ps); safe_release(err);
		return !s_ra_failed;
	}
}

bool restir_active()
{
	return s_restir_active_frame == Device.dwFrame;
}

bool light_covered_by_restir(light* L)
{
	if (!L || s_restir_active_frame != Device.dwFrame || s_restir_covered.empty())
		return false;
	const light* key = (L->flags.type == IRender_Light::OMNIPART && L->m_parent) ? L->m_parent : L;
	return s_restir_covered.count(key) != 0u;
}

bool restir_di(CRenderTarget* t)
{
	s_restir_active_frame = u32(-1);
	if (!t || !ps_rtx_enable || !ps_rtx_lights_grid || !ps_rtx_restir_di || Device.m_SecondViewport.IsSVPFrame() ||
	    !s_scene.ready || !s_scene.tlas || s_lg_built_frame != Device.dwFrame || s_gi_lights_n == 0u || !check_device())
		return false;
	if (!create_pipeline(L"rt_restir_temporal.hlsl", s_restir_temp_pso, s_restir_temp_fail) ||
	    !create_pipeline(L"rt_restir_spatial.hlsl", s_restir_spat_pso, s_restir_spat_fail) ||
	    !create_pipeline(L"rt_restir_shade.hlsl", s_restir_shade_pso, s_restir_shade_fail))
		return false;
	const bool do_denoise = !rr_raw();
	if (do_denoise && !create_pipeline(L"rt_restir_denoise.hlsl", s_restir_denoise_pso, s_restir_denoise_fail))
		return false;

	auto surf_ptr = [](CRT* rt) -> dx12::Resource* {
		dx12::Resource* r = rt && rt->pTexture ? rt->pTexture->surface_get() : nullptr;
		if (r) r->Release();
		return r;
	};
	CRT* position = t->rt_Position._get();
	CRT* color = t->rt_Color._get();
	dx12::Resource* pos_res = surf_ptr(position);
	dx12::Resource* col_res = surf_ptr(color);
	dx12::Resource* mv_res = surf_ptr(t->rt_ssfx_motion_vectors._get());
	if (!position || !pos_res || !col_res)
		return false;
	const u32 w = position->dwWidth, h = position->dwHeight;
	if (!ensure_position_srv(pos_res) || !ensure_gbuf_color_srv(col_res) || !ensure_restir(w, h))
		return false;
	const bool has_mv = mv_res && RImplementation.o.ssfx_motionvectors && ensure_mv_srv(mv_res);

	const u32 q_slot = s_restir_iter % Scene::kRing;
	if (s_restir_iter >= Scene::kRing && s_restir_qread && s_restir_qfreq)
	{
		void* qp = nullptr;
		const SIZE_T off = SIZE_T(q_slot) * 16u;
		D3D12_RANGE qr = { off, off + 16u };
		if (SUCCEEDED(s_restir_qread->Map(0, &qr, &qp)) && qp)
		{
			const u64* ts = reinterpret_cast<const u64*>(static_cast<const u8*>(qp) + off);
			if (ts[1] > ts[0]) s_restir_ms = float(double(ts[1] - ts[0]) * 1000.0 / double(s_restir_qfreq));
			D3D12_RANGE empty = { 0, 0 };
			s_restir_qread->Unmap(0, &empty);
		}
	}

	const u32 frame_idx = s_restir_iter++;
	const u32 curr = frame_idx & 1u, prev = curr ^ 1u;
	const bool paused = Device.Paused() != 0;
	const bool unpaused = s_restir_prev_paused && !paused;
	s_restir_prev_paused = paused;
	const u32 max_gap = Device.m_SecondViewport.IsSVPActive() ? u32(_max(2, int(Device.m_SecondViewport.GetSVPFrameDelay()) + 1)) : 1u;
	const bool reset = s_restir_reset || unpaused || Device.dwPrecacheFrame != 0 || s_restir_last_frame == 0 ||
	                   (Device.dwFrame - s_restir_last_frame > max_gap) ||
	                   Device.vCameraPosition.distance_to(s_restir_prev_pos) > 5.0f ||
	                   Device.vCameraDirection.dotproduct(s_restir_prev_dir) < 0.7f;
	const u32 cands = u32(clampr(ps_rtx_restir_candidates, 4, 32));
	const u32 iters = u32(clampr(ps_rtx_restir_spatial, 0, 2));

	std::array<float, kConstants> tmp = {}, c = {};
	Fmatrix cur_vp;
	common_constants(tmp.data(), w, h, frame_idx, &cur_vp);
	memcpy(c.data(), &s_restir_prev_vp, sizeof(Fmatrix));
	c[16] = Device.vCameraPosition.x; c[17] = Device.vCameraPosition.y; c[18] = Device.vCameraPosition.z;
	u32* cu = reinterpret_cast<u32*>(c.data());
	cu[19] = frame_idx; cu[20] = w; cu[21] = h;
	cu[22] = s_gbuf_col_srv.index;
	cu[23] = has_mv ? s_mv_srv.index : 0xFFFFFFFFu;

	using namespace DirectX;
	const XMMATRIX inv_vp = XMLoadFloat4x4(reinterpret_cast<const XMFLOAT4X4*>(tmp.data()));
	const XMVECTOR cam = XMVectorSet(Device.vCameraPosition.x, Device.vCameraPosition.y, Device.vCameraPosition.z, 0.f);
	const XMVECTOR cdir = XMVectorSet(Device.vCameraDirection.x, Device.vCameraDirection.y, Device.vCameraDirection.z, 0.f);
	auto ray_z1 = [&](float ndc_x, float ndc_y) {
		XMVECTOR p = XMVector4Transform(XMVectorSet(ndc_x, ndc_y, 1.f, 1.f), inv_vp);
		p = XMVectorScale(p, 1.f / XMVectorGetW(p));
		const XMVECTOR d = XMVector3Normalize(XMVectorSubtract(p, cam));
		float cv = XMVectorGetX(XMVector3Dot(d, cdir));
		if (fabsf(cv) < 1e-4f) cv = cv >= 0.f ? 1e-4f : -1e-4f;
		return XMVectorScale(d, 1.f / cv);
	};
	const XMVECTOR tl = ray_z1(-1.f, 1.f);
	const XMVECTOR dx = XMVectorSubtract(ray_z1(1.f, 1.f), tl);
	const XMVECTOR dy = XMVectorSubtract(ray_z1(-1.f, -1.f), tl);
	XMStoreFloat3(reinterpret_cast<XMFLOAT3*>(c.data() + 24), tl);
	XMStoreFloat3(reinterpret_cast<XMFLOAT3*>(c.data() + 28), dx);
	XMStoreFloat3(reinterpret_cast<XMFLOAT3*>(c.data() + 32), dy);
	cu[35] = reset ? 0xFFFFFFFFu : s_res_hist[prev].srv.index;
	cu[36] = s_restir_diff_raw.uav.index;
	cu[37] = s_restir_spec_raw.uav.index;
	cu[38] = kMaskStatic | (ps_rtx_trees ? kMaskTrees : 0) | (ps_rtx_dyn ? kMaskDyn : 0);
	c[39] = tmp[19];
	cu[40] = (reset ? 1u : 0u) | (rr_raw() ? 2u : 0u) | (cands << 8u) | ((reset || s_restir_reset) ? (1u << 20u) : 0u) | (ps_rtx_restir_spatial_bias ? (1u << 21u) : 0u);
	cu[46] = s_res_remap_view ? s_res_remap_srv.index : 0xFFFFFFFFu;
	cu[47] = s_env_ring_slot * kLightsMax;

	std::vector<Read> reads;
	scene_reads(reads, false);
	const D3D12_GPU_VIRTUAL_ADDRESS env_va = update_env_constants(reads, false);
	if (!env_va) return false;
	const D3D12_RESOURCE_STATES both_srv = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
	reads.push_back({ pos_res, both_srv });
	reads.push_back({ col_res, both_srv });
	if (has_mv) reads.push_back({ mv_res, both_srv });

	ID3D12DescriptorHeap* heap = HW.pContext->ShaderVisibleHeap();
	ID3D12RootSignature* root = s_root;
	ID3D12Resource* tlas = s_scene.tlas;
	const D3D12_GPU_VIRTUAL_ADDRESS geom_va = s_scene.geom_base_buf ? s_scene.geom_base_buf->GetGPUVirtualAddress() : 0;
	const D3D12_GPU_DESCRIPTOR_HANDLE pos_gpu = s_pos_gpu;
	const D3D12_GPU_DESCRIPTOR_HANDLE uav_tbl = s_pos_gpu;
	ID3D12PipelineState* pso_temp = s_restir_temp_pso;
	ID3D12PipelineState* pso_spat = s_restir_spat_pso;
	ID3D12PipelineState* pso_shade = s_restir_shade_pso;
	ID3D12PipelineState* pso_denoise = s_restir_denoise_pso;

	dx12::Resource* r_tmp = s_res_tmp.buf;
	dx12::Resource* r_ping = s_res_ping.buf;
	dx12::Resource* r_curr = s_res_hist[curr].buf;
	dx12::Resource* r_prev = s_res_hist[prev].buf;
	dx12::Resource* diff_raw = s_restir_diff_raw.tex;
	dx12::Resource* spec_raw = s_restir_spec_raw.tex;
	dx12::Resource* diff_c = s_restir_diff_h[curr].tex;
	dx12::Resource* diff_p = s_restir_diff_h[prev].tex;
	dx12::Resource* spec_c = s_restir_spec_h[curr].tex;
	dx12::Resource* spec_p = s_restir_spec_h[prev].tex;
	dx12::Resource* z_c = s_restir_z_h[curr].tex;
	dx12::Resource* z_p = s_restir_z_h[prev].tex;
	dx12::Resource* surf_c = s_restir_surf_h[curr].tex;
	dx12::Resource* surf_p = s_restir_surf_h[prev].tex;
	ID3D12QueryHeap* qh = s_restir_qheap;
	ID3D12Resource* qr_buf = s_restir_qread;
	const u32 gx = (w + 7u) / 8u, gy = (h + 7u) / 8u;

	const u32 tmp_uav = s_res_tmp.uav.index, tmp_srv = s_res_tmp.srv.index;
	const u32 ping_uav = s_res_ping.uav.index, ping_srv = s_res_ping.srv.index;
	const u32 curr_uav = s_res_hist[curr].uav.index, curr_srv = s_res_hist[curr].srv.index;
	const u32 diff_raw_srv = s_restir_diff_raw.srv.index, spec_raw_srv = s_restir_spec_raw.srv.index;
	const u32 diff_p_srv = s_restir_diff_h[prev].srv.index, spec_p_srv = s_restir_spec_h[prev].srv.index, z_p_srv = s_restir_z_h[prev].srv.index;
	const u32 diff_c_uav = s_restir_diff_h[curr].uav.index, spec_c_uav = s_restir_spec_h[curr].uav.index, z_c_uav = s_restir_z_h[curr].uav.index;
	const u32 surf_c_uav = s_restir_surf_h[curr].uav.index, surf_c_srv = s_restir_surf_h[curr].srv.index, surf_p_srv = s_restir_surf_h[prev].srv.index;

	RCache.OnFrameEnd();
	HW.pContext->ExecuteNative([=](dx12::Context::NativeRecorder& r) {
		for (const Read& x : reads) r.Transition(x.res, x.state);
		if (!reset)
		{
			r.Transition(r_prev, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
			r.Transition(surf_p, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
		}
		auto* l = r.List();
		if (qh) l->EndQuery(qh, D3D12_QUERY_TYPE_TIMESTAMP, q_slot * 2u);
		l->SetDescriptorHeaps(1, &heap);
		l->SetComputeRootSignature(root);
		l->SetComputeRootShaderResourceView(1, tlas->GetGPUVirtualAddress());
		l->SetComputeRootDescriptorTable(2, uav_tbl);
		l->SetComputeRootDescriptorTable(3, pos_gpu);
		l->SetComputeRootShaderResourceView(4, geom_va);
		l->SetComputeRootConstantBufferView(5, env_va);

		std::array<float, kConstants> cp = c;
		u32* cpu = reinterpret_cast<u32*>(cp.data());

		// 1. Temporal (+ initial RIS candidates & RT bias-corrected temporal reuse)
		dx12::Resource* temp_dst = (iters == 0u) ? r_curr : r_tmp;
		const u32 temp_uav = (iters == 0u) ? curr_uav : tmp_uav;
		const u32 temp_srv = (iters == 0u) ? curr_srv : tmp_srv;
		r.Transition(temp_dst, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		r.Transition(surf_c, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		cpu[27] = temp_uav;
		cpu[41] = surf_c_uav;
		cpu[42] = reset ? 0xFFFFFFFFu : surf_p_srv;
		l->SetPipelineState(pso_temp);
		l->SetComputeRoot32BitConstants(0, kConstants, cp.data(), 0);
		l->Dispatch(gx, gy, 1);
		r.Transition(temp_dst, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
		r.Transition(surf_c, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);

		// 2. Spatial reuse (Pairwise MIS)
		u32 cur_res_srv = temp_srv;
		cpu[42] = surf_c_srv;
		if (iters >= 1u)
		{
			dx12::Resource* sp0_dst = (iters == 1u) ? r_curr : r_ping;
			const u32 sp0_uav = (iters == 1u) ? curr_uav : ping_uav;
			const u32 sp0_srv = (iters == 1u) ? curr_srv : ping_srv;
			r.Transition(sp0_dst, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
			cpu[27] = sp0_uav; cpu[31] = cur_res_srv;
			l->SetPipelineState(pso_spat);
			l->SetComputeRoot32BitConstants(0, kConstants, cp.data(), 0);
			l->Dispatch(gx, gy, 1);
			r.Transition(sp0_dst, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
			cur_res_srv = sp0_srv;
		}
		if (iters >= 2u)
		{
			r.Transition(r_curr, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
			cpu[27] = curr_uav; cpu[31] = cur_res_srv;
			cpu[40] = (cpu[40] & ~(15u << 16u)) | (1u << 16u);
			l->SetComputeRoot32BitConstants(0, kConstants, cp.data(), 0);
			l->Dispatch(gx, gy, 1);
			r.Transition(r_curr, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
			cur_res_srv = curr_srv;
		}

		// 3. Final shade (1 shadow ray + Atmospherics Lit_BRDF split)
		r.Transition(diff_raw, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		r.Transition(spec_raw, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		cpu[31] = cur_res_srv;
		l->SetPipelineState(pso_shade);
		l->SetComputeRoot32BitConstants(0, kConstants, cp.data(), 0);
		l->Dispatch(gx, gy, 1);

		if (do_denoise)
		{
			r.Transition(diff_raw, both_srv);
			r.Transition(spec_raw, both_srv);
			if (!reset)
			{
				r.Transition(diff_p, both_srv);
				r.Transition(spec_p, both_srv);
				r.Transition(z_p, both_srv);
			}
			r.Transition(diff_c, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
			r.Transition(spec_c, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
			r.Transition(z_c, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
			cpu[31] = surf_c_srv; cpu[35] = reset ? 0xFFFFFFFFu : surf_p_srv;
			cpu[36] = diff_c_uav; cpu[37] = spec_c_uav;
			cpu[41] = diff_raw_srv; cpu[42] = spec_raw_srv;
			cpu[43] = diff_p_srv; cpu[44] = spec_p_srv; cpu[45] = z_p_srv; cpu[46] = z_c_uav;
			l->SetPipelineState(pso_denoise);
			l->SetComputeRoot32BitConstants(0, kConstants, cp.data(), 0);
			l->Dispatch(gx, gy, 1);
			r.Transition(diff_c, both_srv);
			r.Transition(spec_c, both_srv);
			r.Transition(z_c, both_srv);
		}
		else
		{
			r.Transition(diff_raw, both_srv);
			r.Transition(spec_raw, both_srv);
		}
		if (qh && qr_buf)
		{
			l->EndQuery(qh, D3D12_QUERY_TYPE_TIMESTAMP, q_slot * 2u + 1u);
			l->ResolveQueryData(qh, D3D12_QUERY_TYPE_TIMESTAMP, q_slot * 2u, 2u, qr_buf, q_slot * 16u);
		}
	});
	RCache.OnFrameEnd();

	const RestirTex& out_d = do_denoise ? s_restir_diff_h[curr] : s_restir_diff_raw;
	const RestirTex& out_s = do_denoise ? s_restir_spec_h[curr] : s_restir_spec_raw;
	if (s_restir_diff_ref._get()) s_restir_diff_ref->surface_set(out_d.tex);
	if (s_restir_spec_ref._get()) s_restir_spec_ref->surface_set(out_s.tex);
	s_restir_out_diff_srv = out_d.d3d_srv;
	s_restir_out_spec_srv = out_s.d3d_srv;
	s_restir_prev_vp = cur_vp;
	s_restir_prev_pos = Device.vCameraPosition;
	s_restir_prev_dir = Device.vCameraDirection;
	s_restir_last_frame = Device.dwFrame;
	s_restir_active_frame = Device.dwFrame;
	s_restir_reset = false;
	return true;
}

void restir_apply(CRenderTarget* t)
{
	if (!t || s_restir_active_frame != Device.dwFrame || !s_restir_out_diff_srv || !s_restir_out_spec_srv || !create_restir_apply())
		return;
	CRT* acc = t->rt_Accumulator._get();
	if (!acc || !acc->pRT)
		return;
	RCache.OnFrameEnd();
	ID3DDeviceContext* ctx = HW.pContext;
	ctx->OMSetRenderTargets(1, &acc->pRT, nullptr);
	D3D11_VIEWPORT vp = { 0.f, 0.f, float(s_restir_w), float(s_restir_h), 0.f, 1.f };
	ctx->RSSetViewports(1, &vp);
	ctx->IASetInputLayout(nullptr);
	ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	ctx->VSSetShader(s_ra_vs, nullptr, 0);
	ctx->GSSetShader(nullptr, nullptr, 0);
	ctx->HSSetShader(nullptr, nullptr, 0);
	ctx->DSSetShader(nullptr, nullptr, 0);
	ctx->PSSetShader(s_ra_ps, nullptr, 0);
	ID3DShaderResourceView* srvs[2] = { s_restir_out_diff_srv, s_restir_out_spec_srv };
	ctx->PSSetShaderResources(0, 2, srvs);
	ctx->RSSetState(s_ra_rs);
	ctx->OMSetDepthStencilState(s_ra_ds, 0);
	const float blend[4] = {};
	ctx->OMSetBlendState(s_ra_bs, blend, 0xffffffff);
	ctx->Draw(3, 0);
	ID3DShaderResourceView* no_srvs[2] = {};
	ctx->PSSetShaderResources(0, 2, no_srvs);
	ID3DRenderTargetView* no_rtv = nullptr;
	ctx->OMSetRenderTargets(1, &no_rtv, nullptr);
	RCache.OnFrameEnd();
}

void sun_shadows(CRenderTarget* t)
{
	s_sun_active = false;
	s_sun_sigma_used = false;
	if (Device.m_SecondViewport.IsSVPFrame())
		return; // SVP uses raster cascades; preserve main viewport soft-shadow history
	if (!ps_rtx_enable || !ps_rtx_sun || !s_scene.ready || !s_scene.tlas)
	{
		s_sun_hist_reset = true;
		return;
	}
	if (!check_device() || !create_pipeline(L"rt_sun_shadow.hlsl", s_sun_pso, s_sun_failed))
		return;
	update_frame_scene();
	light* sun_light = (light*)RImplementation.Lights.sun_adapted._get(); // as the sun's passes take it
	CRT* position = t->rt_Position._get();
	dx12::Resource* pos_res = position && position->pTexture ? position->pTexture->surface_get() : nullptr;
	if (pos_res)
		pos_res->Release(); // surface_get adds a reference; the render target keeps the texture
	if (!sun_light || !pos_res || !ensure_position_srv(pos_res) || !ensure_sun_mask(position->dwWidth, position->dwHeight))
	{
		s_sun_hist_reset = true;
		return;
	}

	bool soft = ps_rtx_sun_soft != 0 && ps_rtx_sun_angle > 0.001f;
	bool use_sigma = false;
#ifdef XR_NRD_SDK
	if (soft && ps_rtx_sun_denoiser != 0 && !rr_raw() && ensure_nrd_sigma(s_sun_w, s_sun_h))
		use_sigma = true;
#endif
	if (soft && !use_sigma &&
	    (!create_pipeline(L"rt_sun_temporal.hlsl", s_sun_temp_pso, s_sun_temp_failed) ||
	     !create_pipeline(L"rt_sun_spatial.hlsl", s_sun_spat_pso, s_sun_spat_failed) ||
	     !ensure_sun_soft(s_sun_w, s_sun_h)))
		soft = false;

	Fvector to_sun = sun_light->direction;
	to_sun.invert().normalize();
	const u32 frame_idx = s_sun_frame++;
	const float tan_half = soft ? tanf(deg2rad(ps_rtx_sun_angle * 0.5f)) : 0.f;

	float c[kConstants] = {};
	common_constants(c, s_sun_w, s_sun_h, frame_idx);
	c[28] = to_sun.x;
	c[29] = to_sun.y;
	c[30] = to_sun.z;
	c[31] = ps_rtx_sun_bias.x; // offset along the normal: x + depth * y
	const Fmatrix& v = Device.mView;
	const float view[12] = { v._11, v._12, v._13, 0, v._21, v._22, v._23, 0, v._31, v._32, v._33, 0 };
	memcpy(c + 32, view, sizeof(view));
#ifdef XR_NRD_SDK
	if (use_sigma)
	{
		reinterpret_cast<u32*>(c)[35] = s_nrd_viewz_uav.index;
		reinterpret_cast<u32*>(c)[39] = s_nrd_norm_uav.index;
		reinterpret_cast<u32*>(c)[43] = 1u;
	}
#endif
	c[44] = ps_rtx_sun_bias.y;
	c[45] = ps_rtx_sun_bias.z; // how far the rays look (m)
#ifdef XR_NRD_SDK
	reinterpret_cast<u32*>(c)[46] = use_sigma ? s_nrd_pen_uav.index : (soft ? s_sun_raw_uav.index : 0u);
#else
	reinterpret_cast<u32*>(c)[46] = soft ? s_sun_raw_uav.index : 0u;
#endif
	c[47] = tan_half;
	// RTX: HUD self-shadows: kMaskHud in g_mask, the HUD clip scale (16.14 fixed point) in the high half of the mode slot
	reinterpret_cast<u32*>(c)[23] |= hud_shadow_mask();
	reinterpret_cast<u32*>(c)[43] |= u32(_min(_max(hud_clip_scale_x(), 0.f), 3.99f) * 16384.f + 0.5f) << 16;

	std::array<float, kConstants> t_consts = {};
	std::array<float, kConstants> s_consts = {};
	dx12::Resource* raw_res = nullptr;
	dx12::Resource* hist_curr = nullptr;
	dx12::Resource* hist_prev = nullptr;
	dx12::Resource* mv_res = nullptr;
	D3D12_GPU_DESCRIPTOR_HANDLE hist_uav = {};

#ifdef XR_NRD_SDK
	struct NrdPassRec
	{
		ID3D12PipelineState* pso;
		u16 gw, gh;
		D3D12_GPU_VIRTUAL_ADDRESS cb;
		u32 srv_n, uav_n;
		u32 srv_slots[8];
		u32 uav_slots[4];
		dx12::Resource* srv_res[8];
		dx12::Resource* uav_res[4];
	};
	std::vector<NrdPassRec> nrd_passes;
	dx12::Resource* nrd_vz = nullptr;
	dx12::Resource* nrd_nr = nullptr;
	dx12::Resource* nrd_pen = nullptr;
	ID3D12RootSignature* nrd_root = nullptr;
	ID3D12DescriptorHeap* nrd_cpu_heap = nullptr;
	UINT nrd_cpu_inc = 0;
	ID3D12QueryHeap* nrd_qheap = nullptr;
	ID3D12Resource* nrd_qread = nullptr;
	u32 nrd_qslot = 0;
#endif

	if (soft)
	{
		CRT* mv = t->rt_ssfx_motion_vectors._get();
		dx12::Resource* mv_cand = mv && mv->pTexture ? mv->pTexture->surface_get() : nullptr;
		if (mv_cand)
			mv_cand->Release(); // surface_get adds a reference; the render target keeps the texture
		const bool has_mv = mv_cand && RImplementation.o.ssfx_motionvectors && ensure_mv_srv(mv_cand);
		if (has_mv)
			mv_res = mv_cand;

		const u32 max_gap = u32(_max(2, int(Device.m_SecondViewport.GetSVPFrameDelay()) + 1));
		const bool denoiser_changed = s_sun_prev_denoiser != (use_sigma ? 1 : 0);
		const bool reset = s_sun_hist_reset || !s_sun_prev_soft || denoiser_changed || Device.dwPrecacheFrame != 0 ||
		                   s_sun_last_frame == 0 || (Device.dwFrame - s_sun_last_frame > max_gap) ||
		                   Device.vCameraPosition.distance_to(s_sun_prev_cam_pos) > 5.0f ||
		                   Device.vCameraDirection.dotproduct(s_sun_prev_cam_dir) < 0.7f ||
		                   to_sun.dotproduct(s_sun_prev_dir) < 0.999f ||
		                   fabsf(ps_rtx_sun_angle - s_sun_prev_angle) > 0.01f;
		if (reset)
			s_dyn_stats.sun_hist_resets++;

#ifdef XR_NRD_SDK
		if (use_sigma)
		{
			const u32 pool_n = u32(s_nrd_pool.size());
			if (has_mv && s_nrd_mv_cached != mv_res->Native())
			{
				DXGI_FORMAT mvf = mv_res->Native()->GetDesc().Format;
				if (mvf == DXGI_FORMAT_R16G16B16A16_TYPELESS)
					mvf = DXGI_FORMAT_R16G16B16A16_FLOAT;
				nrd_create_views(mv_res->Native(), mvf, pool_n + 3, false);
				s_nrd_mv_cached = mv_res->Native();
			}
			else if (!has_mv && s_nrd_mv_cached != s_nrd_viewz->Native())
			{
				nrd_create_views(s_nrd_viewz->Native(), DXGI_FORMAT_R32_FLOAT, pool_n + 3, false);
				s_nrd_mv_cached = s_nrd_viewz->Native();
			}

			// Read GPU timestamp from kNrdFrames - 1 frames ago
			if (s_nrd_qread && s_nrd_qfreq > 0 && s_nrd_qidx >= kNrdFrames)
			{
				const u32 read_slot = s_nrd_qidx % kNrdFrames;
				const D3D12_RANGE rr = { SIZE_T(read_slot) * 16, SIZE_T(read_slot) * 16 + 16 };
				u64* qptr = nullptr;
				if (SUCCEEDED(s_nrd_qread->Map(0, &rr, reinterpret_cast<void**>(&qptr))) && qptr)
				{
					const u64* ts = reinterpret_cast<const u64*>(reinterpret_cast<const u8*>(qptr) + SIZE_T(read_slot) * 16);
					if (ts[1] > ts[0])
						s_nrd_gpu_ms = float(double(ts[1] - ts[0]) * 1000.0 / double(s_nrd_qfreq));
					const D3D12_RANGE empty = { 0, 0 };
					s_nrd_qread->Unmap(0, &empty);
				}
			}

			nrd::CommonSettings cs = {};
			memcpy(cs.viewToClipMatrix, &Device.mProject._11, sizeof(float) * 16);
			memcpy(cs.viewToClipMatrixPrev, reset ? &Device.mProject._11 : &s_sun_prev_proj._11, sizeof(float) * 16);
			memcpy(cs.worldToViewMatrix, &Device.mView._11, sizeof(float) * 16);
			memcpy(cs.worldToViewMatrixPrev, reset ? &Device.mView._11 : &s_sun_prev_view._11, sizeof(float) * 16);
			cs.resourceSize[0] = cs.resourceSizePrev[0] = u16(s_sun_w);
			cs.resourceSize[1] = cs.resourceSizePrev[1] = u16(s_sun_h);
			cs.rectSize[0] = cs.rectSizePrev[0] = u16(s_sun_w);
			cs.rectSize[1] = cs.rectSizePrev[1] = u16(s_sun_h);
			cs.denoisingRange = c[19];
			cs.timeDeltaBetweenFrames = Device.fTimeDelta * 1000.f;
			cs.frameIndex = s_nrd_frame++;
			cs.accumulationMode = reset ? nrd::AccumulationMode::RESTART : nrd::AccumulationMode::CONTINUE;
			cs.isMotionVectorInWorldSpace = !has_mv;
			cs.motionVectorScale[0] = has_mv ? -1.f : 0.f;
			cs.motionVectorScale[1] = has_mv ? -1.f : 0.f;
			cs.motionVectorScale[2] = 0.f;
			{
				// RTX: the upscaler's jitter in pixels (see rb_prepare)
				static float s_sigma_prev_jit[2] = {};
				const Fvector2 jn = upscale_jitter_ndc();
				cs.cameraJitter[0] = _max(-0.5f, _min(-0.5f * jn.x * float(s_sun_w), 0.5f));
				cs.cameraJitter[1] = _max(-0.5f, _min(0.5f * jn.y * float(s_sun_h), 0.5f));
				cs.cameraJitterPrev[0] = reset ? cs.cameraJitter[0] : s_sigma_prev_jit[0];
				cs.cameraJitterPrev[1] = reset ? cs.cameraJitter[1] : s_sigma_prev_jit[1];
				s_sigma_prev_jit[0] = cs.cameraJitter[0];
				s_sigma_prev_jit[1] = cs.cameraJitter[1];
			}
			nrd::SetCommonSettings(*s_nrd_inst, cs);

			nrd::SigmaSettings ss = {};
			ss.lightDirection[0] = to_sun.x;
			ss.lightDirection[1] = to_sun.y;
			ss.lightDirection[2] = to_sun.z;
			ss.planeDistanceSensitivity = 0.02f;
			ss.maxStabilizedFrameNum = 5;
			nrd::SetDenoiserSettings(*s_nrd_inst, 1, &ss);

			const nrd::Identifier id = 1;
			const nrd::DispatchDesc* dispatches = nullptr;
			u32 n_disp = 0;
			nrd::GetComputeDispatches(*s_nrd_inst, &id, 1, dispatches, n_disp);

			auto map_res = [&](const nrd::ResourceDesc& rd, u32& out_slot, dx12::Resource*& out_res) {
				if (rd.type == nrd::ResourceType::PERMANENT_POOL)
				{
					out_slot = rd.indexInPool;
					out_res = s_nrd_pool[out_slot];
				}
				else if (rd.type == nrd::ResourceType::TRANSIENT_POOL)
				{
					out_slot = s_nrd_perm_count + rd.indexInPool;
					out_res = s_nrd_pool[out_slot];
				}
				else if (rd.type == nrd::ResourceType::IN_VIEWZ)
				{
					out_slot = pool_n + 0;
					out_res = s_nrd_viewz;
				}
				else if (rd.type == nrd::ResourceType::IN_NORMAL_ROUGHNESS)
				{
					out_slot = pool_n + 1;
					out_res = s_nrd_norm;
				}
				else if (rd.type == nrd::ResourceType::IN_PENUMBRA)
				{
					out_slot = pool_n + 2;
					out_res = s_nrd_penumbra;
				}
				else if (rd.type == nrd::ResourceType::IN_MV)
				{
					out_slot = pool_n + 3;
					out_res = has_mv ? mv_res : s_nrd_viewz;
				}
				else
				{
					out_slot = pool_n + 4;
					out_res = s_sun;
				}
			};

			const u32 fslot = s_nrd_qidx % kNrdFrames;
			const D3D12_GPU_VIRTUAL_ADDRESS cb_base = s_nrd_cb->GetGPUVirtualAddress() + u64(fslot) * kNrdMaxDispatches * kNrdCbStride;
			u8* cb_cpu = s_nrd_cb_ptr + u64(fslot) * kNrdMaxDispatches * kNrdCbStride;
			D3D12_GPU_VIRTUAL_ADDRESS prev_cb = 0;
			const u32 count = _min(n_disp, kNrdMaxDispatches);
			nrd_passes.reserve(count);
			for (u32 di = 0; di < count; ++di)
			{
				const nrd::DispatchDesc& dd = dispatches[di];
				NrdPassRec rec = {};
				rec.pso = s_nrd_psos[dd.pipelineIndex];
				rec.gw = dd.gridWidth;
				rec.gh = dd.gridHeight;
				if (dd.constantBufferDataSize && dd.constantBufferData)
				{
					if (dd.constantBufferDataMatchesPreviousDispatch && prev_cb)
						rec.cb = prev_cb;
					else
					{
						memcpy(cb_cpu + di * kNrdCbStride, dd.constantBufferData, _min<u32>(dd.constantBufferDataSize, kNrdCbStride));
						rec.cb = cb_base + u64(di) * kNrdCbStride;
						prev_cb = rec.cb;
					}
				}
				for (u32 ri = 0; ri < dd.resourcesNum; ++ri)
				{
					const nrd::ResourceDesc& rd = dd.resources[ri];
					u32 slot = 0;
					dx12::Resource* rptr = nullptr;
					map_res(rd, slot, rptr);
					if (rd.descriptorType == nrd::DescriptorType::TEXTURE && rec.srv_n < 8)
					{
						rec.srv_slots[rec.srv_n] = slot;
						rec.srv_res[rec.srv_n] = rptr;
						rec.srv_n++;
					}
					else if (rd.descriptorType == nrd::DescriptorType::STORAGE_TEXTURE && rec.uav_n < 4)
					{
						rec.uav_slots[rec.uav_n] = slot;
						rec.uav_res[rec.uav_n] = rptr;
						rec.uav_n++;
					}
				}
				nrd_passes.push_back(rec);
			}
			nrd_vz = s_nrd_viewz;
			nrd_nr = s_nrd_norm;
			nrd_pen = s_nrd_penumbra;
			nrd_root = s_nrd_root;
			nrd_cpu_heap = s_nrd_cpu_heap;
			nrd_cpu_inc = s_nrd_cpu_inc;
			nrd_qheap = s_nrd_qheap;
			nrd_qread = s_nrd_qread;
			nrd_qslot = fslot;
			s_nrd_qidx++;
		}
		else
#endif
		{
			using namespace DirectX;
			const XMMATRIX inv_vp = XMLoadFloat4x4(reinterpret_cast<const XMFLOAT4X4*>(c));
			const XMVECTOR cam = XMVectorSet(Device.vCameraPosition.x, Device.vCameraPosition.y, Device.vCameraPosition.z, 0.f);
			const XMVECTOR cdir = XMVectorSet(Device.vCameraDirection.x, Device.vCameraDirection.y, Device.vCameraDirection.z, 0.f);
			auto ray_z1 = [&](float ndc_x, float ndc_y) {
				XMVECTOR p = XMVector4Transform(XMVectorSet(ndc_x, ndc_y, 1.f, 1.f), inv_vp);
				p = XMVectorScale(p, 1.f / XMVectorGetW(p));
				const XMVECTOR d = XMVector3Normalize(XMVectorSubtract(p, cam));
				float cv = XMVectorGetX(XMVector3Dot(d, cdir));
				if (fabsf(cv) < 1e-4f)
					cv = cv >= 0.f ? 1e-4f : -1e-4f;
				return XMVectorScale(d, 1.f / cv);
			};
			const XMVECTOR tl = ray_z1(-1.f, 1.f);
			const XMVECTOR dx = XMVectorSubtract(ray_z1(1.f, 1.f), tl);
			const XMVECTOR dy = XMVectorSubtract(ray_z1(-1.f, -1.f), tl);

			const u32 curr_idx = s_sun_hist_idx & 1u;
			const u32 prev_idx = curr_idx ^ 1u;
			raw_res = s_sun_raw;
			hist_curr = s_sun_hist[curr_idx];
			hist_prev = s_sun_hist[prev_idx];
			hist_uav = s_sun_hist_uav_gpu[curr_idx];

			memcpy(t_consts.data(), &s_sun_prev_vp, sizeof(Fmatrix));
			t_consts[16] = Device.vCameraPosition.x;
			t_consts[17] = Device.vCameraPosition.y;
			t_consts[18] = Device.vCameraPosition.z;
			t_consts[19] = c[19]; // g_max_dist
			u32* tu = reinterpret_cast<u32*>(t_consts.data());
			tu[20] = s_sun_w;
			tu[21] = s_sun_h;
			tu[22] = (reset || rr_raw()) ? 1u : 0u;
			tu[23] = has_mv ? 1u : 0u;
			XMStoreFloat3(reinterpret_cast<XMFLOAT3*>(t_consts.data() + 24), tl);
			tu[27] = s_sun_raw_srv.index;
			XMStoreFloat3(reinterpret_cast<XMFLOAT3*>(t_consts.data() + 28), dx);
			tu[31] = s_sun_hist_srv[prev_idx].index;
			XMStoreFloat3(reinterpret_cast<XMFLOAT3*>(t_consts.data() + 32), dy);
			tu[35] = has_mv ? s_mv_srv.index : 0u;
			t_consts[36] = s_sun_prev_cam_pos.x;
			t_consts[37] = s_sun_prev_cam_pos.y;
			t_consts[38] = s_sun_prev_cam_pos.z;
			tu[39] = frame_idx;
			t_consts[40] = s_sun_prev_cam_dir.x;
			t_consts[41] = s_sun_prev_cam_dir.y;
			t_consts[42] = s_sun_prev_cam_dir.z;

			u32* su = reinterpret_cast<u32*>(s_consts.data());
			su[0] = s_sun_w;
			su[1] = s_sun_h;
			su[2] = s_sun_hist_srv[curr_idx].index;
			s_consts[3] = tan_half;
			s_consts[4] = Device.mProject._22;
			s_consts[5] = c[19];
			su[6] = frame_idx;
			su[7] = rr_raw() ? 1u : 0u; // RTX: DLSS RR: no spatial filter
		}
	}
	else
	{
		s_sun_hist_reset = true;
	}

	dx12::Resource* out = s_sun;
	dx12::Resource* pos = pos_res;
	ID3D12Resource* tlas = s_scene.tlas;
	ID3D12RootSignature* root = s_root;
	ID3D12PipelineState* pso = s_sun_pso;
	ID3D12PipelineState* temp_pso = s_sun_temp_pso;
	ID3D12PipelineState* spat_pso = s_sun_spat_pso;
	ID3D12DescriptorHeap* heap = HW.pContext->ShaderVisibleHeap();
	const D3D12_GPU_DESCRIPTOR_HANDLE uav = s_sun_gpu, pos_srv = s_pos_gpu;
	const u32 w = s_sun_w, h = s_sun_h;
	std::array<float, kConstants> consts;
	memcpy(consts.data(), c, sizeof(c));
	std::vector<Read> reads;
	scene_reads(reads, false);
	const D3D12_GPU_VIRTUAL_ADDRESS env_cb = update_env_constants(reads, false);
	const D3D12_GPU_VIRTUAL_ADDRESS geoms = s_scene.geom_base_buf ? s_scene.geom_base_buf->GetGPUVirtualAddress() : 0;
	ID3D12Device* dev = HW.pDevice->Native();

	RCache.OnFrameEnd();
	HW.pContext->ExecuteNative([=](dx12::Context::NativeRecorder& r) {
		r.Transition(pos, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
		for (const Read& rd : reads)
			r.Transition(rd.res, rd.state);
		if (use_sigma)
		{
#ifdef XR_NRD_SDK
			r.Transition(nrd_vz, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
			r.Transition(nrd_nr, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
			r.Transition(nrd_pen, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
			if (mv_res)
				r.Transition(mv_res, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
#endif
		}
		else
		{
			r.Transition(soft ? raw_res : out, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		}
		ID3D12GraphicsCommandList* l = r.List();
		l->SetDescriptorHeaps(1, &heap);
		l->SetComputeRootSignature(root);
		l->SetPipelineState(pso);
		l->SetComputeRoot32BitConstants(0, kConstants, consts.data(), 0);
		l->SetComputeRootShaderResourceView(1, tlas->GetGPUVirtualAddress());
		l->SetComputeRootDescriptorTable(2, uav);
		l->SetComputeRootDescriptorTable(3, pos_srv);
		l->SetComputeRootShaderResourceView(4, geoms);
		if (env_cb)
			l->SetComputeRootConstantBufferView(5, env_cb);
		l->Dispatch((w + 7) / 8, (h + 7) / 8, 1);

		if (use_sigma)
		{
#ifdef XR_NRD_SDK
			if (nrd_qheap)
				l->EndQuery(nrd_qheap, D3D12_QUERY_TYPE_TIMESTAMP, nrd_qslot * 2u);
			l->SetComputeRootSignature(nrd_root);
			D3D12_CPU_DESCRIPTOR_HANDLE cpu_base = nrd_cpu_heap->GetCPUDescriptorHandleForHeapStart();
			std::vector<dx12::Resource*> prev_uav;
			for (const auto& p : nrd_passes)
			{
				D3D12_RESOURCE_BARRIER uav_bars[4] = {};
				UINT n_uav_bars = 0;
				for (u32 i = 0; i < p.srv_n; ++i)
					r.Transition(p.srv_res[i], D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
				for (u32 i = 0; i < p.uav_n; ++i)
				{
					dx12::Resource* ur = p.uav_res[i];
					const bool already_uav = std::find(prev_uav.begin(), prev_uav.end(), ur) != prev_uav.end();
					r.Transition(ur, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
					if (already_uav)
					{
						uav_bars[n_uav_bars].Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
						uav_bars[n_uav_bars].UAV.pResource = ur->Native();
						n_uav_bars++;
					}
				}
				l = r.List();
				if (n_uav_bars)
					l->ResourceBarrier(n_uav_bars, uav_bars);
				prev_uav.assign(p.uav_res, p.uav_res + p.uav_n);

				l->SetPipelineState(p.pso);
				if (p.cb)
					l->SetComputeRootConstantBufferView(0, p.cb);
				if (p.srv_n)
				{
					D3D12_CPU_DESCRIPTOR_HANDLE sc;
					D3D12_GPU_DESCRIPTOR_HANDLE sg;
					if (r.AllocTempViews(p.srv_n, sc, sg))
					{
						for (u32 i = 0; i < p.srv_n; ++i)
						{
							D3D12_CPU_DESCRIPTOR_HANDLE src = { cpu_base.ptr + SIZE_T(p.srv_slots[i] * 2u) * nrd_cpu_inc };
							D3D12_CPU_DESCRIPTOR_HANDLE dst = { sc.ptr + SIZE_T(i) * dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV) };
							dev->CopyDescriptorsSimple(1, dst, src, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
						}
						l->SetComputeRootDescriptorTable(1, sg);
					}
				}
				if (p.uav_n)
				{
					D3D12_CPU_DESCRIPTOR_HANDLE uc;
					D3D12_GPU_DESCRIPTOR_HANDLE ug;
					if (r.AllocTempViews(p.uav_n, uc, ug))
					{
						for (u32 i = 0; i < p.uav_n; ++i)
						{
							D3D12_CPU_DESCRIPTOR_HANDLE src = { cpu_base.ptr + SIZE_T(p.uav_slots[i] * 2u + 1u) * nrd_cpu_inc };
							D3D12_CPU_DESCRIPTOR_HANDLE dst = { uc.ptr + SIZE_T(i) * dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV) };
							dev->CopyDescriptorsSimple(1, dst, src, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
						}
						l->SetComputeRootDescriptorTable(2, ug);
					}
				}
				l->Dispatch(p.gw, p.gh, 1);
			}
			if (nrd_qheap && nrd_qread)
			{
				l->EndQuery(nrd_qheap, D3D12_QUERY_TYPE_TIMESTAMP, nrd_qslot * 2u + 1u);
				l->ResolveQueryData(nrd_qheap, D3D12_QUERY_TYPE_TIMESTAMP, nrd_qslot * 2u, 2u, nrd_qread, u64(nrd_qslot) * 16u);
			}
#endif
		}
		else if (soft)
		{
			r.Transition(raw_res, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
			r.Transition(hist_curr, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
			r.Transition(hist_prev, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
			if (mv_res)
				r.Transition(mv_res, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
			l = r.List(); // flush barriers before temporal pass
			l->SetPipelineState(temp_pso);
			l->SetComputeRoot32BitConstants(0, kConstants, t_consts.data(), 0);
			l->SetComputeRootDescriptorTable(2, hist_uav);
			l->Dispatch((w + 7) / 8, (h + 7) / 8, 1);

			r.Transition(hist_curr, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
			r.Transition(out, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
			l = r.List(); // flush barriers before spatial pass
			l->SetPipelineState(spat_pso);
			l->SetComputeRoot32BitConstants(0, kConstants, s_consts.data(), 0);
			l->SetComputeRootDescriptorTable(2, uav);
			l->Dispatch((w + 7) / 8, (h + 7) / 8, 1);
		}
	});
	RCache.OnFrameEnd();

	if (soft)
	{
		s_sun_prev_vp = Device.mFullTransform;
		s_sun_prev_view = Device.mView;
		s_sun_prev_proj = Device.mProject;
		s_sun_prev_cam_pos = Device.vCameraPosition;
		s_sun_prev_cam_dir = Device.vCameraDirection;
		s_sun_prev_dir = to_sun;
		s_sun_prev_angle = ps_rtx_sun_angle;
		s_sun_last_frame = Device.dwFrame;
		s_sun_hist_reset = false;
		if (!use_sigma)
			s_sun_hist_idx ^= 1u;
	}
	s_sun_prev_soft = soft ? 1 : 0;
	s_sun_prev_denoiser = use_sigma ? 1 : 0;
	s_sun_sigma_used = use_sigma;
	s_sun_active = true;
}

//-------------------------------------------------------------------------------------------------------------------
// Glossy RT reflections replacing SSS SSR:
// rt_reflections.hlsl -> rt_refl_temporal.hlsl -> rt_refl_spatial.hlsl -> $user$rtx_refl (full res sRGB tonemapped)

namespace
{
	const char* kReflTexName = "$user$rtx_refl";
	ID3D12PipelineState* s_refl_pso = nullptr;
	bool s_refl_failed = false;
	ID3D12PipelineState* s_refl_temp_pso = nullptr;
	bool s_refl_temp_failed = false;
	ID3D12PipelineState* s_refl_spat_pso = nullptr;
	bool s_refl_spat_failed = false;

	ID3DTexture2D* s_refl_out = nullptr;
	ref_texture s_refl_tex;
	D3D12_CPU_DESCRIPTOR_HANDLE s_refl_out_uav_cpu = {};
	D3D12_GPU_DESCRIPTOR_HANDLE s_refl_out_uav_gpu = {};
	bool s_refl_out_uav_alloc = false;
	u32 s_refl_full_w = 0, s_refl_full_h = 0;

	ID3DTexture2D* s_refl_raw = nullptr;
	D3D12_CPU_DESCRIPTOR_HANDLE s_refl_raw_uav_cpu = {};
	D3D12_GPU_DESCRIPTOR_HANDLE s_refl_raw_uav_gpu = {};
	StaticView s_refl_raw_srv = {};
	bool s_refl_raw_alloc = false;
	ID3DTexture2D* s_refl_hist[2] = {};
	D3D12_CPU_DESCRIPTOR_HANDLE s_refl_hist_uav_cpu[2] = {};
	D3D12_GPU_DESCRIPTOR_HANDLE s_refl_hist_uav_gpu[2] = {};
	StaticView s_refl_hist_srv[2] = {};
	bool s_refl_hist_alloc = false;
	u32 s_refl_rw = 0, s_refl_rh = 0;

	// 8-byte GPU counter [traced, total] + CPU zero/readback buffers (ring of kRing frames)
	ID3D12Resource* s_refl_stat_buf = nullptr;
	ID3D12Resource* s_refl_stat_zero = nullptr;
	ID3D12Resource* s_refl_stat_rb[Scene::kRing] = {};
	StaticView s_refl_stat_uav = {};
	bool s_refl_stat_alloc = false;
	ID3D12QueryHeap* s_refl_qheap = nullptr;
	ID3D12Resource* s_refl_qread = nullptr;
	u64 s_refl_qfreq = 0;

	u32 s_refl_hist_idx = 0;
	u32 s_refl_frame = 0;
	u32 s_refl_last_frame = 0;
	bool s_refl_hist_reset = true;
	bool s_refl_active = false;
	Fmatrix s_refl_prev_vp = Fidentity;
	Fvector s_refl_prev_pos = { 0.f, 0.f, 0.f };
	Fvector s_refl_prev_dir = { 0.f, 0.f, 1.f };

	bool ensure_cached_srv(dx12::Resource* res, StaticView& view, bool& alloc, ID3D12Resource*& cached_res)
	{
		if (!res || !res->Native())
			return false;
		if (!alloc)
		{
			if (!alloc_view(view))
				return false;
			alloc = true;
		}
		if (cached_res == res->Native())
			return true;
		if (cached_res)
			HW.pDevice->WaitIdle();
		D3D12_SHADER_RESOURCE_VIEW_DESC d = {};
		d.Format = srv_format(res->Native()->GetDesc().Format);
		d.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
		d.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
		d.Texture2D.MipLevels = 1;
		HW.pDevice->Native()->CreateShaderResourceView(res->Native(), &d, view.cpu);
		cached_res = res->Native();
		return true;
	}

	void release_refl_targets()
	{
		if (s_refl_tex._get())
			s_refl_tex->surface_set(nullptr);
		s_refl_tex = nullptr;
		safe_release(s_refl_out);
		safe_release(s_refl_raw);
		for (int i = 0; i < 2; ++i)
			safe_release(s_refl_hist[i]);
		s_refl_full_w = s_refl_full_h = 0;
		s_refl_rw = s_refl_rh = 0;
		s_refl_hist_reset = true;
	}

	void release_refl_all()
	{
		release_refl_targets();
		safe_release(s_refl_stat_buf);
		safe_release(s_refl_stat_zero);
		for (UINT i = 0; i < Scene::kRing; ++i)
			safe_release(s_refl_stat_rb[i]);
		safe_release(s_refl_qheap);
		safe_release(s_refl_qread);
		s_refl_qfreq = 0;
		s_dyn_stats.refl_ms[0] = s_dyn_stats.refl_ms[1] = s_dyn_stats.refl_ms[2] = 0.f;
		if (HW.pContext)
		{
			if (s_refl_out_uav_alloc) HW.pContext->FreeStaticDescriptor(s_refl_out_uav_cpu);
			if (s_refl_raw_alloc) { HW.pContext->FreeStaticDescriptor(s_refl_raw_uav_cpu); HW.pContext->FreeStaticDescriptor(s_refl_raw_srv.cpu); }
			if (s_refl_hist_alloc)
			{
				for (int i = 0; i < 2; ++i)
				{
					HW.pContext->FreeStaticDescriptor(s_refl_hist_uav_cpu[i]);
					HW.pContext->FreeStaticDescriptor(s_refl_hist_srv[i].cpu);
				}
			}
			if (s_refl_stat_alloc) HW.pContext->FreeStaticDescriptor(s_refl_stat_uav.cpu);
		}
		s_refl_out_uav_alloc = false;
		s_refl_raw_alloc = false;
		s_refl_hist_alloc = false;
		s_refl_stat_alloc = false;
		s_refl_active = false;
		s_refl_last_frame = 0;
		s_refl_frame = 0;
	}

	bool ensure_refl_resources(u32 fw, u32 fh, u32 rw, u32 rh)
	{
		ID3D12Device* dev = HW.pDevice->Native();
		if (s_refl_out && s_refl_full_w == fw && s_refl_full_h == fh &&
		    s_refl_raw && s_refl_rw == rw && s_refl_rh == rh)
			return true;

		if (s_refl_out || s_refl_raw)
			HW.pDevice->WaitIdle();

		const bool full_changed = (!s_refl_out || s_refl_full_w != fw || s_refl_full_h != fh);
		if (full_changed)
		{
			if (s_refl_tex._get())
				s_refl_tex->surface_set(nullptr);
			s_refl_tex = nullptr;
			safe_release(s_refl_out);
			if (!s_refl_out_uav_alloc && !HW.pContext->AllocStaticDescriptor(&s_refl_out_uav_cpu, &s_refl_out_uav_gpu))
				return false;
			s_refl_out_uav_alloc = true;

			D3D11_TEXTURE2D_DESC d = {};
			d.Width = fw; d.Height = fh; d.MipLevels = d.ArraySize = 1;
			d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
			d.SampleDesc.Count = 1; d.Usage = D3D11_USAGE_DEFAULT;
			d.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
			if (FAILED(HW.pDevice->CreateTexture2D(&d, nullptr, &s_refl_out)))
				return false;
			D3D12_UNORDERED_ACCESS_VIEW_DESC u = {};
			u.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
			u.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
			dev->CreateUnorderedAccessView(s_refl_out->Native(), nullptr, &u, s_refl_out_uav_cpu);
			s_refl_tex = DEV->_CreateTexture(kReflTexName);
			s_refl_tex->surface_set(s_refl_out);
			s_refl_full_w = fw; s_refl_full_h = fh;
		}

		if (!s_refl_raw || s_refl_rw != rw || s_refl_rh != rh)
		{
			safe_release(s_refl_raw);
			for (int i = 0; i < 2; ++i)
				safe_release(s_refl_hist[i]);
			if (!s_refl_raw_alloc)
			{
				if (!HW.pContext->AllocStaticDescriptor(&s_refl_raw_uav_cpu, &s_refl_raw_uav_gpu) || !alloc_view(s_refl_raw_srv))
					return false;
				s_refl_raw_alloc = true;
			}
			if (!s_refl_hist_alloc)
			{
				for (int i = 0; i < 2; ++i)
				{
					if (!HW.pContext->AllocStaticDescriptor(&s_refl_hist_uav_cpu[i], &s_refl_hist_uav_gpu[i]) ||
					    !alloc_view(s_refl_hist_srv[i]))
						return false;
				}
				s_refl_hist_alloc = true;
			}
			auto make_rgba16f = [&](ID3DTexture2D*& tex, D3D12_CPU_DESCRIPTOR_HANDLE uav_c, D3D12_CPU_DESCRIPTOR_HANDLE srv_c) -> bool {
				D3D11_TEXTURE2D_DESC d = {};
				d.Width = rw; d.Height = rh; d.MipLevels = d.ArraySize = 1;
				d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
				d.SampleDesc.Count = 1; d.Usage = D3D11_USAGE_DEFAULT;
				d.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
				if (FAILED(HW.pDevice->CreateTexture2D(&d, nullptr, &tex)))
					return false;
				D3D12_UNORDERED_ACCESS_VIEW_DESC u = {};
				u.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
				u.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
				dev->CreateUnorderedAccessView(tex->Native(), nullptr, &u, uav_c);
				D3D12_SHADER_RESOURCE_VIEW_DESC s = {};
				s.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
				s.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
				s.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
				s.Texture2D.MipLevels = 1;
				dev->CreateShaderResourceView(tex->Native(), &s, srv_c);
				return true;
			};
			if (!make_rgba16f(s_refl_raw, s_refl_raw_uav_cpu, s_refl_raw_srv.cpu) ||
			    !make_rgba16f(s_refl_hist[0], s_refl_hist_uav_cpu[0], s_refl_hist_srv[0].cpu) ||
			    !make_rgba16f(s_refl_hist[1], s_refl_hist_uav_cpu[1], s_refl_hist_srv[1].cpu))
			{
				release_refl_targets();
				return false;
			}
			s_refl_rw = rw; s_refl_rh = rh;
			s_refl_hist_reset = true;
		}

		if (!s_refl_stat_buf)
		{
			s_refl_stat_buf = create_buffer(64, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COMMON);
			s_refl_stat_zero = create_buffer(64, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ);
			if (!s_refl_stat_buf || !s_refl_stat_zero)
				return false;
			void* zp = nullptr;
			if (SUCCEEDED(s_refl_stat_zero->Map(0, nullptr, &zp)))
			{
				memset(zp, 0, 64);
				s_refl_stat_zero->Unmap(0, nullptr);
			}
			for (UINT i = 0; i < Scene::kRing; ++i)
			{
				s_refl_stat_rb[i] = create_buffer(64, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST);
				if (!s_refl_stat_rb[i])
					return false;
			}
			if (!s_refl_stat_alloc && !alloc_view(s_refl_stat_uav))
				return false;
			s_refl_stat_alloc = true;
			D3D12_UNORDERED_ACCESS_VIEW_DESC su = {};
			su.Format = DXGI_FORMAT_R32_TYPELESS;
			su.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
			su.Buffer.NumElements = 2;
			su.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;
			dev->CreateUnorderedAccessView(s_refl_stat_buf, nullptr, &su, s_refl_stat_uav.cpu);
		}
		if (!s_refl_qheap)
		{
			D3D12_QUERY_HEAP_DESC qd = {};
			qd.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
			qd.Count = Scene::kRing * 4u;
			if (SUCCEEDED(dev->CreateQueryHeap(&qd, IID_PPV_ARGS(&s_refl_qheap))))
			{
				s_refl_qread = create_buffer(u64(Scene::kRing) * 32u, D3D12_HEAP_TYPE_READBACK,
				                             D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST);
				if (HW.pDevice->Queue())
					HW.pDevice->Queue()->GetTimestampFrequency(&s_refl_qfreq);
			}
		}
		return true;
	}
}

// RTX: the SSFX screen space shadows (sun: ssfx_sss, lamps: ssfx_sss_ext) step aside for the RT shadows of this
// frame; rt_sun 0 / rt_lights 0 / rt_enable 0 bring them back
bool sun_will_run()
{
	return ps_rtx_enable != 0 && ps_rtx_sun != 0 && s_scene.ready && s_scene.tlas != nullptr && !Device.m_SecondViewport.IsSVPFrame();
}

bool lights_will_run()
{
	return ps_rtx_enable != 0 && ps_rtx_lights != 0 && s_scene.ready && s_scene.tlas != nullptr && !Device.m_SecondViewport.IsSVPFrame();
}

bool ao_will_run()
{
	return ps_rtx_enable != 0 && ps_rtx_ao != 0 && s_scene.ready && s_scene.tlas != nullptr && !Device.m_SecondViewport.IsSVPFrame();
}

bool gi_will_run()
{
	return ps_rtx_enable != 0 && ps_rtx_gi != 0 && s_scene.ready && s_scene.tlas != nullptr && !Device.m_SecondViewport.IsSVPFrame();
}

bool refl_will_run()
{
	return ps_rtx_enable != 0 && ps_rtx_refl != 0 && s_scene.ready && s_scene.tlas != nullptr;
}

bool refl_active()
{
	return s_refl_active;
}

bool reflections(CRenderTarget* t)
{
	s_refl_active = false;
	if (!t || Device.m_SecondViewport.IsSVPFrame())
		return false;
	if (!ps_rtx_enable || !ps_rtx_refl || !s_scene.ready || !s_scene.tlas)
	{
		s_refl_hist_reset = true;
		return false;
	}
	if (!check_device() ||
	    !create_pipeline(L"rt_reflections.hlsl", s_refl_pso, s_refl_failed) ||
	    !create_pipeline(L"rt_refl_temporal.hlsl", s_refl_temp_pso, s_refl_temp_failed) ||
	    !create_pipeline(L"rt_refl_spatial.hlsl", s_refl_spat_pso, s_refl_spat_failed))
		return false;

	update_frame_scene();

	auto surf_ptr = [](CRT* rt) -> dx12::Resource* {
		dx12::Resource* r = rt && rt->pTexture ? rt->pTexture->surface_get() : nullptr;
		if (r)
			r->Release();
		return r;
	};
	CRT* position = t->rt_Position._get();
	dx12::Resource* pos_res = surf_ptr(position);
	dx12::Resource* col_res = surf_ptr(t->rt_Color._get());
	dx12::Resource* mv_res = surf_ptr(t->rt_ssfx_motion_vectors._get());
	if (!position || !pos_res || !col_res)
		return false;

	const u32 fw = position->dwWidth;
	const u32 fh = position->dwHeight;
	const u32 scale = (ps_rtx_refl_half && !rr_full()) ? 2u : 1u;
	const u32 rw = (fw + scale - 1u) / scale;
	const u32 rh = (fh + scale - 1u) / scale;

	if (!ensure_position_srv(pos_res) ||
	    !ensure_gbuf_color_srv(col_res) ||
	    !ensure_refl_resources(fw, fh, rw, rh))
		return false;

	const u32 skip_flags =
		((ps_rtx_refl_intensity <= 1e-4f || ps_rtx_refl_metal <= -0.999f) ? 1u : 0u) |
		((ps_rtx_refl_weapon <= 1e-4f || ps_rtx_refl_weapon_metal <= -0.999f) ? 2u : 0u);

	const bool has_mv = mv_res && RImplementation.o.ssfx_motionvectors && ensure_mv_srv(mv_res);
	const u32 rb_slot = s_refl_frame % Scene::kRing;
	if (s_refl_frame >= Scene::kRing && s_refl_stat_rb[rb_slot])
	{
		void* rp = nullptr;
		D3D12_RANGE rr = { 0, 8 };
		if (SUCCEEDED(s_refl_stat_rb[rb_slot]->Map(0, &rr, &rp)) && rp)
		{
			const u32* counts = static_cast<const u32*>(rp);
			s_dyn_stats.refl_traced = counts[0];
			s_dyn_stats.refl_total = counts[1];
			D3D12_RANGE empty = { 0, 0 };
			s_refl_stat_rb[rb_slot]->Unmap(0, &empty);
		}
	}
	if (s_refl_frame >= Scene::kRing && s_refl_qread && s_refl_qfreq)
	{
		void* qp = nullptr;
		const SIZE_T off = SIZE_T(rb_slot) * 32u;
		D3D12_RANGE qr = { off, off + 32u };
		if (SUCCEEDED(s_refl_qread->Map(0, &qr, &qp)) && qp)
		{
			const u64* ts = reinterpret_cast<const u64*>(static_cast<const u8*>(qp) + off);
			for (int k = 0; k < 3; ++k)
				if (ts[k + 1] > ts[k])
					s_dyn_stats.refl_ms[k] = float(double(ts[k + 1] - ts[k]) * 1000.0 / double(s_refl_qfreq));
			D3D12_RANGE empty = { 0, 0 };
			s_refl_qread->Unmap(0, &empty);
		}
	}

	const u32 frame_idx = s_refl_frame++;
	const u32 max_gap = u32(_max(2, int(Device.m_SecondViewport.GetSVPFrameDelay()) + 1));
	const bool reset = s_refl_hist_reset || Device.dwPrecacheFrame != 0 ||
	                   s_refl_last_frame == 0 || (Device.dwFrame - s_refl_last_frame > max_gap) ||
	                   Device.vCameraPosition.distance_to(s_refl_prev_pos) > 5.0f ||
	                   Device.vCameraDirection.dotproduct(s_refl_prev_dir) < 0.7f;

	std::array<float, kConstants> rc = {};
	common_constants(rc.data(), rw, rh, frame_idx);
	u32* rcu = reinterpret_cast<u32*>(rc.data());
	rcu[27] = fw;
	rcu[28] = fh;
	rcu[29] = scale;
	rcu[30] = s_gbuf_col_srv.index;
	rcu[31] = has_mv ? s_mv_srv.index : 0xFFFFFFFFu;
	const Fmatrix& v = Device.mView;
	// The HUD shares the world view, but is rasterized with its own projection and FOV.
	const float hud_clip_x = Device.mProject._11 / Device.mProjectHud._11;
	const float hud_clip_y = Device.mProject._22 / Device.mProjectHud._22;
	const float view[12] = { v._11, v._12, v._13, hud_clip_x, v._21, v._22, v._23, hud_clip_y, v._31, v._32, v._33, 0.f };
	memcpy(rc.data() + 32, view, sizeof(view));
	rcu[43] = s_refl_stat_uav.index;
	rc[44] = ps_rtx_refl_max_roughness;
	rc[45] = ps_rtx_refl_smooth;
	rc[46] = ps_rtx_refl_weapon_smooth;
	rcu[47] = skip_flags;

	const u32 curr_idx = s_refl_hist_idx & 1u;
	const u32 prev_idx = curr_idx ^ 1u;

	std::array<float, kConstants> tc = {};
	{
		using namespace DirectX;
		const XMMATRIX inv_vp = XMLoadFloat4x4(reinterpret_cast<const XMFLOAT4X4*>(rc.data()));
		const XMVECTOR cam = XMVectorSet(Device.vCameraPosition.x, Device.vCameraPosition.y, Device.vCameraPosition.z, 0.f);
		const XMVECTOR cdir = XMVectorSet(Device.vCameraDirection.x, Device.vCameraDirection.y, Device.vCameraDirection.z, 0.f);
		auto ray_z1 = [&](float ndc_x, float ndc_y) {
			XMVECTOR p = XMVector4Transform(XMVectorSet(ndc_x, ndc_y, 1.f, 1.f), inv_vp);
			p = XMVectorScale(p, 1.f / XMVectorGetW(p));
			const XMVECTOR d = XMVector3Normalize(XMVectorSubtract(p, cam));
			float cv = XMVectorGetX(XMVector3Dot(d, cdir));
			if (fabsf(cv) < 1e-4f)
				cv = cv >= 0.f ? 1e-4f : -1e-4f;
			return XMVectorScale(d, 1.f / cv);
		};
		const XMVECTOR tl = ray_z1(-1.f, 1.f);
		const XMVECTOR dx = XMVectorSubtract(ray_z1(1.f, 1.f), tl);
		const XMVECTOR dy = XMVectorSubtract(ray_z1(-1.f, -1.f), tl);
		memcpy(tc.data(), &s_refl_prev_vp, sizeof(Fmatrix));
		tc[16] = Device.vCameraPosition.x; tc[17] = Device.vCameraPosition.y; tc[18] = Device.vCameraPosition.z;
		tc[19] = rc[19];
		u32* tu = reinterpret_cast<u32*>(tc.data());
		tu[20] = rw; tu[21] = rh; tu[22] = (reset || rr_raw()) ? 1u : 0u; tu[23] = has_mv ? 1u : 0u;
		XMStoreFloat3(reinterpret_cast<XMFLOAT3*>(tc.data() + 24), tl);
		tu[27] = s_refl_raw_srv.index;
		XMStoreFloat3(reinterpret_cast<XMFLOAT3*>(tc.data() + 28), dx);
		tu[31] = s_refl_hist_srv[prev_idx].index;
		XMStoreFloat3(reinterpret_cast<XMFLOAT3*>(tc.data() + 32), dy);
		tu[35] = has_mv ? s_mv_srv.index : 0u;
		tu[36] = s_gbuf_col_srv.index;
		tu[37] = fw; tu[38] = fh; tu[39] = scale;
		tc[40] = ps_rtx_refl_smooth;
		tc[41] = ps_rtx_refl_weapon_smooth;
	}

	std::array<float, kConstants> sc = {};
	{
		u32* su = reinterpret_cast<u32*>(sc.data());
		su[0] = fw; su[1] = fh; su[2] = rw; su[3] = rh;
		su[4] = s_refl_hist_srv[curr_idx].index;
		su[5] = s_gbuf_col_srv.index;
		su[6] = scale;
		su[7] = has_mv ? s_mv_srv.index : 0xFFFFFFFFu;
		sc[8] = rc[19];
		sc[9] = ps_rtx_refl_max_roughness;
		sc[10] = ps_rtx_refl_smooth;
		sc[11] = ps_rtx_refl_weapon_smooth;
		su[12] = skip_flags | (rr_raw() ? 4u : 0u); // RTX: 4: DLSS RR, no spatial filter
	}

	std::vector<Read> reads;
	scene_reads(reads, true);
	const D3D12_RESOURCE_STATES srv_state = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
	const D3D12_RESOURCE_STATES both_srv = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
	const D3D12_GPU_VIRTUAL_ADDRESS env_va = update_env_constants(reads, true);
	if (!env_va)
		return false;

	reads.push_back({ pos_res, both_srv });
	reads.push_back({ col_res, both_srv });
	if (has_mv)
		reads.push_back({ mv_res, both_srv });

	dx12::Resource* out_res = s_refl_out;
	dx12::Resource* raw_res = s_refl_raw;
	dx12::Resource* hist_curr = s_refl_hist[curr_idx];
	dx12::Resource* hist_prev = s_refl_hist[prev_idx];
	ID3D12Resource* stat_buf = s_refl_stat_buf;
	ID3D12Resource* stat_zero = s_refl_stat_zero;
	ID3D12Resource* stat_rb = s_refl_stat_rb[rb_slot];

	ID3D12PipelineState* pso_refl = s_refl_pso;
	ID3D12PipelineState* pso_temp = s_refl_temp_pso;
	ID3D12PipelineState* pso_spat = s_refl_spat_pso;
	ID3D12RootSignature* root = s_root;
	ID3D12Resource* tlas = s_scene.tlas;
	ID3D12DescriptorHeap* heap = HW.pContext->ShaderVisibleHeap();
	const D3D12_GPU_VIRTUAL_ADDRESS geom_va = s_scene.geom_base_buf ? s_scene.geom_base_buf->GetGPUVirtualAddress() : 0;
	D3D12_GPU_DESCRIPTOR_HANDLE pos_gpu = s_pos_gpu;
	D3D12_GPU_DESCRIPTOR_HANDLE raw_uav = s_refl_raw_uav_gpu;
	D3D12_GPU_DESCRIPTOR_HANDLE hist_uav = s_refl_hist_uav_gpu[curr_idx];
	D3D12_GPU_DESCRIPTOR_HANDLE out_uav = s_refl_out_uav_gpu;

	ID3D12QueryHeap* refl_qheap = s_refl_qheap;
	ID3D12Resource* refl_qread = s_refl_qread;
	const u32 q_base = rb_slot * 4u;

	RCache.OnFrameEnd();
	HW.pContext->ExecuteNative([=](dx12::Context::NativeRecorder& r) {
		for (const Read& x : reads)
			r.Transition(x.res, x.state);
		r.Transition(raw_res, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		ID3D12GraphicsCommandList* l = r.List();
		if (refl_qheap)
			l->EndQuery(refl_qheap, D3D12_QUERY_TYPE_TIMESTAMP, q_base + 0u);
		l->CopyBufferRegion(stat_buf, 0, stat_zero, 0, 8);
		D3D12_RESOURCE_BARRIER sb = {};
		sb.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
		sb.Transition = { stat_buf, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS };
		l->ResourceBarrier(1, &sb);

		l->SetDescriptorHeaps(1, &heap);
		l->SetComputeRootSignature(root);
		l->SetPipelineState(pso_refl);
		l->SetComputeRoot32BitConstants(0, kConstants, rc.data(), 0);
		l->SetComputeRootShaderResourceView(1, tlas->GetGPUVirtualAddress());
		l->SetComputeRootDescriptorTable(2, raw_uav);
		l->SetComputeRootDescriptorTable(3, pos_gpu);
		l->SetComputeRootShaderResourceView(4, geom_va);
		l->SetComputeRootConstantBufferView(5, env_va);
		l->Dispatch((rw + 7) / 8, (rh + 7) / 8, 1);
		if (refl_qheap)
			l->EndQuery(refl_qheap, D3D12_QUERY_TYPE_TIMESTAMP, q_base + 1u);

		sb.Transition = { stat_buf, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE };
		l->ResourceBarrier(1, &sb);
		l->CopyBufferRegion(stat_rb, 0, stat_buf, 0, 8);
		sb.Transition = { stat_buf, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COPY_DEST };
		l->ResourceBarrier(1, &sb);

		r.Transition(raw_res, srv_state);
		r.Transition(hist_curr, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		r.Transition(hist_prev, srv_state);
		l = r.List();
		l->SetPipelineState(pso_temp);
		l->SetComputeRoot32BitConstants(0, kConstants, tc.data(), 0);
		l->SetComputeRootDescriptorTable(2, hist_uav);
		l->Dispatch((rw + 7) / 8, (rh + 7) / 8, 1);
		if (refl_qheap)
			l->EndQuery(refl_qheap, D3D12_QUERY_TYPE_TIMESTAMP, q_base + 2u);

		r.Transition(hist_curr, srv_state);
		r.Transition(out_res, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		l = r.List();
		l->SetPipelineState(pso_spat);
		l->SetComputeRoot32BitConstants(0, kConstants, sc.data(), 0);
		l->SetComputeRootDescriptorTable(2, out_uav);
		l->Dispatch((fw + 7) / 8, (fh + 7) / 8, 1);
		if (refl_qheap)
		{
			l->EndQuery(refl_qheap, D3D12_QUERY_TYPE_TIMESTAMP, q_base + 3u);
			if (refl_qread)
				l->ResolveQueryData(refl_qheap, D3D12_QUERY_TYPE_TIMESTAMP, q_base, 4u, refl_qread, u64(rb_slot) * 32u);
		}

		r.Transition(out_res, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
	});
	RCache.OnFrameEnd();

	s_refl_prev_vp = Device.mFullTransform;
	s_refl_prev_pos = Device.vCameraPosition;
	s_refl_prev_dir = Device.vCameraDirection;
	s_refl_last_frame = Device.dwFrame;
	s_refl_hist_reset = false;
	s_refl_hist_idx ^= 1u;
	s_refl_active = true;
	s_dyn_stats.refl_ssr_skipped++;
	return true;
}

//-------------------------------------------------------------------------------------------------------------------
// RTX: water reflections. The SSS water SSR pass (ssfx_water_ssr.ps over the water geometry) is replaced by:
// the same geometry rasterized with the patched shader into $user$rtx_water_gb (world normal xz, view depth, 1),
// rt_water_refl.hlsl tracing one mirror ray per water pixel into $user$rtx_water (linear HDR), and the patched
// ssfx_water.ps reading it in place of its SSR textures. Waves, Fresnel, turbidity, caustics and fog stay SSS's.

namespace
{
	const char* kWaterGbName = "$user$rtx_water_gb";
	const char* kWaterTexName = "$user$rtx_water";
	ID3D12PipelineState* s_water_pso = nullptr;
	bool s_water_failed = false;
	ref_rt s_water_gb;
	StaticView s_water_gb_srv = {};
	bool s_water_gb_srv_alloc = false;
	ID3D12Resource* s_water_gb_cached = nullptr;
	ID3DTexture2D* s_water_out = nullptr;
	ref_texture s_water_tex;
	D3D12_CPU_DESCRIPTOR_HANDLE s_water_out_uav_cpu = {};
	D3D12_GPU_DESCRIPTOR_HANDLE s_water_out_uav_gpu = {};
	bool s_water_out_uav_alloc = false;
	u32 s_water_fw = 0, s_water_fh = 0, s_water_rw = 0, s_water_rh = 0;
	ID3D12Resource* s_water_stat_buf = nullptr;
	ID3D12Resource* s_water_stat_zero = nullptr;
	ID3D12Resource* s_water_stat_rb[Scene::kRing] = {};
	StaticView s_water_stat_uav = {};
	bool s_water_stat_alloc = false;
	ID3D12QueryHeap* s_water_qheap = nullptr;
	ID3D12Resource* s_water_qread = nullptr;
	u64 s_water_qfreq = 0;
	u32 s_water_frame = 0;
	bool s_water_on = false;    // rtx_water.x: the water passes of this frame take the RT path
	u32 s_water_frames = 0;     // frames the RT path ran (rt_stats)
	u32 s_water_traced = 0;     // water pixels traced in the last read back frame
	u32 s_water_dispatched = 0; // pixels dispatched per frame
	float s_water_ms = 0.f;

	void release_water_targets()
	{
		if (s_water_tex._get())
			s_water_tex->surface_set(nullptr);
		s_water_tex = nullptr;
		safe_release(s_water_out);
		s_water_gb = nullptr;
		s_water_gb_cached = nullptr;
		s_water_fw = s_water_fh = s_water_rw = s_water_rh = 0;
	}

	void release_water_all()
	{
		release_water_targets();
		safe_release(s_water_stat_buf);
		safe_release(s_water_stat_zero);
		for (UINT i = 0; i < Scene::kRing; ++i)
			safe_release(s_water_stat_rb[i]);
		safe_release(s_water_qheap);
		safe_release(s_water_qread);
		s_water_qfreq = 0;
		if (HW.pContext)
		{
			if (s_water_gb_srv_alloc) HW.pContext->FreeStaticDescriptor(s_water_gb_srv.cpu);
			if (s_water_out_uav_alloc) HW.pContext->FreeStaticDescriptor(s_water_out_uav_cpu);
			if (s_water_stat_alloc) HW.pContext->FreeStaticDescriptor(s_water_stat_uav.cpu);
		}
		s_water_gb_srv_alloc = s_water_out_uav_alloc = s_water_stat_alloc = false;
		s_water_on = false;
		s_water_frame = 0;
	}

	bool ensure_water_resources(u32 fw, u32 fh, u32 rw, u32 rh)
	{
		ID3D12Device* dev = HW.pDevice->Native();
		if (s_water_gb._get() && s_water_out && s_water_fw == fw && s_water_fh == fh && s_water_rw == rw && s_water_rh == rh)
			return true;
		if (s_water_gb._get() || s_water_out)
			HW.pDevice->WaitIdle(); // the views are rewritten: no frame may still use them
		release_water_targets();

		s_water_gb.create(kWaterGbName, fw, fh, D3DFMT_A32B32G32R32F);
		if (!s_water_gb._get() || !s_water_gb->pRT)
		{
			Msg("! RTX: water: can't create %s", kWaterGbName);
			release_water_targets();
			return false;
		}

		if (!s_water_out_uav_alloc)
		{
			if (!HW.pContext->AllocStaticDescriptor(&s_water_out_uav_cpu, &s_water_out_uav_gpu))
				return false;
			s_water_out_uav_alloc = true;
		}
		D3D11_TEXTURE2D_DESC d = {};
		d.Width = rw; d.Height = rh; d.MipLevels = d.ArraySize = 1;
		d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
		d.SampleDesc.Count = 1; d.Usage = D3D11_USAGE_DEFAULT;
		d.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
		if (FAILED(HW.pDevice->CreateTexture2D(&d, nullptr, &s_water_out)))
		{
			release_water_targets();
			return false;
		}
		D3D12_UNORDERED_ACCESS_VIEW_DESC u = {};
		u.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
		u.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
		dev->CreateUnorderedAccessView(s_water_out->Native(), nullptr, &u, s_water_out_uav_cpu);
		s_water_tex = DEV->_CreateTexture(kWaterTexName);
		s_water_tex->surface_set(s_water_out);
		s_water_fw = fw; s_water_fh = fh; s_water_rw = rw; s_water_rh = rh;

		if (!s_water_stat_buf)
		{
			s_water_stat_buf = create_buffer(64, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COMMON);
			s_water_stat_zero = create_buffer(64, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ);
			if (!s_water_stat_buf || !s_water_stat_zero)
				return false;
			void* zp = nullptr;
			if (SUCCEEDED(s_water_stat_zero->Map(0, nullptr, &zp)))
			{
				memset(zp, 0, 64);
				s_water_stat_zero->Unmap(0, nullptr);
			}
			for (UINT i = 0; i < Scene::kRing; ++i)
			{
				s_water_stat_rb[i] = create_buffer(64, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST);
				if (!s_water_stat_rb[i])
					return false;
			}
			if (!s_water_stat_alloc && !alloc_view(s_water_stat_uav))
				return false;
			s_water_stat_alloc = true;
			D3D12_UNORDERED_ACCESS_VIEW_DESC su = {};
			su.Format = DXGI_FORMAT_R32_TYPELESS;
			su.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
			su.Buffer.NumElements = 2;
			su.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;
			dev->CreateUnorderedAccessView(s_water_stat_buf, nullptr, &su, s_water_stat_uav.cpu);
		}
		if (!s_water_qheap)
		{
			D3D12_QUERY_HEAP_DESC qd = {};
			qd.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
			qd.Count = Scene::kRing * 2u;
			if (SUCCEEDED(dev->CreateQueryHeap(&qd, IID_PPV_ARGS(&s_water_qheap))))
			{
				s_water_qread = create_buffer(u64(Scene::kRing) * 16u, D3D12_HEAP_TYPE_READBACK,
				                              D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST);
				if (HW.pDevice->Queue())
					HW.pDevice->Queue()->GetTimestampFrequency(&s_water_qfreq);
			}
		}
		return true;
	}
}

void water_reset()
{
	s_water_on = false;
}

bool water_begin(CRenderTarget* t)
{
	s_water_on = false;
	if (!t || Device.m_SecondViewport.IsSVPFrame())
		return false;
	if (!ps_rtx_enable || !ps_rtx_refl_water || !s_scene.ready || !s_scene.tlas)
		return false;
	if (!check_device() || !create_pipeline(L"rt_water_refl.hlsl", s_water_pso, s_water_failed))
		return false;
	CRT* position = t->rt_Position._get();
	if (!position)
		return false;
	const u32 fw = position->dwWidth;
	const u32 fh = position->dwHeight;
	const u32 scale = ps_rtx_refl_water_half ? 2u : 1u;
	if (!ensure_water_resources(fw, fh, (fw + scale - 1u) / scale, (fh + scale - 1u) / scale))
		return false;

	// The water surfaces' depth and normal: the caller draws the water geometry with the SSS water SSR shader, whose
	// patch writes them while rtx_water.x is 1. Depth tested against the scene, so hidden water isn't traced
	const FLOAT zero[4] = { 0.f, 0.f, 0.f, 0.f };
	HW.pContext->ClearRenderTargetView(s_water_gb->pRT, zero);
	t->u_setrt(s_water_gb, 0, 0, HW.pBaseZB);
	t->set_viewport_size(HW.pContext, float(fw), float(fh));
	s_water_on = true;
	return true;
}

bool water_trace(CRenderTarget* t)
{
	if (!s_water_on)
		return false;
	s_water_on = false;
	update_frame_scene();

	auto surf_ptr = [](CRT* rt) -> dx12::Resource* {
		dx12::Resource* r = rt && rt->pTexture ? rt->pTexture->surface_get() : nullptr;
		if (r)
			r->Release();
		return r;
	};
	dx12::Resource* gb_res = surf_ptr(s_water_gb._get());
	dx12::Resource* pos_res = surf_ptr(t->rt_Position._get());
	if (!gb_res || !pos_res || !s_water_out || !ensure_position_srv(pos_res) ||
	    !ensure_cached_srv(gb_res, s_water_gb_srv, s_water_gb_srv_alloc, s_water_gb_cached))
		return false;

	const u32 rb_slot = s_water_frame % Scene::kRing;
	if (s_water_frame >= Scene::kRing)
	{
		void* rp = nullptr;
		D3D12_RANGE rr = { 0, 8 };
		if (s_water_stat_rb[rb_slot] && SUCCEEDED(s_water_stat_rb[rb_slot]->Map(0, &rr, &rp)) && rp)
		{
			s_water_traced = static_cast<const u32*>(rp)[0];
			D3D12_RANGE empty = { 0, 0 };
			s_water_stat_rb[rb_slot]->Unmap(0, &empty);
		}
		void* qp = nullptr;
		const SIZE_T off = SIZE_T(rb_slot) * 16u;
		D3D12_RANGE qr = { off, off + 16u };
		if (s_water_qread && s_water_qfreq && SUCCEEDED(s_water_qread->Map(0, &qr, &qp)) && qp)
		{
			const u64* ts = reinterpret_cast<const u64*>(static_cast<const u8*>(qp) + off);
			if (ts[1] > ts[0])
				s_water_ms = float(double(ts[1] - ts[0]) * 1000.0 / double(s_water_qfreq));
			D3D12_RANGE empty = { 0, 0 };
			s_water_qread->Unmap(0, &empty);
		}
	}
	const u32 frame_idx = s_water_frame++;

	const u32 rw = s_water_rw, rh = s_water_rh;
	std::array<float, kConstants> rc = {};
	common_constants(rc.data(), rw, rh, frame_idx);
	u32* rcu = reinterpret_cast<u32*>(rc.data());
	rcu[27] = s_water_fw;
	rcu[28] = s_water_fh;
	rcu[29] = (rw == s_water_fw) ? 1u : 2u;
	rcu[30] = s_water_gb_srv.index;
	rcu[31] = s_water_stat_uav.index;
	s_water_dispatched = rw * rh;

	std::vector<Read> reads;
	scene_reads(reads, true);
	const D3D12_GPU_VIRTUAL_ADDRESS env_va = update_env_constants(reads, true);
	if (!env_va)
		return false;
	const D3D12_RESOURCE_STATES both_srv = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
	reads.push_back({ gb_res, both_srv });
	reads.push_back({ pos_res, both_srv });

	dx12::Resource* out_res = s_water_out;
	ID3D12Resource* stat_buf = s_water_stat_buf;
	ID3D12Resource* stat_zero = s_water_stat_zero;
	ID3D12Resource* stat_rb = s_water_stat_rb[rb_slot];
	ID3D12PipelineState* pso = s_water_pso;
	ID3D12RootSignature* root = s_root;
	ID3D12Resource* tlas = s_scene.tlas;
	ID3D12DescriptorHeap* heap = HW.pContext->ShaderVisibleHeap();
	const D3D12_GPU_VIRTUAL_ADDRESS geom_va = s_scene.geom_base_buf ? s_scene.geom_base_buf->GetGPUVirtualAddress() : 0;
	const D3D12_GPU_DESCRIPTOR_HANDLE pos_gpu = s_pos_gpu;
	const D3D12_GPU_DESCRIPTOR_HANDLE out_uav = s_water_out_uav_gpu;
	ID3D12QueryHeap* qheap = s_water_qheap;
	ID3D12Resource* qread = s_water_qread;
	const u32 q_base = rb_slot * 2u;

	RCache.OnFrameEnd();
	HW.pContext->ExecuteNative([=](dx12::Context::NativeRecorder& r) {
		for (const Read& x : reads)
			r.Transition(x.res, x.state);
		r.Transition(out_res, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		ID3D12GraphicsCommandList* l = r.List();
		if (qheap)
			l->EndQuery(qheap, D3D12_QUERY_TYPE_TIMESTAMP, q_base + 0u);
		l->CopyBufferRegion(stat_buf, 0, stat_zero, 0, 8);
		D3D12_RESOURCE_BARRIER sb = {};
		sb.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
		sb.Transition = { stat_buf, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS };
		l->ResourceBarrier(1, &sb);

		l->SetDescriptorHeaps(1, &heap);
		l->SetComputeRootSignature(root);
		l->SetPipelineState(pso);
		l->SetComputeRoot32BitConstants(0, kConstants, rc.data(), 0);
		l->SetComputeRootShaderResourceView(1, tlas->GetGPUVirtualAddress());
		l->SetComputeRootDescriptorTable(2, out_uav);
		l->SetComputeRootDescriptorTable(3, pos_gpu);
		l->SetComputeRootShaderResourceView(4, geom_va);
		l->SetComputeRootConstantBufferView(5, env_va);
		l->Dispatch((rw + 7) / 8, (rh + 7) / 8, 1);
		if (qheap)
		{
			l->EndQuery(qheap, D3D12_QUERY_TYPE_TIMESTAMP, q_base + 1u);
			if (qread)
				l->ResolveQueryData(qheap, D3D12_QUERY_TYPE_TIMESTAMP, q_base, 2u, qread, u64(rb_slot) * 16u);
		}

		sb.Transition = { stat_buf, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE };
		l->ResourceBarrier(1, &sb);
		l->CopyBufferRegion(stat_rb, 0, stat_buf, 0, 8);
		sb.Transition = { stat_buf, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COPY_DEST };
		l->ResourceBarrier(1, &sb);

		r.Transition(out_res, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
	});
	RCache.OnFrameEnd();

	s_water_on = true;
	s_water_frames++;
	return true;
}

static void log_water_stats()
{
	Msg("* RTX: water refl (rt_refl_water %d): %s (%s, int %.2f, distort %.2f, soft %.2f), traced %u of %u pixels, GPU %.3f ms, RT path %u frames",
	    ps_rtx_refl_water, s_water_on ? "on" : "off", ps_rtx_refl_water_half ? "half" : "full", ps_rtx_refl_water_intensity,
	    ps_rtx_refl_water_distort, ps_rtx_refl_water_soft, s_water_traced, s_water_dispatched, s_water_ms, s_water_frames);
}

Fvector4 water_constants()
{
	Fvector4 c;
	c.set(s_water_on ? 1.f : 0.f, ps_rtx_refl_water_intensity, 2.f * ps_rtx_refl_water_distort, ps_rtx_refl_debug == 4 ? -1.f : ps_rtx_refl_water_soft);
	return c;
}

//-------------------------------------------------------------------------------------------------------------------
// RTX: Ray traced ambient occlusion replacing phase_ssfx_ao:
// rt_ao.hlsl -> rt_ao_temporal.hlsl -> rt_ao_spatial.hlsl -> $user$rtx_ao (R8_UNORM, full render resolution)

namespace
{
	const char* kAoTexName = "$user$rtx_ao";
	ID3D12PipelineState* s_ao_pso = nullptr;
	bool s_ao_failed = false;
	ID3D12PipelineState* s_ao_temp_pso = nullptr;
	bool s_ao_temp_failed = false;
	ID3D12PipelineState* s_ao_spat_pso = nullptr;
	bool s_ao_spat_failed = false;

	ID3DTexture2D* s_ao_out = nullptr;
	ref_texture s_ao_tex;
	D3D12_CPU_DESCRIPTOR_HANDLE s_ao_out_uav_cpu = {};
	D3D12_GPU_DESCRIPTOR_HANDLE s_ao_out_uav_gpu = {};
	bool s_ao_out_uav_alloc = false;
	StaticView s_ao_out_srv = {};
	bool s_ao_out_srv_alloc = false;
	u32 s_ao_full_w = 0, s_ao_full_h = 0;

	ID3DTexture2D* s_ao_raw = nullptr;
	D3D12_CPU_DESCRIPTOR_HANDLE s_ao_raw_uav_cpu = {};
	D3D12_GPU_DESCRIPTOR_HANDLE s_ao_raw_uav_gpu = {};
	StaticView s_ao_raw_srv = {};
	bool s_ao_raw_alloc = false;
	ID3DTexture2D* s_ao_hist[2] = {};
	D3D12_CPU_DESCRIPTOR_HANDLE s_ao_hist_uav_cpu[2] = {};
	D3D12_GPU_DESCRIPTOR_HANDLE s_ao_hist_uav_gpu[2] = {};
	StaticView s_ao_hist_srv[2] = {};
	bool s_ao_hist_alloc = false;
	u32 s_ao_rw = 0, s_ao_rh = 0;

	ID3D12QueryHeap* s_ao_qheap = nullptr;
	ID3D12Resource* s_ao_qread = nullptr;
	u64 s_ao_qfreq = 0;

	u32 s_ao_hist_idx = 0;
	u32 s_ao_frame = 0;
	u32 s_ao_last_frame = 0;
	bool s_ao_hist_reset = true;
	bool s_ao_active = false;
	int s_ao_prev_half = -1;
	float s_ao_prev_radius = 1.25f;
	Fmatrix s_ao_prev_vp = Fidentity;
	Fvector s_ao_prev_pos = { 0.f, 0.f, 0.f };
	Fvector s_ao_prev_dir = { 0.f, 0.f, 1.f };

	static u32 ao_out_srv_index()
	{
		return (s_ao_active && s_ao_out && s_ao_out_srv_alloc) ? s_ao_out_srv.index : 0xFFFFFFFFu;
	}

	void release_ao_targets()
	{
		if (s_ao_tex._get())
			s_ao_tex->surface_set(nullptr);
		s_ao_tex = nullptr;
		safe_release(s_ao_out);
		safe_release(s_ao_raw);
		for (int i = 0; i < 2; ++i)
			safe_release(s_ao_hist[i]);
		s_ao_full_w = s_ao_full_h = 0;
		s_ao_rw = s_ao_rh = 0;
		s_ao_hist_reset = true;
	}

	void release_ao_all()
	{
		release_ao_targets();
		safe_release(s_ao_qheap);
		safe_release(s_ao_qread);
		s_ao_qfreq = 0;
		s_dyn_stats.ao_ms[0] = s_dyn_stats.ao_ms[1] = s_dyn_stats.ao_ms[2] = 0.f;
		if (HW.pContext)
		{
			if (s_ao_out_uav_alloc) HW.pContext->FreeStaticDescriptor(s_ao_out_uav_cpu);
			if (s_ao_out_srv_alloc) HW.pContext->FreeStaticDescriptor(s_ao_out_srv.cpu);
			if (s_ao_raw_alloc) { HW.pContext->FreeStaticDescriptor(s_ao_raw_uav_cpu); HW.pContext->FreeStaticDescriptor(s_ao_raw_srv.cpu); }
			if (s_ao_hist_alloc)
			{
				for (int i = 0; i < 2; ++i)
				{
					HW.pContext->FreeStaticDescriptor(s_ao_hist_uav_cpu[i]);
					HW.pContext->FreeStaticDescriptor(s_ao_hist_srv[i].cpu);
				}
			}
		}
		s_ao_out_uav_alloc = false;
		s_ao_out_srv_alloc = false;
		s_ao_raw_alloc = false;
		s_ao_hist_alloc = false;
		s_ao_active = false;
		s_ao_last_frame = 0;
		s_ao_frame = 0;
		s_ao_prev_half = -1;
	}

	bool ensure_ao_resources(u32 fw, u32 fh, u32 rw, u32 rh)
	{
		ID3D12Device* dev = HW.pDevice->Native();
		if (s_ao_out && s_ao_full_w == fw && s_ao_full_h == fh &&
		    s_ao_raw && s_ao_rw == rw && s_ao_rh == rh)
			return true;

		if (s_ao_out || s_ao_raw)
			HW.pDevice->WaitIdle();

		const bool full_changed = (!s_ao_out || s_ao_full_w != fw || s_ao_full_h != fh);
		if (full_changed)
		{
			if (s_ao_tex._get())
				s_ao_tex->surface_set(nullptr);
			s_ao_tex = nullptr;
			safe_release(s_ao_out);
			if (!s_ao_out_uav_alloc && !HW.pContext->AllocStaticDescriptor(&s_ao_out_uav_cpu, &s_ao_out_uav_gpu))
				return false;
			s_ao_out_uav_alloc = true;
			if (!s_ao_out_srv_alloc && !alloc_view(s_ao_out_srv))
				return false;
			s_ao_out_srv_alloc = true;

			D3D11_TEXTURE2D_DESC d = {};
			d.Width = fw; d.Height = fh; d.MipLevels = d.ArraySize = 1;
			d.Format = DXGI_FORMAT_R8_UNORM;
			d.SampleDesc.Count = 1; d.Usage = D3D11_USAGE_DEFAULT;
			d.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
			if (FAILED(HW.pDevice->CreateTexture2D(&d, nullptr, &s_ao_out)))
				return false;
			D3D12_UNORDERED_ACCESS_VIEW_DESC u = {};
			u.Format = DXGI_FORMAT_R8_UNORM;
			u.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
			dev->CreateUnorderedAccessView(s_ao_out->Native(), nullptr, &u, s_ao_out_uav_cpu);
			D3D12_SHADER_RESOURCE_VIEW_DESC sv = {};
			sv.Format = DXGI_FORMAT_R8_UNORM;
			sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
			sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
			sv.Texture2D.MipLevels = 1;
			dev->CreateShaderResourceView(s_ao_out->Native(), &sv, s_ao_out_srv.cpu);
			s_ao_tex = DEV->_CreateTexture(kAoTexName);
			s_ao_tex->surface_set(s_ao_out);
			s_ao_full_w = fw; s_ao_full_h = fh;
		}

		if (!s_ao_raw || s_ao_rw != rw || s_ao_rh != rh)
		{
			safe_release(s_ao_raw);
			for (int i = 0; i < 2; ++i)
				safe_release(s_ao_hist[i]);
			if (!s_ao_raw_alloc)
			{
				if (!HW.pContext->AllocStaticDescriptor(&s_ao_raw_uav_cpu, &s_ao_raw_uav_gpu) || !alloc_view(s_ao_raw_srv))
					return false;
				s_ao_raw_alloc = true;
			}
			if (!s_ao_hist_alloc)
			{
				for (int i = 0; i < 2; ++i)
				{
					if (!HW.pContext->AllocStaticDescriptor(&s_ao_hist_uav_cpu[i], &s_ao_hist_uav_gpu[i]) ||
					    !alloc_view(s_ao_hist_srv[i]))
						return false;
				}
				s_ao_hist_alloc = true;
			}
			auto make_tex = [&](ID3DTexture2D*& tex, DXGI_FORMAT fmt, D3D12_CPU_DESCRIPTOR_HANDLE uav_c, D3D12_CPU_DESCRIPTOR_HANDLE srv_c) -> bool {
				D3D11_TEXTURE2D_DESC d = {};
				d.Width = rw; d.Height = rh; d.MipLevels = d.ArraySize = 1;
				d.Format = fmt;
				d.SampleDesc.Count = 1; d.Usage = D3D11_USAGE_DEFAULT;
				d.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
				if (FAILED(HW.pDevice->CreateTexture2D(&d, nullptr, &tex)))
					return false;
				D3D12_UNORDERED_ACCESS_VIEW_DESC u = {};
				u.Format = fmt;
				u.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
				dev->CreateUnorderedAccessView(tex->Native(), nullptr, &u, uav_c);
				D3D12_SHADER_RESOURCE_VIEW_DESC s = {};
				s.Format = fmt;
				s.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
				s.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
				s.Texture2D.MipLevels = 1;
				dev->CreateShaderResourceView(tex->Native(), &s, srv_c);
				return true;
			};
			if (!make_tex(s_ao_raw, DXGI_FORMAT_R16_FLOAT, s_ao_raw_uav_cpu, s_ao_raw_srv.cpu) ||
			    !make_tex(s_ao_hist[0], DXGI_FORMAT_R16G16B16A16_FLOAT, s_ao_hist_uav_cpu[0], s_ao_hist_srv[0].cpu) ||
			    !make_tex(s_ao_hist[1], DXGI_FORMAT_R16G16B16A16_FLOAT, s_ao_hist_uav_cpu[1], s_ao_hist_srv[1].cpu))
			{
				release_ao_targets();
				return false;
			}
			s_ao_rw = rw; s_ao_rh = rh;
			s_ao_hist_reset = true;
		}

		if (!s_ao_qheap)
		{
			D3D12_QUERY_HEAP_DESC qd = {};
			qd.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
			qd.Count = Scene::kRing * 4u;
			if (SUCCEEDED(dev->CreateQueryHeap(&qd, IID_PPV_ARGS(&s_ao_qheap))))
			{
				s_ao_qread = create_buffer(u64(Scene::kRing) * 32u, D3D12_HEAP_TYPE_READBACK,
				                           D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST);
				if (HW.pDevice->Queue())
					HW.pDevice->Queue()->GetTimestampFrequency(&s_ao_qfreq);
			}
		}
		return true;
	}

	float compute_terrain_depth_push()
	{
		if (!RImplementation.o.ssfx_terrain)
			return 0.f;
		const Fvector4& o = ps_ssfx_terrain_offset;
		const float avg_off = 0.25f * (o.x + o.y + o.z + o.w);
		const float est_h = _max(0.f, _min(1.f, 0.25f + avg_off));
		return 0.11f * _max(0.f, 1.f - est_h * 1.5f);
	}

	float compute_terrain_high_dist()
	{
		return RImplementation.o.ssfx_terrain ? (ps_ssfx_terrain_quality.x * 10.f) : 0.f;
	}
}

bool ao_active()
{
	return s_ao_active;
}

bool ao(CRenderTarget* t)
{
	s_ao_active = false;
	if (!t || Device.m_SecondViewport.IsSVPFrame())
		return false;
	if (!ps_rtx_enable || !ps_rtx_ao || !s_scene.ready || !s_scene.tlas)
	{
		s_ao_hist_reset = true;
		return false;
	}
	if (!check_device() ||
	    !create_pipeline(L"rt_ao.hlsl", s_ao_pso, s_ao_failed) ||
	    !create_pipeline(L"rt_ao_temporal.hlsl", s_ao_temp_pso, s_ao_temp_failed) ||
	    !create_pipeline(L"rt_ao_spatial.hlsl", s_ao_spat_pso, s_ao_spat_failed))
		return false;

	update_frame_scene();

	auto surf_ptr = [](CRT* rt) -> dx12::Resource* {
		dx12::Resource* r = rt && rt->pTexture ? rt->pTexture->surface_get() : nullptr;
		if (r)
			r->Release();
		return r;
	};
	CRT* position = t->rt_Position._get();
	dx12::Resource* pos_res = surf_ptr(position);
	dx12::Resource* mv_res = surf_ptr(t->rt_ssfx_motion_vectors._get());
	if (!position || !pos_res)
		return false;

	const u32 fw = position->dwWidth;
	const u32 fh = position->dwHeight;
	const u32 scale = (ps_rtx_ao_half && !rr_full()) ? 2u : 1u;
	const u32 rw = (fw + scale - 1u) / scale;
	const u32 rh = (fh + scale - 1u) / scale;

	if (!ensure_position_srv(pos_res) || !ensure_ao_resources(fw, fh, rw, rh))
		return false;

	const bool has_mv = mv_res && RImplementation.o.ssfx_motionvectors && ensure_mv_srv(mv_res);
	const u32 rb_slot = s_ao_frame % Scene::kRing;
	if (s_ao_frame >= Scene::kRing && s_ao_qread && s_ao_qfreq)
	{
		void* qp = nullptr;
		const SIZE_T off = SIZE_T(rb_slot) * 32u;
		D3D12_RANGE qr = { off, off + 32u };
		if (SUCCEEDED(s_ao_qread->Map(0, &qr, &qp)) && qp)
		{
			const u64* ts = reinterpret_cast<const u64*>(static_cast<const u8*>(qp) + off);
			for (int k = 0; k < 3; ++k)
				if (ts[k + 1] > ts[k])
					s_dyn_stats.ao_ms[k] = float(double(ts[k + 1] - ts[k]) * 1000.0 / double(s_ao_qfreq));
			D3D12_RANGE empty = { 0, 0 };
			s_ao_qread->Unmap(0, &empty);
		}
	}

	const u32 frame_idx = s_ao_frame++;
	const u32 max_gap = u32(_max(2, int(Device.m_SecondViewport.GetSVPFrameDelay()) + 1));
	const bool reset = s_ao_hist_reset || Device.dwPrecacheFrame != 0 ||
	                   s_ao_last_frame == 0 || (Device.dwFrame - s_ao_last_frame > max_gap) ||
	                   (s_ao_prev_half != (ps_rtx_ao_half ? 1 : 0)) ||
	                   fabsf(ps_rtx_ao_radius - s_ao_prev_radius) > 0.01f ||
	                   Device.vCameraPosition.distance_to(s_ao_prev_pos) > 5.0f ||
	                   Device.vCameraDirection.dotproduct(s_ao_prev_dir) < 0.7f;

	std::array<float, kConstants> ac = {};
	common_constants(ac.data(), rw, rh, frame_idx);
	u32* acu = reinterpret_cast<u32*>(ac.data());
	acu[27] = fw;
	acu[28] = fh;
	acu[29] = scale;
	acu[30] = has_mv ? s_mv_srv.index : 0xFFFFFFFFu;
	acu[31] = u32(_max(1, _min(ps_rtx_ao_rays, 4)));
	const Fmatrix& v = Device.mView;
	const float view[12] = { v._11, v._12, v._13, 0.f, v._21, v._22, v._23, 0.f, v._31, v._32, v._33, 0.f };
	memcpy(ac.data() + 32, view, sizeof(view));
	ac[44] = ps_rtx_ao_radius;
	ac[45] = compute_terrain_high_dist();
	ac[46] = RImplementation.o.ssfx_terrain ? 0.11f : 0.f;
	ac[47] = compute_terrain_depth_push();

	const u32 curr_idx = s_ao_hist_idx & 1u;
	const u32 prev_idx = curr_idx ^ 1u;

	std::array<float, kConstants> tc = {};
	{
		using namespace DirectX;
		const XMMATRIX inv_vp = XMLoadFloat4x4(reinterpret_cast<const XMFLOAT4X4*>(ac.data()));
		const XMVECTOR cam = XMVectorSet(Device.vCameraPosition.x, Device.vCameraPosition.y, Device.vCameraPosition.z, 0.f);
		const XMVECTOR cdir = XMVectorSet(Device.vCameraDirection.x, Device.vCameraDirection.y, Device.vCameraDirection.z, 0.f);
		auto ray_z1 = [&](float ndc_x, float ndc_y) {
			XMVECTOR p = XMVector4Transform(XMVectorSet(ndc_x, ndc_y, 1.f, 1.f), inv_vp);
			p = XMVectorScale(p, 1.f / XMVectorGetW(p));
			const XMVECTOR d = XMVector3Normalize(XMVectorSubtract(p, cam));
			float cv = XMVectorGetX(XMVector3Dot(d, cdir));
			if (fabsf(cv) < 1e-4f)
				cv = cv >= 0.f ? 1e-4f : -1e-4f;
			return XMVectorScale(d, 1.f / cv);
		};
		const XMVECTOR tl = ray_z1(-1.f, 1.f);
		const XMVECTOR dx = XMVectorSubtract(ray_z1(1.f, 1.f), tl);
		const XMVECTOR dy = XMVectorSubtract(ray_z1(-1.f, -1.f), tl);
		memcpy(tc.data(), &s_ao_prev_vp, sizeof(Fmatrix));
		tc[16] = Device.vCameraPosition.x; tc[17] = Device.vCameraPosition.y; tc[18] = Device.vCameraPosition.z;
		tc[19] = ac[19];
		u32* tu = reinterpret_cast<u32*>(tc.data());
		tu[20] = rw; tu[21] = rh; tu[22] = (reset || rr_raw()) ? 1u : 0u; tu[23] = has_mv ? 1u : 0u;
		XMStoreFloat3(reinterpret_cast<XMFLOAT3*>(tc.data() + 24), tl);
		tu[27] = s_ao_raw_srv.index;
		XMStoreFloat3(reinterpret_cast<XMFLOAT3*>(tc.data() + 28), dx);
		tu[31] = s_ao_hist_srv[prev_idx].index;
		XMStoreFloat3(reinterpret_cast<XMFLOAT3*>(tc.data() + 32), dy);
		tu[35] = has_mv ? s_mv_srv.index : 0u;
		tc[36] = s_ao_prev_pos.x; tc[37] = s_ao_prev_pos.y; tc[38] = s_ao_prev_pos.z;
		tu[39] = frame_idx;
		tc[40] = s_ao_prev_dir.x; tc[41] = s_ao_prev_dir.y; tc[42] = s_ao_prev_dir.z;
		tu[43] = fw; tu[44] = fh; tu[45] = scale;
	}

	std::array<float, kConstants> sc = {};
	{
		u32* su = reinterpret_cast<u32*>(sc.data());
		su[0] = fw; su[1] = fh; su[2] = rw; su[3] = rh;
		su[4] = s_ao_hist_srv[curr_idx].index;
		su[5] = scale;
		su[6] = has_mv ? s_mv_srv.index : 0xFFFFFFFFu;
		sc[7] = ac[19];
		sc[8] = ps_rtx_ao_intensity;
		sc[9] = 90.f;
		sc[10] = 120.f;
		reinterpret_cast<u32*>(sc.data())[11] = rr_raw() ? 1u : 0u; // RTX: DLSS RR: no spatial filter
		reinterpret_cast<u32*>(sc.data())[12] = frame_idx; // RTX: stochastic upsampling under RR
	}

	std::vector<Read> reads;
	scene_reads(reads, false);
	const D3D12_RESOURCE_STATES srv_state = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
	const D3D12_RESOURCE_STATES both_srv = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
	const D3D12_GPU_VIRTUAL_ADDRESS env_va = update_env_constants(reads, false);
	if (!env_va)
		return false;

	reads.push_back({ pos_res, both_srv });
	if (has_mv)
		reads.push_back({ mv_res, both_srv });

	dx12::Resource* out_res = s_ao_out;
	dx12::Resource* raw_res = s_ao_raw;
	dx12::Resource* hist_curr = s_ao_hist[curr_idx];
	dx12::Resource* hist_prev = s_ao_hist[prev_idx];

	ID3D12PipelineState* pso_ao = s_ao_pso;
	ID3D12PipelineState* pso_temp = s_ao_temp_pso;
	ID3D12PipelineState* pso_spat = s_ao_spat_pso;
	ID3D12RootSignature* root = s_root;
	ID3D12Resource* tlas = s_scene.tlas;
	ID3D12DescriptorHeap* heap = HW.pContext->ShaderVisibleHeap();
	const D3D12_GPU_VIRTUAL_ADDRESS geom_va = s_scene.geom_base_buf ? s_scene.geom_base_buf->GetGPUVirtualAddress() : 0;
	D3D12_GPU_DESCRIPTOR_HANDLE pos_gpu = s_pos_gpu;
	D3D12_GPU_DESCRIPTOR_HANDLE raw_uav = s_ao_raw_uav_gpu;
	D3D12_GPU_DESCRIPTOR_HANDLE hist_uav = s_ao_hist_uav_gpu[curr_idx];
	D3D12_GPU_DESCRIPTOR_HANDLE out_uav = s_ao_out_uav_gpu;

	ID3D12QueryHeap* ao_qheap = s_ao_qheap;
	ID3D12Resource* ao_qread = s_ao_qread;
	const u32 q_base = rb_slot * 4u;

	RCache.OnFrameEnd();
	HW.pContext->ExecuteNative([=](dx12::Context::NativeRecorder& r) {
		for (const Read& x : reads)
			r.Transition(x.res, x.state);
		r.Transition(raw_res, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		ID3D12GraphicsCommandList* l = r.List();
		if (ao_qheap)
			l->EndQuery(ao_qheap, D3D12_QUERY_TYPE_TIMESTAMP, q_base + 0u);
		l->SetDescriptorHeaps(1, &heap);
		l->SetComputeRootSignature(root);
		l->SetPipelineState(pso_ao);
		l->SetComputeRoot32BitConstants(0, kConstants, ac.data(), 0);
		l->SetComputeRootShaderResourceView(1, tlas->GetGPUVirtualAddress());
		l->SetComputeRootDescriptorTable(2, raw_uav);
		l->SetComputeRootDescriptorTable(3, pos_gpu);
		l->SetComputeRootShaderResourceView(4, geom_va);
		l->SetComputeRootConstantBufferView(5, env_va);
		l->Dispatch((rw + 7) / 8, (rh + 7) / 8, 1);
		if (ao_qheap)
			l->EndQuery(ao_qheap, D3D12_QUERY_TYPE_TIMESTAMP, q_base + 1u);

		r.Transition(raw_res, srv_state);
		r.Transition(hist_curr, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		r.Transition(hist_prev, srv_state);
		l = r.List();
		l->SetPipelineState(pso_temp);
		l->SetComputeRoot32BitConstants(0, kConstants, tc.data(), 0);
		l->SetComputeRootDescriptorTable(2, hist_uav);
		l->Dispatch((rw + 7) / 8, (rh + 7) / 8, 1);
		if (ao_qheap)
			l->EndQuery(ao_qheap, D3D12_QUERY_TYPE_TIMESTAMP, q_base + 2u);

		r.Transition(hist_curr, srv_state);
		r.Transition(out_res, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		l = r.List();
		l->SetPipelineState(pso_spat);
		l->SetComputeRoot32BitConstants(0, kConstants, sc.data(), 0);
		l->SetComputeRootDescriptorTable(2, out_uav);
		l->Dispatch((fw + 7) / 8, (fh + 7) / 8, 1);
		if (ao_qheap)
		{
			l->EndQuery(ao_qheap, D3D12_QUERY_TYPE_TIMESTAMP, q_base + 3u);
			if (ao_qread)
				l->ResolveQueryData(ao_qheap, D3D12_QUERY_TYPE_TIMESTAMP, q_base, 4u, ao_qread, u64(rb_slot) * 32u);
		}

		r.Transition(out_res, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
	});
	RCache.OnFrameEnd();

	s_ao_prev_vp = Device.mFullTransform;
	s_ao_prev_pos = Device.vCameraPosition;
	s_ao_prev_dir = Device.vCameraDirection;
	s_ao_last_frame = Device.dwFrame;
	s_ao_hist_reset = false;
	s_ao_prev_half = ps_rtx_ao_half ? 1 : 0;
	s_ao_prev_radius = ps_rtx_ao_radius;
	s_ao_hist_idx ^= 1u;
	s_ao_active = true;
	if (RImplementation.o.ssfx_ao && ps_ssfx_ao.y > 0)
		s_dyn_stats.ao_ssfx_skipped++;
	return true;
}

//-------------------------------------------------------------------------------------------------------------------
// RTX: sun visibility for the volumetric sun shafts. Under rt_sun 1 the sun's cascaded shadow maps are not drawn,
// and Atmospherics' accum_volumetric_sun.ps marched through them: the shafts were lost. rt_sun_vol.hlsl traces one
// shadow ray per froxel of a camera-aligned grid (160x90x64, exponential slices 0.5..200 m) with temporal accumulation;
// the patched shader reads $user$rtx_vol (2D atlas of the slices) instead of the shadow map.

namespace
{
	const char* kVolTexName = "$user$rtx_vol";
	const u32 kVolX = 160, kVolY = 90, kVolZ = 64, kVolTiles = 8; // match rt_sun_vol.hlsl
	ID3D12PipelineState* s_vol_pso = nullptr;
	bool s_vol_failed = false;
	ID3DTexture2D* s_vol_tex[2] = {};
	D3D12_CPU_DESCRIPTOR_HANDLE s_vol_uav_cpu[2] = {};
	D3D12_GPU_DESCRIPTOR_HANDLE s_vol_uav_gpu[2] = {};
	StaticView s_vol_srv[2] = {};
	bool s_vol_alloc = false;
	ref_texture s_vol_ref;
	u32 s_vol_idx = 0;
	u32 s_vol_frame = 0;
	u32 s_vol_last_frame = 0;
	bool s_vol_active = false;
	bool s_vol_reset = true;
	Fmatrix s_vol_prev_vp = Fidentity;
	Fvector s_vol_prev_pos = { 0.f, 0.f, 0.f };
	Fvector s_vol_prev_sun = { 0.f, 1.f, 0.f };

	void release_vol_all()
	{
		if (s_vol_ref._get())
			s_vol_ref->surface_set(nullptr);
		s_vol_ref = nullptr;
		for (int i = 0; i < 2; ++i)
			safe_release(s_vol_tex[i]);
		if (s_vol_alloc && HW.pContext)
			for (int i = 0; i < 2; ++i)
			{
				HW.pContext->FreeStaticDescriptor(s_vol_uav_cpu[i]);
				HW.pContext->FreeStaticDescriptor(s_vol_srv[i].cpu);
			}
		s_vol_alloc = false;
		s_vol_active = false;
		s_vol_reset = true;
		s_vol_last_frame = 0;
	}

	bool ensure_vol_resources()
	{
		if (s_vol_tex[0] && s_vol_tex[1])
			return true;
		ID3D12Device* dev = HW.pDevice->Native();
		if (!s_vol_alloc)
		{
			for (int i = 0; i < 2; ++i)
				if (!HW.pContext->AllocStaticDescriptor(&s_vol_uav_cpu[i], &s_vol_uav_gpu[i]) || !alloc_view(s_vol_srv[i]))
					return false;
			s_vol_alloc = true;
		}
		for (int i = 0; i < 2; ++i)
		{
			D3D11_TEXTURE2D_DESC d = {};
			d.Width = kVolX * kVolTiles; d.Height = kVolY * kVolTiles; d.MipLevels = d.ArraySize = 1;
			d.Format = DXGI_FORMAT_R16_FLOAT;
			d.SampleDesc.Count = 1; d.Usage = D3D11_USAGE_DEFAULT;
			d.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
			if (FAILED(HW.pDevice->CreateTexture2D(&d, nullptr, &s_vol_tex[i])))
			{
				release_vol_all();
				return false;
			}
			D3D12_UNORDERED_ACCESS_VIEW_DESC u = {};
			u.Format = DXGI_FORMAT_R16_FLOAT;
			u.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
			dev->CreateUnorderedAccessView(s_vol_tex[i]->Native(), nullptr, &u, s_vol_uav_cpu[i]);
			D3D12_SHADER_RESOURCE_VIEW_DESC sv = {};
			sv.Format = DXGI_FORMAT_R16_FLOAT;
			sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
			sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
			sv.Texture2D.MipLevels = 1;
			dev->CreateShaderResourceView(s_vol_tex[i]->Native(), &sv, s_vol_srv[i].cpu);
		}
		s_vol_reset = true;
		return true;
	}
}

bool sun_vol_active()
{
	return s_vol_active;
}

void sun_volume(CRenderTarget* t)
{
	s_vol_active = false;
	if (!t || Device.m_SecondViewport.IsSVPFrame())
		return;
	if (!ps_rtx_enable || !s_scene.ready || !s_scene.tlas ||
	    (!ps_rtx_fog && (!ps_rtx_sun_vol || !s_sun_active ||
	    !(ps_sunshafts_mode == R2SS_VOLUMETRIC || ps_sunshafts_mode == R2SS_COMBINE_SUNSHAFTS))) || !RImplementation.o.advancedpp)
	{
		s_vol_reset = true;
		return;
	}
	if (!check_device()) return;
	update_frame_scene(); // RTX: the night medium also needs current dynamic occluders
	if (!create_pipeline(L"rt_sun_vol.hlsl", s_vol_pso, s_vol_failed) || !ensure_vol_resources())
		return;

	light* sun_light = (light*)RImplementation.Lights.sun_adapted._get();
	Fvector to_sun = sun_light ? sun_light->direction : Fvector().set(0.f, -1.f, 0.f);
	to_sun.invert().normalize();
	const u32 max_gap = u32(_max(2, int(Device.m_SecondViewport.GetSVPFrameDelay()) + 1));
	const bool reset = s_vol_reset || Device.dwPrecacheFrame != 0 || s_vol_last_frame == 0 ||
	                   (Device.dwFrame - s_vol_last_frame > max_gap) || to_sun.dotproduct(s_vol_prev_sun) < 0.9999f ||
	                   Device.vCameraPosition.distance_to(s_vol_prev_pos) > 10.f;

	const u32 curr = s_vol_idx & 1u, prev = curr ^ 1u;
	std::array<float, kConstants> c = {};
	common_constants(c.data(), kVolX, kVolY, s_vol_frame++);
	u32* cu = reinterpret_cast<u32*>(c.data());
	cu[23] = kMaskStatic | (ps_rtx_trees ? kMaskTrees : 0) | (ps_rtx_dyn ? kMaskDyn : 0); // grass blades are too thin for shafts
	cu[27] = reset ? 0xFFFFFFFFu : s_vol_srv[prev].index;
	memcpy(c.data() + 28, &s_vol_prev_vp, sizeof(Fmatrix));
	c[44] = s_vol_prev_pos.x; c[45] = s_vol_prev_pos.y; c[46] = s_vol_prev_pos.z;
	cu[47] = reset ? 1u : 0u;

	std::vector<Read> reads;
	scene_reads(reads, true);
	const D3D12_GPU_VIRTUAL_ADDRESS env_va = update_env_constants(reads, true);
	if (!env_va)
		return;

	dx12::Resource* out_res = s_vol_tex[curr];
	dx12::Resource* hist_res = s_vol_tex[prev];
	ID3D12PipelineState* pso = s_vol_pso;
	ID3D12RootSignature* root = s_root;
	ID3D12Resource* tlas = s_scene.tlas;
	ID3D12DescriptorHeap* heap = HW.pContext->ShaderVisibleHeap();
	const D3D12_GPU_VIRTUAL_ADDRESS geom_va = s_scene.geom_base_buf ? s_scene.geom_base_buf->GetGPUVirtualAddress() : 0;
	const D3D12_GPU_DESCRIPTOR_HANDLE uav = s_vol_uav_gpu[curr];
	const D3D12_GPU_DESCRIPTOR_HANDLE pos_gpu = s_pos_gpu;
	const bool has_pos = s_pos_gpu.ptr != 0;

	RCache.OnFrameEnd();
	HW.pContext->ExecuteNative([=](dx12::Context::NativeRecorder& r) {
		for (const Read& x : reads)
			r.Transition(x.res, x.state);
		r.Transition(hist_res, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
		r.Transition(out_res, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		ID3D12GraphicsCommandList* l = r.List();
		l->SetDescriptorHeaps(1, &heap);
		l->SetComputeRootSignature(root);
		l->SetPipelineState(pso);
		l->SetComputeRoot32BitConstants(0, kConstants, c.data(), 0);
		l->SetComputeRootShaderResourceView(1, tlas->GetGPUVirtualAddress());
		l->SetComputeRootDescriptorTable(2, uav);
		if (has_pos)
			l->SetComputeRootDescriptorTable(3, pos_gpu);
		l->SetComputeRootShaderResourceView(4, geom_va);
		l->SetComputeRootConstantBufferView(5, env_va);
		l->Dispatch((kVolX + 7) / 8, (kVolY + 7) / 8, kVolZ);
		r.Transition(out_res, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
	});
	RCache.OnFrameEnd();

	if (!s_vol_ref._get())
		s_vol_ref = DEV->_CreateTexture(kVolTexName);
	s_vol_ref->surface_set(s_vol_tex[curr]);

	s_vol_prev_vp = Device.mFullTransform;
	s_vol_prev_pos = Device.vCameraPosition;
	s_vol_prev_sun = to_sun;
	s_vol_last_frame = Device.dwFrame;
	s_vol_reset = false;
	s_vol_idx ^= 1u;
	s_vol_active = true;
}

// accum_direct_volumetric: s_rtx_vol is not in the pass's texture list (its script lives in the game's .db), so the
// texture goes into the list at the sampler slot the compiled shader reports; rtx_vol.x tells the shader to use it
void sun_volume_bind(ShaderElement* E)
{
	if (!E || E->passes.empty())
		return;
	SPass* pass = &*E->passes[0];
	if (pass->constants._get() && pass->T._get())
	{
		ref_constant C = pass->constants->get("s_rtx_vol");
		if (C._get() && C->type == RC_dx10texture)
		{
			const u32 stage = C->samp.index;
			bool found = false;
			for (auto& slot : *pass->T)
				if (slot.first == stage)
					found = true;
			if (!found)
				pass->T->push_back(mk_pair(stage, ref_texture(DEV->_CreateTexture(kVolTexName))));
		}
	}
}

void sun_volume_constants()
{
	CRT* pos = RImplementation.Target ? RImplementation.Target->rt_Position._get() : nullptr;
	const float w = pos ? float(pos->dwWidth) : float(Device.dwWidth);
	const float h = pos ? float(pos->dwHeight) : float(Device.dwHeight);
	RCache.set_c("rtx_vol", s_vol_active ? 1.f : 0.f, 0.f, 1.f / w, 1.f / h);
}


extern const xr_string kRtxFogDecl; // , defined with the fog below
// RTX: Atmospherics' accum_volumetric_sun.ps marched through the sun's shadow map, which rt_sun 1 does not draw.
// While rtx_vol.x is 1 (sun_volume traced the grid this frame) the visibility of each step and the shadow-edge test
// read $user$rtx_vol (rt_sun_vol.hlsl); otherwise the shader runs as written. Everything else (steps, edge weighting,
// phase, colour, weather gain) stays Atmospherics'.
bool patch_sun_vol_shader(LPCSTR file, LPCSTR data, u32 size, xr_string& patched)
{
	LPCSTR base = file;
	for (LPCSTR p = file; *p; ++p)
		if (*p == '\\' || *p == '/')
			base = p + 1;
	if (stricmp(base, "accum_volumetric_sun.ps"))
		return false;
	xr_string text(data, size);
	if (text.find("rtx_vol") != xr_string::npos)
		return false;
	auto rep = [&](const char* a, const char* b) -> bool {
		const size_t at = text.find(a);
		if (at == xr_string::npos)
			return false;
		text.replace(at, strlen(a), b);
		return true;
	};
	const char* hdr =
	    "#include \"shadow.h\"\n"
	    "Texture2D<float> s_rtx_vol;\n"
	    "uniform float4 rtx_vol; // x: 1 the ray traced sun visibility grid replaces the shadow map (r4_rtx ); zw: 1 / render size\n"
	    "static const float2 rtx_vol_dims = float2(160.0f, 90.0f); // rt_sun_vol.hlsl kVolX, kVolY; 64 slices in 8x8 tiles\n"
	    "float rtx_vol_tile(float2 xy, float z)\n"
	    "{\n"
	    "    float2 c = clamp(xy, 0.5f, rtx_vol_dims - 0.5f);\n"
	    "    float2 tile = float2(fmod(z, 8.0f), floor(z / 8.0f)) * rtx_vol_dims;\n"
	    "    return s_rtx_vol.SampleLevel(smp_linear, (tile + c) / (rtx_vol_dims * 8.0f), 0);\n"
	    "}\n"
	    "float rtx_vol_vis(float2 uv, float d) // d: distance along the view ray, slices 0.5 * 400^(s/64) m\n"
	    "{\n"
	    "    float s = clamp(log2(max(d, 0.5f) / 0.5f) / log2(400.0f) * 64.0f - 0.5f, 0.0f, 63.0f);\n"
	    "    float z0 = floor(s);\n"
	    "    float2 xy = uv * rtx_vol_dims;\n"
	    "    return lerp(rtx_vol_tile(xy, z0), rtx_vol_tile(xy, min(z0 + 1.0f, 63.0f)), s - z0);\n"
	    "}\n"
	    "void rtx_vol_minmax(float2 uv, float d, float vc, out float vmin, out float vmax)\n"
	    "{\n"
	    "    float2 o = 1.5f / rtx_vol_dims;\n"
	    "    float v1 = rtx_vol_vis(uv + float2(o.x, 0.0f), d), v2 = rtx_vol_vis(uv - float2(o.x, 0.0f), d);\n"
	    "    float v3 = rtx_vol_vis(uv + float2(0.0f, o.y), d), v4 = rtx_vol_vis(uv - float2(0.0f, o.y), d);\n"
	    "    vmin = min(min(v1, v2), min(min(v3, v4), vc));\n"
	    "    vmax = max(max(v1, v2), max(max(v3, v4), vc));\n"
	    "}\n"
	    "Texture2D<float2> s_rtx_haze;\n"
	    "float2 rtx_haze_tap(float2 xy, float z)\n"
	    "{\n"
	    "    float2 c = clamp(xy, 0.5f, rtx_vol_dims - 0.5f);\n"
	    "    float2 tile = float2(fmod(z, 8.0f), floor(z / 8.0f)) * rtx_vol_dims;\n"
	    "    return s_rtx_haze.SampleLevel(smp_linear, (tile + c) / (rtx_vol_dims * 8.0f), 0);\n"
	    "}\n"
	    "float2 rtx_haze_at(float2 uv, float d) // integrals up to d along the view ray (slices store their far end)\n"
	    "{\n"
	    "    float s = clamp(log2(max(d, 0.5f) / 0.5f) / log2(400.0f) * 64.0f - 1.0f, 0.0f, 63.0f);\n"
	    "    float z0 = floor(s);\n"
	    "    float2 xy = uv * rtx_vol_dims;\n"
	    "    return lerp(rtx_haze_tap(xy, z0), rtx_haze_tap(xy, min(z0 + 1.0f, 63.0f)), s - z0);\n"
	    "}\n";
	u32 n = 0;
	const xr_string hdr_all = xr_string(hdr) + kRtxFogDecl +
	                          "bool rtx_haze_on() { return rtx_fog.x > 0.5f && rtx_fog.y > 0.5f && rtx_vol.x > 0.5f; }\n";
	n += rep("#include \"shadow.h\"\n", hdr_all.c_str()) ? 1 : 0;
	n += rep("float3 viewDir = rayZ1 * rcp(lenZ1);", "float3 viewDir = rayZ1 * rcp(lenZ1);\n    float2 _rtx_uv = s.hpos.xy * rtx_vol.zw;") ? 1 : 0;
	n += rep("if ( cur4.x >= 0.0f && cur4.x <= 1.0f &&", "if ( rtx_vol.x > 0.5f || (cur4.x >= 0.0f && cur4.x <= 1.0f &&") ? 1 : 0;
	n += rep("cur4.y >= 0.0f && cur4.y <= 1.0f )", "cur4.y >= 0.0f && cur4.y <= 1.0f ))") ? 1 : 0;
	n += rep("vis = sample_hw_pcf(cur4, float4(0.0f, 0.0f, 0.0f, 0.0f));",
	         "vis = (rtx_vol.x > 0.5f) ? rtx_vol_vis(_rtx_uv, sampleDist) : sample_hw_pcf(cur4, float4(0.0f, 0.0f, 0.0f, 0.0f));") ? 1 : 0;
	n += rep("float vmin, vmax;", "float vmin, vmax;\n                if (rtx_vol.x > 0.5f) rtx_vol_minmax(_rtx_uv, sampleDist, vis, vmin, vmax); else {") ? 1 : 0;
	n += rep("e = saturate((vmax - vmin - kFloor) * kSens);", "}\n                e = saturate((vmax - vmin - kFloor) * kSens);") ? 1 : 0;
	// RTX: under rt_fog with rt_fog_shafts the integrals come from the fog's march (rt_fog.hlsl, $user$rtx_haze);
	// the shader's own loop is skipped and only its colour, phase and weather gain apply
	n += rep("[loop] for (int smp = 0; smp < pa; smp++)", "[loop] for (int smp = 0; smp < (rtx_haze_on() ? 0 : pa); smp++)") ? 1 : 0;
	n += rep("#if DEBUG_MODE == 2\n", "    if (rtx_haze_on()) { float2 _hz = rtx_haze_at(_rtx_uv, marchDist); scatter = _hz.x; scatterEdge = _hz.y; stepLen = 1.0f; }\n#if DEBUG_MODE == 2\n") ? 1 : 0;
	if (n != 9)
	{
		Msg("! RTX: accum_volumetric_sun.ps not patched (%u of 9 places matched): the sun shafts keep the shadow map", n);
		return false;
	}
	patched.swap(text);
	Msg("* RTX: accum_volumetric_sun.ps: the sun shafts read the ray traced visibility grid (rtx_vol)");
	return true;
}
//-------------------------------------------------------------------------------------------------------------------
// RTX: ray traced fog in place of the SSS fog. rt_fog.hlsl lights the weather's fog through the sun visibility
// grid (same froxels) and writes $user$rtx_fog (rgb scattered fog colour, a transmittance, per slice); the
// patched screenspace_fog.h (SSFX_HEIGHT_FOG, used by combine_1) takes the pixel's fog colour from it. The amount of fog
// stays the SSS formula's, so the visibility distance and everything fogged per vertex (water, glass, particles) agree.

namespace
{
	u32 denoise_fog_lights(bool reset);
	void release_fog_denoiser();
	const u32 kFogX = 320, kFogY = 180; // RTX: resolve small local-light shafts at twice the sun grid resolution
	const char* kFogTexName = "$user$rtx_fog";
	ID3D12PipelineState* s_fog_pso = nullptr;
	bool s_fog_failed = false;
	ID3DTexture2D* s_fog_tex = nullptr;
	D3D12_CPU_DESCRIPTOR_HANDLE s_fog_uav_cpu = {};
	D3D12_GPU_DESCRIPTOR_HANDLE s_fog_uav_gpu = {};
	bool s_fog_alloc = false;
	ref_texture s_fog_ref;
	ID3DTexture2D* s_fog_far_tex = nullptr;
	StaticView s_fog_far_uav = {};
	ref_texture s_fog_far_ref;
	bool s_fog_active = false;
	// RTX: the sun shafts' integrals along each column (x lit, y edge-weighted), read by accum_volumetric_sun.ps
	const char* kHazeTexName = "$user$rtx_haze";
	ID3DTexture2D* s_haze_tex = nullptr;
	StaticView s_haze_uav = {};
	bool s_haze_alloc = false;
	ref_texture s_haze_ref;
	bool s_haze_active = false;

	// RTX: two histories contain only non-player sources; the third atlas includes the current torch.
	ID3D12PipelineState* s_fn_pso = nullptr;
	bool s_fn_failed = false;
	ID3D12PipelineState* s_fl_pso = nullptr;
	bool s_fl_failed = false;
	ID3DTexture2D* s_fl_tex[3] = {};
	StaticView s_fl_srv[3] = {}, s_fl_uav[3] = {};
	bool s_fl_alloc = false;
	bool s_fog_nrd_used = false;
	u32 s_fl_idx = 0, s_fl_last_frame = 0;
	Fmatrix s_fl_prev_vp = Fidentity;
	Fvector s_fl_prev_pos = {0.f, 0.f, 0.f};
	int s_fl_prev_fixes = -1;
	float s_fl_prev_g = -1.f, s_fl_prev_torch = -1.f;
	Fvector s_fl_prev_dir = {0.f,0.f,1.f};
	u32 s_fl_prev_players = 0;

	void release_fog_lights()
	{
		for (int i = 0; i < 3; ++i)
		{
			safe_release(s_fl_tex[i]);
			if (HW.pContext)
			{
				if (s_fl_srv[i].cpu.ptr) HW.pContext->FreeStaticDescriptor(s_fl_srv[i].cpu);
				if (s_fl_uav[i].cpu.ptr) HW.pContext->FreeStaticDescriptor(s_fl_uav[i].cpu);
			}
			s_fl_srv[i] = {}; s_fl_uav[i] = {};
		}
		s_fl_alloc = false;
		s_fl_last_frame = 0;
	}

	// RTX: local light + flashlight radiance atlases (160x90x64 in 8x8 tiles) for alpha-blend particles and rain
	ID3D12PipelineState* s_pl_pso = nullptr;
	bool s_pl_failed = false;
	ID3DTexture2D* s_part_lights_tex[2] = {};
	StaticView s_part_lights_uav[2] = {};
	ref_texture s_part_lights_ref[2];
	bool s_part_lights_alloc = false;
	bool s_part_lights_active = false;

	void release_part_lights()
	{
		for (int i = 0; i < 2; ++i)
		{
			if (s_part_lights_ref[i]._get()) s_part_lights_ref[i]->surface_set(nullptr);
			s_part_lights_ref[i] = nullptr;
			safe_release(s_part_lights_tex[i]);
			if (HW.pContext && s_part_lights_uav[i].cpu.ptr)
				HW.pContext->FreeStaticDescriptor(s_part_lights_uav[i].cpu);
			s_part_lights_uav[i] = {};
		}
		s_part_lights_alloc = false;
		s_part_lights_active = false;
	}

	bool ensure_part_lights_resources()
	{
		if (s_part_lights_alloc && s_part_lights_tex[0] && s_part_lights_tex[1])
			return true;
		static const char* kNames[2] = { "$user$rtx_part_lights", "$user$rtx_rain_lights" };
		for (int i = 0; i < 2; ++i)
		{
			if (!s_part_lights_uav[i].cpu.ptr && !alloc_view(s_part_lights_uav[i]))
			{
				release_part_lights();
				return false;
			}
			D3D11_TEXTURE2D_DESC d = {};
			d.Width = kVolX * kVolTiles;
			d.Height = kVolY * kVolTiles;
			d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
			d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
			d.Usage = D3D11_USAGE_DEFAULT;
			d.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
			if (FAILED(HW.pDevice->CreateTexture2D(&d, nullptr, &s_part_lights_tex[i])))
			{
				release_part_lights();
				return false;
			}
			D3D12_UNORDERED_ACCESS_VIEW_DESC u = {};
			u.Format = d.Format;
			u.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
			HW.pDevice->Native()->CreateUnorderedAccessView(s_part_lights_tex[i]->Native(), nullptr, &u, s_part_lights_uav[i].cpu);
			s_part_lights_ref[i] = DEV->_CreateTexture(kNames[i]);
			s_part_lights_ref[i]->surface_set(s_part_lights_tex[i]);
		}
		s_part_lights_alloc = true;
		return true;
	}

	bool ensure_fog_lights()
	{
		const DXGI_FORMAT history_format = (ps_rtx_fog_fixes & 4) ? DXGI_FORMAT_R32G32B32A32_FLOAT : DXGI_FORMAT_R16G16B16A16_FLOAT;
		if (s_fl_alloc && s_fl_tex[0]->Native()->GetDesc().Format == history_format) return true;
		if (s_fl_alloc)
		{
			HW.pContext->Synchronize(); HW.pDevice->WaitIdle(); release_fog_lights();
		}
		for (int i = 0; i < 3; ++i)
		{
			D3D11_TEXTURE2D_DESC d = {};
			d.Width = kFogX * kVolTiles; d.Height = kFogY * kVolTiles;
			d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
			d.Format = i < 2 ? history_format : DXGI_FORMAT_R16G16B16A16_FLOAT;
			d.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
			if (!alloc_view(s_fl_srv[i]) || !alloc_view(s_fl_uav[i]) || FAILED(HW.pDevice->CreateTexture2D(&d, nullptr, &s_fl_tex[i])))
			{
				release_fog_lights(); return false;
			}
			D3D12_UNORDERED_ACCESS_VIEW_DESC u = {};
			u.Format = d.Format; u.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
			HW.pDevice->Native()->CreateUnorderedAccessView(s_fl_tex[i]->Native(), nullptr, &u, s_fl_uav[i].cpu);
			D3D12_SHADER_RESOURCE_VIEW_DESC v = {};
			v.Format = d.Format; v.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
			v.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; v.Texture2D.MipLevels = 1;
			HW.pDevice->Native()->CreateShaderResourceView(s_fl_tex[i]->Native(), &v, s_fl_srv[i].cpu);
		}
		s_fl_alloc = true;
		return true;
	}

	bool trace_fog_lights(const std::array<float, kConstants>& fog, const std::vector<Read>& reads, D3D12_GPU_VIRTUAL_ADDRESS env_va)
	{
		if (!ps_rtx_fog_lights || !create_pipeline(L"rt_fog_lights.hlsl", s_fl_pso, s_fl_failed) || !ensure_fog_lights())
		{
			s_fl_last_frame = 0; return false;
		}
		// RTX: fire flicker and NPC torches must not reset every froxel's history every frame.
		// The shader validates/rescales history against the current unshadowed contribution at that froxel.
		const bool reset = s_fl_last_frame == 0 || Device.dwFrame - s_fl_last_frame > 3 ||
		                   Device.dwPrecacheFrame || Device.vCameraPosition.distance_to(s_fl_prev_pos) > 5.f ||
		                   s_fl_prev_fixes != ps_rtx_fog_fixes || s_fl_prev_g != ps_rtx_fog_phase_g;
		u32 players = 0;
		for (u32 i=0; s_gi_lights_ptr && i<s_gi_lights_n; ++i) players += s_gi_lights_ptr[s_env_ring_slot*kLightsMax+i].player;
		const bool player_reset = s_fl_prev_torch != ps_rtx_fog_torch || players != s_fl_prev_players || Device.vCameraDirection.dotproduct(s_fl_prev_dir) < 0.999f ||
		                          Device.vCameraPosition.distance_to(s_fl_prev_pos) > 0.15f;
		const u32 curr = s_fl_idx & 1u, prev = curr ^ 1u;
		std::array<float, kConstants> c = {};
		Fmatrix current_vp;
		common_constants(c.data(), kFogX, kFogY, Device.dwFrame, &current_vp);
		u32* cu = reinterpret_cast<u32*>(c.data());
		c[19] = ps_rtx_fog_density; // RTX: the medium's own density, no SSS height fog
		cu[20] = s_fl_uav[2].index; c[21] = ps_rtx_fog_lights_gain;
		cu[23] = kMaskStatic | (ps_rtx_trees ? kMaskTrees : 0) | (ps_rtx_dyn ? kMaskDyn : 0);
		c[24] = fog[28]; c[25] = fog[31]; c[26] = 0.f; // RTX: no SSS height
		cu[27] = reset ? 0xFFFFFFFFu : s_fl_srv[prev].index;
		memcpy(c.data() + 28, &s_fl_prev_vp, sizeof(Fmatrix));
		c[44] = s_fl_prev_pos.x; c[45] = s_fl_prev_pos.y; c[46] = s_fl_prev_pos.z;
		cu[47] = (reset ? 1u : 0u) | ((player_reset && (ps_rtx_fog_fixes & 4)) ? 2u : 0u);
		dx12::Resource* hist = s_fl_tex[prev]; dx12::Resource* out = s_fl_tex[curr]; dx12::Resource* combined = s_fl_tex[2];
		ID3D12PipelineState* pso = s_fl_pso;
		ID3D12RootSignature* root = s_root;
		ID3D12Resource* tlas = s_scene.tlas;
		ID3D12DescriptorHeap* heap = HW.pContext->ShaderVisibleHeap();
		const auto geom = s_scene.geom_base_buf->GetGPUVirtualAddress();
		auto uav = HW.pContext->ShaderVisibleHeap()->GetGPUDescriptorHandleForHeapStart();
		uav.ptr += u64(s_fl_uav[curr].index) * HW.pDevice->Native()->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
		RCache.OnFrameEnd();
		HW.pContext->ExecuteNative([=](dx12::Context::NativeRecorder& r) {
			for (const Read& x : reads) r.Transition(x.res, x.state);
			r.Transition(hist, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
			r.Transition(out, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
			r.Transition(combined, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
			auto* l = r.List();
			l->SetDescriptorHeaps(1, &heap); l->SetComputeRootSignature(root); l->SetPipelineState(pso);
			l->SetComputeRoot32BitConstants(0, kConstants, c.data(), 0);
			l->SetComputeRootShaderResourceView(1, tlas->GetGPUVirtualAddress());
			l->SetComputeRootDescriptorTable(2, uav);
			l->SetComputeRootShaderResourceView(4, geom); l->SetComputeRootConstantBufferView(5, env_va);
			l->Dispatch((kFogX + 7) / 8, (kFogY + 7) / 8, kVolZ);
			r.Transition(out, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
			r.Transition(combined, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
		});
		RCache.OnFrameEnd();
		s_fl_prev_vp = current_vp; s_fl_prev_pos = Device.vCameraPosition;
		s_fl_last_frame = Device.dwFrame; s_fl_idx ^= 1u;
		s_fl_prev_fixes = ps_rtx_fog_fixes; s_fl_prev_g = ps_rtx_fog_phase_g; s_fl_prev_torch = ps_rtx_fog_torch;
		s_fl_prev_dir = Device.vCameraDirection; s_fl_prev_players = players;
		return true;
	}

	void release_fog_all()
	{
		release_fog_denoiser();
		s_fog_nrd_used = false;
		release_fog_lights();
		release_part_lights();
		if (s_fog_far_ref._get()) s_fog_far_ref->surface_set(nullptr);
		s_fog_far_ref = nullptr;
		safe_release(s_fog_far_tex);
		if (s_fog_far_uav.cpu.ptr && HW.pContext) HW.pContext->FreeStaticDescriptor(s_fog_far_uav.cpu);
		s_fog_far_uav = {};
		if (s_fog_ref._get())
			s_fog_ref->surface_set(nullptr);
		s_fog_ref = nullptr;
		safe_release(s_fog_tex);
		if (s_fog_alloc && HW.pContext)
			HW.pContext->FreeStaticDescriptor(s_fog_uav_cpu);
		s_fog_alloc = false;
		s_fog_active = false;
		if (s_haze_ref._get())
			s_haze_ref->surface_set(nullptr);
		s_haze_ref = nullptr;
		safe_release(s_haze_tex);
		if (s_haze_alloc && HW.pContext)
			HW.pContext->FreeStaticDescriptor(s_haze_uav.cpu);
		s_haze_alloc = false;
		s_haze_active = false;
	}

	// Explicit diagnostic only: submit, wait, then read the actual FP32 GPU results.
	// Never infer a passed numerical test from shader compilation or a CPU reimplementation.
	void validate_fog_transport()
	{
		static bool latched = false;
		if (ps_rtx_fog_debug != 20) { latched = false; return; }
		if (latched) return;
		latched = true;
		ID3D12PipelineState* test_pso = nullptr; bool failed = false;
		if (!create_pipeline(L"rt_fog_validate.hlsl", test_pso, failed)) return;
		ID3DTexture2D* output = nullptr; StaticView view = {};
		D3D11_TEXTURE2D_DESC d = {};
		d.Width = 32; d.Height = d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
		d.Format = DXGI_FORMAT_R32G32B32A32_FLOAT; d.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
		if (FAILED(HW.pDevice->CreateTexture2D(&d, nullptr, &output)) || !alloc_view(view))
		{ safe_release(output); safe_release(test_pso); return; }
		D3D12_UNORDERED_ACCESS_VIEW_DESC u = {}; u.Format = d.Format; u.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
		auto* dev = HW.pDevice->Native();
		dev->CreateUnorderedAccessView(output->Native(), nullptr, &u, view.cpu);
		auto desc = output->Native()->GetDesc();
		D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp = {}; u64 bytes = 0;
		dev->GetCopyableFootprints(&desc, 0, 1, 0, &fp, nullptr, nullptr, &bytes);
		auto* rb = create_buffer(bytes, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST);
		if (rb)
		{
			auto* heap = HW.pContext->ShaderVisibleHeap(); auto gpu = heap->GetGPUDescriptorHandleForHeapStart();
			gpu.ptr += u64(view.index) * dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
			auto* root = s_root;
			RCache.OnFrameEnd();
			HW.pContext->ExecuteNative([=](dx12::Context::NativeRecorder& r) {
				r.Transition(output, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
				auto* l = r.List(); l->SetDescriptorHeaps(1, &heap); l->SetComputeRootSignature(root);
				l->SetPipelineState(test_pso); l->SetComputeRootDescriptorTable(2, gpu); l->Dispatch(1,1,1);
				r.Transition(output, D3D12_RESOURCE_STATE_COPY_SOURCE);
				D3D12_TEXTURE_COPY_LOCATION src = {}, dst = {};
				src.pResource = output->Native(); src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
				dst.pResource = rb; dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; dst.PlacedFootprint = fp;
				r.List()->CopyTextureRegion(&dst,0,0,0,&src,nullptr);
			});
			HW.pContext->Synchronize(); HW.pDevice->WaitIdle();
			float* data = nullptr; D3D12_RANGE range = {0, SIZE_T(bytes)};
			if (SUCCEEDED(rb->Map(0, &range, reinterpret_cast<void**>(&data))))
			{
				for (u32 i=0; i<32; ++i)
					Msg("* RTX FogTest %u: %.9g %.9g %.9g %.9g", i, data[i*4], data[i*4+1], data[i*4+2], data[i*4+3]);
				D3D12_RANGE empty = {}; rb->Unmap(0, &empty);
			}
			else Msg("! RTX FogTest: readback failed");
		}
		safe_release(rb); safe_release(output); safe_release(test_pso);
		HW.pContext->FreeStaticDescriptor(view.cpu);
	}

	bool ensure_fog_far()
	{
		if (s_fog_far_tex) return true;
		if (!s_fog_far_uav.cpu.ptr && !alloc_view(s_fog_far_uav)) return false;
		D3D11_TEXTURE2D_DESC d = {};
		d.Width = kFogX; d.Height = kFogY;
		d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
		d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
		d.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
		if (FAILED(HW.pDevice->CreateTexture2D(&d, nullptr, &s_fog_far_tex))) return false;
		D3D12_UNORDERED_ACCESS_VIEW_DESC u = {};
		u.Format = d.Format; u.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
		HW.pDevice->Native()->CreateUnorderedAccessView(s_fog_far_tex->Native(), nullptr, &u, s_fog_far_uav.cpu);
		s_fog_far_ref = DEV->_CreateTexture("$user$rtx_fog_far");
		s_fog_far_ref->surface_set(s_fog_far_tex);
		return true;
	}

	bool ensure_fog_resources()
	{
		const DXGI_FORMAT format = (ps_rtx_fog_fixes & 64) ? DXGI_FORMAT_R32G32B32A32_FLOAT : DXGI_FORMAT_R16G16B16A16_FLOAT;
		if (s_fog_tex && s_fog_tex->Native()->GetDesc().Format == format) return true;
		if (s_fog_tex)
		{
			HW.pContext->Synchronize(); HW.pDevice->WaitIdle();
			s_fog_ref->surface_set(nullptr); safe_release(s_fog_tex);
		}
		if (!s_fog_alloc)
		{
			if (!HW.pContext->AllocStaticDescriptor(&s_fog_uav_cpu, &s_fog_uav_gpu))
				return false;
			s_fog_alloc = true;
		}
		D3D11_TEXTURE2D_DESC d = {};
		d.Width = kFogX * kVolTiles; d.Height = kFogY * kVolTiles; d.MipLevels = d.ArraySize = 1;
		d.Format = format;
		d.SampleDesc.Count = 1; d.Usage = D3D11_USAGE_DEFAULT;
		d.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
		if (FAILED(HW.pDevice->CreateTexture2D(&d, nullptr, &s_fog_tex)))
			return false;
		D3D12_UNORDERED_ACCESS_VIEW_DESC u = {};
		u.Format = format;
		u.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
		HW.pDevice->Native()->CreateUnorderedAccessView(s_fog_tex->Native(), nullptr, &u, s_fog_uav_cpu);
		s_fog_ref = DEV->_CreateTexture(kFogTexName);
		s_fog_ref->surface_set(s_fog_tex);
		return true;
	}

	bool ensure_haze_resources()
	{
		if (s_haze_tex)
			return true;
		if (!s_haze_alloc)
		{
			if (!alloc_view(s_haze_uav))
				return false;
			s_haze_alloc = true;
		}
		D3D11_TEXTURE2D_DESC d = {};
		d.Width = kFogX * kVolTiles; d.Height = kFogY * kVolTiles; d.MipLevels = d.ArraySize = 1;
		d.Format = DXGI_FORMAT_R16G16_FLOAT;
		d.SampleDesc.Count = 1; d.Usage = D3D11_USAGE_DEFAULT;
		d.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
		if (FAILED(HW.pDevice->CreateTexture2D(&d, nullptr, &s_haze_tex)))
			return false;
		D3D12_UNORDERED_ACCESS_VIEW_DESC u = {};
		u.Format = DXGI_FORMAT_R16G16_FLOAT;
		u.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
		HW.pDevice->Native()->CreateUnorderedAccessView(s_haze_tex->Native(), nullptr, &u, s_haze_uav.cpu);
		s_haze_ref = DEV->_CreateTexture(kHazeTexName);
		s_haze_ref->surface_set(s_haze_tex);
		return true;
	}
}

bool fog_active()
{
	return s_fog_active;
}

// Replacement is per selected source and per completed frame: capped-out lights retain raster cones/maps.
bool fog_light_replaced(light* L)
{
	if (!L || !ps_rtx_fog_lights || !ps_rtx_fog || !s_fog_active || s_fl_last_frame != Device.dwFrame)
		return false;
	const light* key = L->flags.type == IRender_Light::OMNIPART && L->m_parent ? L->m_parent : L;
	return std::find(s_gi_lights_prev.begin(), s_gi_lights_prev.end(), key) != s_gi_lights_prev.end();
}

bool fog_shafts_active()
{
	return s_fog_active && s_haze_active;
}

void fog_volume(CRenderTarget* t)
{
	validate_fog_transport();
	s_fog_active = false;
	s_haze_active = false;
	if (!t || !ps_rtx_fog || !s_vol_active || !s_vol_tex[0] || !s_vol_tex[1])
		return;
	const bool haze = ps_rtx_fog_shafts && !(ps_rtx_fog_fixes & 1) && ensure_haze_resources();
	if (!create_pipeline(L"rt_fog.hlsl", s_fog_pso, s_fog_failed) || !ensure_fog_resources() || !ensure_fog_far())
		return;

	const u32 vis_idx = (s_vol_idx ^ 1u) & 1u; // sun_volume wrote this one and flipped the index
	auto& env = *g_pGamePersistent->Environment().CurrentEnv; // the mixer: fog_near/fog_far as binder_fog_params reads them

	std::array<float, kConstants> c = {};
	common_constants(c.data(), kFogX, kFogY, 0);
	u32* cu = reinterpret_cast<u32*>(c.data());
	{
		const float n = env.fog_near, f = env.fog_far;
		const float r = 1.f / _max(f - n, 1e-3f);
		c[28] = -n * r; c[29] = n; c[30] = f; c[31] = r; // as binder_fog_params
	}
	c[32] = env.fog_color.x; c[33] = env.fog_color.y; c[34] = env.fog_color.z;
	cu[35] = s_vol_srv[vis_idx].index;
	c[36] = ps_rtx_fog_density; c[37] = _max(ps_rtx_fog_haze, 0.f); c[38] = 0.f; // RTX,: y extra haze 1/m
	c[39] = ps_rtx_fog_sun;
	cu[42] = s_fog_far_uav.index;
	c[43] = ps_rtx_fog_tint;
	c[44] = ps_rtx_fog_bright;
	cu[27] = haze ? s_haze_uav.index : 0xFFFFFFFFu; // g_haze_uav

	std::vector<Read> reads;
	reads.push_back({ s_vol_tex[vis_idx], D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE });
	// the DDGI probes light the fog (sky they see, occlusion, bounce)
	if (s_gi_irr && s_gi_dist && s_gi_state)
	{
		reads.push_back({ s_gi_irr, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE });
		reads.push_back({ s_gi_dist, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE });
		reads.push_back({ s_gi_state, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE });
	}
	const D3D12_GPU_VIRTUAL_ADDRESS env_va = update_env_constants(reads, true);
	if (!env_va)
		return;

	// RTX: ray queries read alpha-tested geometry as well as the environment.
	if (ps_rtx_fog_lights)
	{
		std::vector<Read> alpha_reads; scene_reads(alpha_reads, false);
		reads.insert(reads.end(), alpha_reads.begin(), alpha_reads.end());
	}
	const bool locals = trace_fog_lights(c, reads, env_va);
	cu[40] = locals ? s_fl_srv[2].index : 0xFFFFFFFFu;
	const bool use_nrd = locals && ps_rtx_fog_denoiser && !(ps_rtx_fog_fixes & 8);
	if (!use_nrd && s_fog_nrd_used)
	{
		HW.pContext->Synchronize(); HW.pDevice->WaitIdle(); release_fog_denoiser();
	}
	cu[41] = use_nrd ? denoise_fog_lights(Device.dwPrecacheFrame != 0) : 0xFFFFFFFFu;
	s_fog_nrd_used = use_nrd;
	dx12::Resource* far_res = s_fog_far_tex;
	dx12::Resource* out_res = s_fog_tex;
	dx12::Resource* haze_res = haze ? s_haze_tex : nullptr;
	ID3D12PipelineState* pso = s_fog_pso;
	ID3D12RootSignature* root = s_root;
	ID3D12Resource* tlas = s_scene.tlas;
	ID3D12DescriptorHeap* heap = HW.pContext->ShaderVisibleHeap();
	const D3D12_GPU_VIRTUAL_ADDRESS geom_va = s_scene.geom_base_buf ? s_scene.geom_base_buf->GetGPUVirtualAddress() : 0;
	const D3D12_GPU_DESCRIPTOR_HANDLE uav = s_fog_uav_gpu;

	RCache.OnFrameEnd();
	HW.pContext->ExecuteNative([=](dx12::Context::NativeRecorder& r) {
		for (const Read& x : reads)
			r.Transition(x.res, x.state);
		r.Transition(out_res, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		r.Transition(far_res, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		if (haze_res)
			r.Transition(haze_res, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		ID3D12GraphicsCommandList* l = r.List();
		l->SetDescriptorHeaps(1, &heap);
		l->SetComputeRootSignature(root);
		l->SetPipelineState(pso);
		l->SetComputeRoot32BitConstants(0, kConstants, c.data(), 0);
		if (tlas)
			l->SetComputeRootShaderResourceView(1, tlas->GetGPUVirtualAddress());
		l->SetComputeRootDescriptorTable(2, uav);
		l->SetComputeRootShaderResourceView(4, geom_va);
		l->SetComputeRootConstantBufferView(5, env_va);
		l->Dispatch((kFogX + 7) / 8, (kFogY + 7) / 8, 1);
		r.Transition(out_res, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
		r.Transition(far_res, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
		if (haze_res)
			r.Transition(haze_res, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
	});
	RCache.OnFrameEnd();
	static int reported_locals = -1;
	if (reported_locals != int(locals))
	{
		u32 players = 0, volumes = 0;
		for (u32 i = 0; s_gi_lights_ptr && i < s_gi_lights_n; ++i)
		{
			const auto& L = s_gi_lights_ptr[s_env_ring_slot * kLightsMax + i];
			players += L.player; volumes += L.haze > 0.f ? 1u : 0u;
		}
		Msg("* RTX (036): fog local lights %s, %u sources (%u player, %u volumetric)", locals ? "on" : "off", s_gi_lights_n, players, volumes);
		reported_locals = int(locals);
	}
	s_fog_active = true;
	s_haze_active = haze;
}

bool part_lights_active()
{
	return s_part_lights_active;
}

void part_lights(CRenderTarget* t)
{
	s_part_lights_active = false;
	if (!t || !ps_rtx_enable || !ps_rtx_particles || !ps_rtx_particles_lights ||
	    (!ps_rtx_particles_lit && !ps_rtx_rain_lit) || !s_scene.ready || s_gi_lights_n == 0)
		return;
	if (!create_pipeline(L"rt_part_lights.hlsl", s_pl_pso, s_pl_failed) || !ensure_part_lights_resources())
		return;

	std::vector<Read> reads;
	u32 vis_srv_idx = 0xFFFFFFFFu;
	if (ps_rtx_fog_lights && ps_rtx_fog && fog_active() && s_fl_last_frame == Device.dwFrame && (ps_rtx_fog_fixes & 2))
	{
		const u32 last_fl = (s_fl_idx ^ 1u) & 1u;
		if (s_fl_tex[last_fl] && s_fl_srv[last_fl].cpu.ptr)
		{
			reads.push_back({ s_fl_tex[last_fl], D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE });
			vis_srv_idx = s_fl_srv[last_fl].index;
		}
	}

	const D3D12_GPU_VIRTUAL_ADDRESS env_va = update_env_constants(reads, true);
	if (!env_va)
		return;

	std::array<float, kConstants> c = {};
	common_constants(c.data(), kVolX, kVolY, Device.dwFrame);
	u32* cu = reinterpret_cast<u32*>(c.data());
	cu[27] = s_part_lights_uav[1].index;
	cu[28] = vis_srv_idx;
	c[29] = ps_rtx_fog_phase_g;
	c[30] = _max(ps_rtx_fog_torch, 0.f);

	dx12::Resource* out0 = s_part_lights_tex[0];
	dx12::Resource* out1 = s_part_lights_tex[1];
	ID3D12PipelineState* pso = s_pl_pso;
	ID3D12RootSignature* root = s_root;
	ID3D12Resource* tlas = s_scene.tlas;
	ID3D12DescriptorHeap* heap = HW.pContext->ShaderVisibleHeap();
	const D3D12_GPU_VIRTUAL_ADDRESS geom_va = s_scene.geom_base_buf ? s_scene.geom_base_buf->GetGPUVirtualAddress() : 0;
	auto uav = heap->GetGPUDescriptorHandleForHeapStart();
	uav.ptr += u64(s_part_lights_uav[0].index) * HW.pDevice->Native()->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

	RCache.OnFrameEnd();
	HW.pContext->ExecuteNative([=](dx12::Context::NativeRecorder& r) {
		for (const Read& x : reads)
			r.Transition(x.res, x.state);
		r.Transition(out0, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		r.Transition(out1, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		ID3D12GraphicsCommandList* l = r.List();
		l->SetDescriptorHeaps(1, &heap);
		l->SetComputeRootSignature(root);
		l->SetPipelineState(pso);
		l->SetComputeRoot32BitConstants(0, kConstants, c.data(), 0);
		if (tlas)
			l->SetComputeRootShaderResourceView(1, tlas->GetGPUVirtualAddress());
		l->SetComputeRootDescriptorTable(2, uav);
		if (geom_va)
			l->SetComputeRootShaderResourceView(4, geom_va);
		l->SetComputeRootConstantBufferView(5, env_va);
		l->Dispatch((kVolX + 7) / 8, (kVolY + 7) / 8, kVolZ);
		r.Transition(out0, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
		r.Transition(out1, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
	});
	RCache.OnFrameEnd();
	s_part_lights_active = true;
}

// RTX: the fog colour lookup shared by screenspace_fog.h and the shaders that blend fog themselves (guarded, so a
// shader that gets it from both places compiles). P: view-space position; hpos: SV_Position of a pixel shader.
#define RTX_FOG_MATH(...) #__VA_ARGS__
const char* kRtxFogMathDecl =
#include "rtx/rt_fog_math.hlsli"
;
#undef RTX_FOG_MATH
const xr_string kRtxFogDecl = xr_string("#ifndef RTX_FOG_DECL\n#define RTX_FOG_DECL\n") + kRtxFogMathDecl + "\n" +
    "Texture2D<float4> s_rtx_fog;\n"
    "uniform float4 rtx_fog;\n"
    "uniform float4 rtx_fog_ctl; // diagnostic mode, fix mask, phase, torch\n"
    "uniform float4 rtx_fog_med; // RTX: x rt_fog_density, y camera world height\n"
    "uniform float4 rtx_fog_vy;  // RTX: view -> world y row\n"
    "Texture2D<float4> s_rtx_fog_far;\n"
    "float rtx_fog_decode_ch(float c)\n"
    "{\n"
    " c=max(c,0.0f);\n"
    " return pow(c,2.2f); // GAMMA srgb.h, the inverse of its LinearTosRGB\n"
    "}\n"
    "float3 rtx_fog_decode(float3 c)\n"
    "{\n"
    " return float3(rtx_fog_decode_ch(c.r),rtx_fog_decode_ch(c.g),rtx_fog_decode_ch(c.b));\n"
    "}\n"
    "float rtx_fog_encode_ch(float c)\n"
    "{\n"
    " c=max(c,0.0f);\n"
    " return pow(c,1.0f/2.2f); // GAMMA srgb.h, before its tonemap\n"
    "}\n"
    "float3 rtx_fog_encode(float3 c)\n"
    "{\n"
    " return float3(rtx_fog_encode_ch(c.r),rtx_fog_encode_ch(c.g),rtx_fog_encode_ch(c.b));\n"
    "}\n"
    "float4 rtx_fog_tap(float2 xy, float z, float receiver_depth)\n"
    "{\n"
    " const float2 dims=float2(320,180);\n"
    " float2 tile=float2(fmod(z,8.0f),floor(z/8.0f))*dims;\n"
    " // RTX: this is a continuous air field, not a low-resolution image of foreground surfaces.\n"
    " // Its integral is stopped at the full-resolution receiver depth below. Never switch to a nearest cell.\n"
    " float2 c=clamp(xy,0.5f,dims-0.5f);\n"
    " return s_rtx_fog.SampleLevel(smp_linear,(tile+c)/(dims*8.0f),0);\n"
    "}\n"
    "float4 rtx_fog_column(int2 cell,float z,float fraction)\n"
    "{\n"
    " cell=clamp(cell,int2(0,0),int2(319,179));\n"
    " int2 tile=int2(fmod(z,8.0f),floor(z/8.0f))*int2(320,180);\n"
    " float4 b=s_rtx_fog.Load(int3(tile+cell,0));\n"
    " float4 a=float4(0,0,0,1);\n"
    " if(z>0.5f) {tile=int2(fmod(z-1.0f,8.0f),floor((z-1.0f)/8.0f))*int2(320,180);a=s_rtx_fog.Load(int3(tile+cell,0));}\n"
    " return fog_partial(a,b,fraction);\n"
    "}\n"
    "float4 rtx_fog_integral(float3 P,float weather_amount)\n"
    "{\n"
    " float2 ndc=float2(P.x*rtx_fog.z,P.y*rtx_fog.w)/max(P.z,1e-3f);\n"
    " float2 xy=float2(ndc.x*0.5f+0.5f,0.5f-ndc.y*0.5f)*float2(320,180);\n"
    " float d=max(length(P),0.0f);\n"
    " float z=clamp(floor(log2(max(d,0.5f)/0.5f)/log2(400.0f)*64.0f),0.0f,63.0f);\n"
    " float d0=z<0.5f?0.0f:0.5f*exp2(z/64.0f*log2(400.0f));\n"
    " float d1=0.5f*exp2((z+1.0f)/64.0f*log2(400.0f));\n"
    " float4 a=z<0.5f?float4(0,0,0,1):rtx_fog_tap(xy,z-1.0f,P.z);\n"
    " float4 b=rtx_fog_tap(xy,z,P.z);\n"
    " // RTX: integrate only the occupied fraction of the final slice, in optical depth.\n"
    " float q=saturate((d-d0)/max(d1-d0,1e-5f));\n"
    " float step_t=saturate(b.a/max(a.a,1e-6f));\n"
    " float part_t=pow(max(step_t,1e-6f),q);\n"
    " float weight=step_t<0.9999f?(1.0f-part_t)/max(1.0f-step_t,1e-6f):q;\n"
    " float4 result=float4(a.rgb+max(b.rgb-a.rgb,0.0f)*weight,a.a*part_t);\n"
    " if((uint(rtx_fog_ctl.y)&128u)!=0u)\n"
    " {\n"
    "  float2 f=frac(xy-0.5f);int2 cell=int2(floor(xy-0.5f));\n"
    "  // A 3D prefix has no representative surface depth. Each tap stops at the accepted leaf OR background hit.\n"
    "  // Filter transport pairs with identical weights; never fetch a neighbour's surface-terminated fog.\n"
    "  float4 c00=rtx_fog_column(cell,z,q),c10=rtx_fog_column(cell+int2(1,0),z,q);\n"
    "  float4 c01=rtx_fog_column(cell+int2(0,1),z,q),c11=rtx_fog_column(cell+int2(1,1),z,q);\n"
    "  result=lerp(lerp(c00,c10,f.x),lerp(c01,c11,f.x),f.y);\n"
    " }\n"

    " if(d>200.0f)\n"
    " {\n"
    "  // Weather continues beyond the grid; local sources cannot become a flat colour painted into distant fog.\n"
    "  // 0.0003 matches kFogClearAirSigma: air density never depends on a light switch.\n"
    "  // RTX: the medium's own optical depth to the pixel, not the SSS amount the caller passes\n"
    "  float y_end=dot(P,rtx_fog_vy.xyz)+rtx_fog_med.y;\n"
    "  float target_t=min(result.a,exp(-fog_tau_path(d,rtx_fog_med.y,y_end,fog_params.x,fog_params.w,rtx_fog_med.x)-0.0003f*d));\n"
    "  // Do not recover far radiance by subtracting nearly equal half-precision prefixes.\n"
    "  float2 uv=clamp(xy/float2(320,180),0.5f/float2(320,180),1.0f-0.5f/float2(320,180));\n"
    "  float3 far_light=max(s_rtx_fog_far.SampleLevel(smp_linear,uv,0).rgb,0.0f);\n"
    "  result.rgb+=(result.a-target_t)*far_light;\n"
    "  result.a=target_t;\n"
    " }\n"
    " return result;\n"
    "}\n"
    "float3 rtx_fog_blend(float3 P,float3 encoded_colour,float3 fallback,float weather_amount)\n"
    "{\n"
    " if(rtx_fog.x<0.5f) return lerp(encoded_colour,fallback,weather_amount);\n"
    " float4 fog=rtx_fog_integral(P,weather_amount);\n"
    " if(rtx_fog_ctl.x==1.0f) return rtx_fog_encode(fog.aaa);\n"
    " if(rtx_fog_ctl.x==2.0f || rtx_fog_ctl.x==3.0f) return rtx_fog_encode(fog.rgb);\n"
    " if(rtx_fog_ctl.x>=4.0f && rtx_fog_ctl.x<=6.0f) return saturate(fog.rgb/max(1.0f-fog.a,1e-5f));\n"
    " // The caller expects encoded HDR for GAMMA's tonemap; composition itself is strictly linear.\n"
    " return rtx_fog_encode(rtx_fog_decode(encoded_colour)*fog.a+fog.rgb);\n"
    "}\n"
    "float3 rtx_fog_blend_px(float4 hpos,float3 encoded_colour,float3 fallback,float weather_amount)\n"
    "{\n"
    " // Pixel SV_Position.w is reciprocal clip W, not view depth.\n"
    " float z=rcp(max(hpos.w,1e-6f));\n"
    " float3 P=float3((hpos.xy*pos_decompression_params.zw-pos_decompression_params.xy)*z,z);\n"
    " return rtx_fog_blend(P,encoded_colour,fallback,weather_amount);\n"
    "}\n"
    "#endif\n";

// RTX: the shaders that blend the fog colour themselves take it from the ray traced fog too: the SSS water
// (ssfx_water.ps, after patch_water_shader), the old water (water.ps), the low quality models (model_def_lq.ps) and the
// fog portals (portal.vs). Their amount of fog is the same formula, so only the colour changes. Particles need nothing:
// they fade out by alpha over the fogged scene. text holds the source as it stands (maybe patched already).
bool patch_fog_users(LPCSTR file, xr_string& text)
{
	LPCSTR base = file;
	for (LPCSTR p = file; *p; ++p)
		if (*p == '\\' || *p == '/')
			base = p + 1;
	if (!stricmp(base, "combine_1.ps"))
	{
		if (text.find("RTX_FOG_LINEAR_COMBINE") != xr_string::npos) return false;
		size_t sky = 0, end = xr_string::npos;
		while ((sky = text.find("skyblend", sky)) != xr_string::npos)
		{
			const size_t nl = text.rfind('\n', sky);
			const size_t line = nl == xr_string::npos ? 0 : nl + 1;
			const size_t comment = text.find("//", line);
			const size_t semi = text.find(';', sky);
			const size_t eq = text.find('=', sky);
			if ((comment == xr_string::npos || comment > sky) && semi != xr_string::npos && eq < semi)
			{
				end = semi; break;
			}
			sky += 8;
		}
		if (end == xr_string::npos) return false;
		// RTX: GAMMA's own rule is kept as is: combine_1 blends over the sky already drawn (INVSRCALPHA/SRCALPHA) with
		// alpha = skyblend = fog^3, fog being the weather's distance amount only (SSFX_HEIGHT_FOG's return, no height layer).
		// zeroed it (fogged-out geometry stayed on screen as white tree lines); first fed it our transmittance, which
		// includes the ground layer, and near trees turned see-through in dense fog (psi storm). The weather decides when the
		// distance gives way to the sky; our medium only colours what is in front of it.
		text.insert(0, "#define RTX_FOG_LINEAR_COMBINE 1\n");
		Msg("* RTX (040): combine_1: linear RT fog, GAMMA skyblend (weather distance amount) kept");
		return true;
	}
	struct Edit { const char* file; const char* from; const char* to; };
	static const Edit kEdits[] = {
		{ "ssfx_water.ps", "acc = lerp(fog_color, acc, fogging);", "acc = rtx_fog_blend(Pv, acc, fog_color.rgb, 1.0f-fogging);" },
		// SSS 23 water.ps (the non-soft and the soft water branch)
		{ "water.ps", "final 		= lerp(fog_color, final, I.fog);", "final 		= rtx_fog_blend_px(I.hpos, final, fog_color.rgb, 1.0f-I.fog);" },
		{ "water.ps", "final 		= lerp(fog_color, final, I.fog);", "final 		= rtx_fog_blend_px(I.hpos, final, fog_color.rgb, 1.0f-I.fog);" },
		{ "model_def_lq.ps", "float  fog:			FOG;", "float  fog:			FOG;\n\tfloat4 hpos:		SV_Position; // RTX: as model_def_lq.vs writes it" },
		{ "model_def_lq.ps", "final = lerp(fog_color, final, I.fog);", "final = rtx_fog_blend_px(I.hpos, final, fog_color.rgb, 1.0f-I.fog);" },
		{ "portal.vs", "o.c.rgb 	= lerp(fog_color, v.color, o.fog * o.fog);",
		  "o.c.rgb 	= rtx_fog_blend(mul(m_V, v.pos), v.color, fog_color.rgb, 1.0f-o.fog*o.fog);" },
	};
	u32 want = 0, done = 0;
	for (const Edit& e : kEdits)
	{
		if (stricmp(base, e.file))
			continue;
		++want;
		const size_t at = text.find(e.from);
		if (at == xr_string::npos)
			continue;
		text.replace(at, strlen(e.from), e.to);
		++done;
	}
	if (!want)
		return false;
	if (done != want || text.find("RTX_FOG_DECL") != xr_string::npos)
	{
		if (done != want)
			Msg("! RTX: %s: %u of %u fog colour places matched, left as it was", base, done, want);
		return false;
	}
	// declarations after the last #include (they need common.h: smp_linear, pos_decompression_params)
	size_t ins = 0;
	for (size_t inc = text.find("#include"); inc != xr_string::npos; inc = text.find("#include", inc + 8))
	{
		const size_t eol = text.find('\n', inc);
		ins = eol == xr_string::npos ? text.size() : eol + 1;
	}
	text.insert(ins, kRtxFogDecl);
	Msg("* RTX: %s: the fog colour comes from the ray traced fog (%u place(s))", base, done);
	return true;
}

// screenspace_fog.h (SSS), as #included by combine_1 and the forward shaders: SSFX_HEIGHT_FOG keeps its fog amount and
// takes the fog colour from $user$rtx_fog while rtx_fog.x is 1 (fog_volume ran this frame); otherwise the header runs as
// SSS wrote it. Only combine_1 calls SSFX_HEIGHT_FOG; the per-vertex SSFX_FOGGING is untouched (same amount of fog).
bool patch_fog_shader(LPCSTR file, LPCSTR data, u32 size, xr_string& patched)
{
	LPCSTR base = file;
	for (LPCSTR p = file; *p; ++p)
		if (*p == '\\' || *p == '/')
			base = p + 1;
	if (stricmp(base, "screenspace_fog.h"))
		return false;
	xr_string text(data, size);
	if (text.find("rtx_fog") != xr_string::npos)
		return false;
	const char* anchor = "uniform float4 ssfx_fog;";
	const char* blend = "color = lerp(color, FOG_COLOR, fogresult);";
	const size_t a = text.find(anchor);
	const size_t b = text.find(blend);
	if (a == xr_string::npos || b == xr_string::npos)
	{
		Msg("! RTX: screenspace_fog.h not patched (no ssfx_fog uniform or fog blend): the fog stays SSS's");
		return false;
	}
	text.replace(b, strlen(blend),
	             "color = rtx_fog_blend(P, color, FOG_COLOR, fogresult);");
	text.insert(a + strlen(anchor), xr_string("\n") + kRtxFogDecl);
	patched.swap(text);
	Msg("* RTX: screenspace_fog.h: the fog colour comes from the ray traced fog (rtx_fog)");
	return true;
}

// RTX: NVIDIA SHaRC world-space radiance cache + indirect diffuse traced from every pixel.
// rt_sharc_update.hlsl (sparse paths fill the cache) -> rt_sharc_resolve.hlsl (temporal merge, eviction) ->
// rt_gip.hlsl (a cosine ray per pixel, radiance from the cache at its hit) -> rt_gip_temporal.hlsl -> rt_gip_spatial.hlsl
// -> $user$rtx_gip (RGBA16F, full render resolution), read by the patched hmodel.h in place of the DDGI probe sample.
namespace
{
	const char* kGipTexName = "$user$rtx_gip";
	u32 s_sharc_cap = 0; // RTX: entries (40 bytes each: 8 hash + 16 accumulation + 16 resolved), rt_sharc_capacity
	ID3D12PipelineState* s_su_pso = nullptr; bool s_su_failed = false;
	ID3D12PipelineState* s_sr_pso = nullptr; bool s_sr_failed = false;
	ID3D12PipelineState* s_gp_pso = nullptr; bool s_gp_failed = false;
	ID3D12PipelineState* s_gt_pso = nullptr; bool s_gt_failed = false;
	ID3D12PipelineState* s_gs_pso = nullptr; bool s_gs_failed = false;
	ID3D12PipelineState* s_gn_pso = nullptr; bool s_gn_failed = false; // RTX: rt_gip_nrd_pack
	ID3D12PipelineState* s_go_pso = nullptr; bool s_go_failed = false; // RTX: rt_gip_nrd_out
	ID3D12PipelineState* s_gro_pso = nullptr; bool s_gro_failed = false; // RTX: rt_gip_raw_out (DLSS RR)
	int s_gip_prev_nrd = -1;
	bool s_gip_used_nrd = false;
	// RTX: GPU timestamps of the GIP passes (rt_stats): update, resolve, trace, denoise
	const u32 kGipTs = 5;
	ID3D12QueryHeap* s_gip_qheap = nullptr;
	ID3D12Resource* s_gip_qread = nullptr;
	u64 s_gip_qfreq = 0;
	float s_gip_ms[kGipTs - 1] = {};

	ID3D12Resource* s_sharc_buf[3] = {}; // hash entries, accumulation, resolved
	StaticView s_sharc_uav[3] = {};
	bool s_sharc_alloc = false;
	bool s_sharc_clear = true;
	bool s_sharc_fresh = false; // just created: still in COMMON

	struct GipTex
	{
		ID3DTexture2D* tex = nullptr;
		StaticView uav = {};
		StaticView srv = {};
		D3D12_CPU_DESCRIPTOR_HANDLE uav_tbl_cpu = {};
		D3D12_GPU_DESCRIPTOR_HANDLE uav_tbl_gpu = {};
		bool alloc = false;
	};
	GipTex s_gip_raw, s_gip_hist[2], s_gip_z[2], s_gip_out;
	// RTX: indirect RT light for HUD hands/weapon from DDGI + SHaRC
	ID3D12PipelineState* s_hgi_pso = nullptr;
	bool s_hgi_failed = false;
	GipTex s_hud_gi_hist[2], s_hud_gi_out;
	ref_texture s_hud_gi_tex;
	u32 s_hud_gi_w = 0, s_hud_gi_h = 0, s_hud_gi_frame = 0, s_hud_gi_last_frame = 0;
	bool s_hud_gi_reset = true, s_hud_gi_active = false;
	// RTX: 1x1 RT open-sky irradiance reference for honest flora contrast + 1/4-res RT rain exposure
	ID3D12PipelineState* s_sky_up_pso = nullptr;
	bool s_sky_up_failed = false;
	GipTex s_sky_up_out;
	ref_texture s_sky_up_tex;
	bool s_sky_up_ready = false;
	ID3D12PipelineState* s_rain_pso = nullptr;
	bool s_rain_failed = false;
	GipTex s_rain_hist[2], s_rain_out;
	ref_texture s_rain_tex;
	u32 s_rain_w = 0, s_rain_h = 0, s_rain_frame = 0, s_rain_last_frame = 0;
	bool s_rain_reset = true, s_rain_active = false;
	// RTX: shared primary hits (rt_primary_hits.hlsl), render resolution
	ID3D12PipelineState* s_ph_pso = nullptr;
	bool s_ph_failed = false;
	GipTex s_ph_tex;
	GipTex s_mat_screen, s_mat_low, s_mat_debug;
	StaticView s_mat_color_view = {};
	ID3D12Resource* s_mat_color_native = nullptr;
	ref_texture s_mat_texture, s_mat_primary_texture;
	ID3D12PipelineState* s_mat_pso = nullptr;
	bool s_mat_failed = false;
	u32 s_mat_w = 0, s_mat_h = 0;
	u32 s_ph_w = 0, s_ph_h = 0;
	// RTX: DLSS Ray Reconstruction guide buffers (rt_rr_guides.hlsl), render resolution
	ID3D12PipelineState* s_rrg_pso = nullptr;
	bool s_rrg_failed = false;
	GipTex s_rr_diff, s_rr_spec, s_rr_nrm;
	u32 s_rr_w = 0, s_rr_h = 0;
	bool s_rr_valid = false;
	ref_texture s_gip_tex;
	u32 s_gip_rw = 0, s_gip_rh = 0, s_gip_fw = 0, s_gip_fh = 0;
	u32 s_gip_frame = 0;
	u32 s_gip_last_frame = 0;
	bool s_gip_reset = true;
	bool s_gip_active = false;
	int s_gip_prev_half = -1;
	Fmatrix s_gip_prev_vp = Fidentity;
	Fvector s_gip_prev_pos = { 0.f, 0.f, 0.f };
	Fvector s_gip_prev_dir = { 0.f, 0.f, 1.f };

	bool gip_make(GipTex& g, u32 w, u32 h, DXGI_FORMAT fmt)
	{
		ID3D12Device* dev = HW.pDevice->Native();
		if (!g.alloc)
		{
			if (!alloc_view(g.uav) || !alloc_view(g.srv) || !HW.pContext->AllocStaticDescriptor(&g.uav_tbl_cpu, &g.uav_tbl_gpu))
				return false;
			g.alloc = true;
		}
		safe_release(g.tex);
		D3D11_TEXTURE2D_DESC d = {};
		d.Width = w; d.Height = h; d.MipLevels = d.ArraySize = 1;
		d.Format = fmt;
		d.SampleDesc.Count = 1; d.Usage = D3D11_USAGE_DEFAULT;
		d.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
		if (FAILED(HW.pDevice->CreateTexture2D(&d, nullptr, &g.tex)))
			return false;
		D3D12_UNORDERED_ACCESS_VIEW_DESC u = {};
		u.Format = fmt;
		u.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
		dev->CreateUnorderedAccessView(g.tex->Native(), nullptr, &u, g.uav.cpu);
		dev->CreateUnorderedAccessView(g.tex->Native(), nullptr, &u, g.uav_tbl_cpu);
		D3D12_SHADER_RESOURCE_VIEW_DESC s = {};
		s.Format = fmt;
		s.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
		s.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
		s.Texture2D.MipLevels = 1;
		dev->CreateShaderResourceView(g.tex->Native(), &s, g.srv.cpu);
		return true;
	}

	void gip_release_tex(GipTex& g)
	{
		safe_release(g.tex);
		if (g.alloc && HW.pContext)
		{
			HW.pContext->FreeStaticDescriptor(g.uav.cpu);
			HW.pContext->FreeStaticDescriptor(g.srv.cpu);
			HW.pContext->FreeStaticDescriptor(g.uav_tbl_cpu);
		}
		g = GipTex();
	}

	bool ensure_sharc()
	{
		const u32 want = 1u << u32(_max(18, _min(ps_rtx_sharc_capacity_log2, 22)));
		if (s_sharc_alloc && s_sharc_cap == want)
			return true;
		if (s_sharc_alloc)
		{
			HW.pDevice->WaitIdle();
			for (int i = 0; i < 3; ++i)
			{
				safe_release(s_sharc_buf[i]);
				if (HW.pContext)
					HW.pContext->FreeStaticDescriptor(s_sharc_uav[i].cpu);
				s_sharc_uav[i] = {};
			}
			s_sharc_alloc = false;
		}
		s_sharc_cap = want;
		const u32 kSharcCapacity = want;
		const u32 strides[3] = { 8u, 16u, 16u };
		for (int i = 0; i < 3; ++i)
		{
			s_sharc_buf[i] = create_buffer(u64(kSharcCapacity) * strides[i], D3D12_HEAP_TYPE_DEFAULT,
			                               D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COMMON);
			if (!s_sharc_buf[i] || !alloc_view(s_sharc_uav[i]))
				return false;
			D3D12_UNORDERED_ACCESS_VIEW_DESC u = {};
			u.Format = DXGI_FORMAT_UNKNOWN;
			u.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
			u.Buffer.NumElements = kSharcCapacity;
			u.Buffer.StructureByteStride = strides[i];
			HW.pDevice->Native()->CreateUnorderedAccessView(s_sharc_buf[i], nullptr, &u, s_sharc_uav[i].cpu);
		}
		s_sharc_alloc = true;
		s_sharc_clear = true;
		s_sharc_fresh = true;
		Msg("* RTX: SHaRC cache %u entries (%.0f MB)", want, double(want) * 40.0 / 1048576.0);
		return true;
	}

	// RTX: need_hist: the history of the own filter (not allocated while NRD denoises; VRAM is tight on 8 GB)
	bool ensure_gip_targets(u32 fw, u32 fh, u32 rw, u32 rh, bool need_hist)
	{
		if (s_gip_out.tex && s_gip_fw == fw && s_gip_fh == fh && s_gip_raw.tex && s_gip_rw == rw && s_gip_rh == rh &&
		    (!need_hist || s_gip_hist[0].tex))
			return true;
		if (s_gip_out.tex || s_gip_raw.tex)
			HW.pDevice->WaitIdle();
		if (!s_gip_out.tex || s_gip_fw != fw || s_gip_fh != fh)
		{
			if (s_gip_tex._get())
				s_gip_tex->surface_set(nullptr);
			s_gip_tex = nullptr;
			if (!gip_make(s_gip_out, fw, fh, DXGI_FORMAT_R16G16B16A16_FLOAT))
				return false;
			s_gip_tex = DEV->_CreateTexture(kGipTexName);
			s_gip_tex->surface_set(s_gip_out.tex);
			s_gip_fw = fw; s_gip_fh = fh;
		}
		if (!s_gip_raw.tex || s_gip_rw != rw || s_gip_rh != rh || (need_hist && !s_gip_hist[0].tex))
		{
			if (!gip_make(s_gip_raw, rw, rh, DXGI_FORMAT_R16G16B16A16_FLOAT))
				return false;
			for (int i = 0; i < 2; ++i)
			{
				safe_release(s_gip_hist[i].tex);
				safe_release(s_gip_z[i].tex);
			}
			if (need_hist &&
			    (!gip_make(s_gip_hist[0], rw, rh, DXGI_FORMAT_R16G16B16A16_FLOAT) ||
			     !gip_make(s_gip_hist[1], rw, rh, DXGI_FORMAT_R16G16B16A16_FLOAT) ||
			     !gip_make(s_gip_z[0], rw, rh, DXGI_FORMAT_R32_FLOAT) ||
			     !gip_make(s_gip_z[1], rw, rh, DXGI_FORMAT_R32_FLOAT)))
				return false;
			s_gip_rw = rw; s_gip_rh = rh;
			s_gip_reset = true;
		}
		return true;
	}

#ifdef XR_NRD_SDK
	// RTX: NVIDIA NRD REBLUR_DIFFUSE for the per-pixel indirect diffuse, the denoiser NVIDIA pairs with SHaRC for
	// a 1-ray-per-pixel signal. Same scheme as SIGMA (no NRI: NRD's dispatches recorded on our DX12 list), own instance.
	// CPU heap slots: [0..pool) pool SRV/UAV, then pool+0 viewz, +1 normal/roughness, +2 mv, +3 radiance in, +4 out.
	const u32 kReblurMaxDispatches = 48;
	const u32 kReblurCbStride = 1024;
	const u32 kReblurFrames = 4;
	struct NrdPass
	{
		ID3D12PipelineState* pso = nullptr;
		u16 gw = 0, gh = 0;
		D3D12_GPU_VIRTUAL_ADDRESS cb = 0;
		u32 srv_n = 0, uav_n = 0;
		u32 srv_slots[24] = {};
		u32 uav_slots[12] = {};
		dx12::Resource* srv_res[24] = {};
		dx12::Resource* uav_res[12] = {};
	};
	struct Reblur
	{
		nrd::Instance* inst = nullptr;
		u32 w = 0, h = 0;
		bool failed = false;
		ID3D12RootSignature* root = nullptr;
		std::vector<ID3D12PipelineState*> psos;
		std::vector<ID3DTexture2D*> pool;
		u32 perm = 0;
		ID3DTexture2D* viewz = nullptr;
		ID3DTexture2D* norm = nullptr;
		ID3DTexture2D* rad = nullptr;
		ID3DTexture2D* out = nullptr;
		ID3DTexture2D* mv = nullptr; // copy of the SSS motion vectors: REBLUR's stabilization writes IN_MV (DLSS/FSR read the original)
		StaticView viewz_uav = {}, norm_uav = {}, rad_uav = {}, out_srv = {}, mv_uav = {};
		bool views = false;
		ID3D12DescriptorHeap* cpu_heap = nullptr;
		UINT cpu_inc = 0;
		ID3D12Resource* cb = nullptr;
		u8* cb_ptr = nullptr;
		u32 frame = 0;
		Fmatrix prev_view = Fidentity, prev_proj = Fidentity;
		Fvector2 prev_jitter = { 0.f, 0.f };
		bool have_prev = false;
		bool volume = false, logged = false; // RTX: independent fog instance and diagnostics
	};
	Reblur s_rb, s_fog_rb;

	D3D12_CPU_DESCRIPTOR_HANDLE rb_cpu_slot(u32 slot, bool is_uav, Reblur& rb = s_rb)
	{
		D3D12_CPU_DESCRIPTOR_HANDLE h = rb.cpu_heap->GetCPUDescriptorHandleForHeapStart();
		h.ptr += SIZE_T(slot * 2u + (is_uav ? 1u : 0u)) * rb.cpu_inc;
		return h;
	}

	void rb_create_views(ID3D12Resource* res, DXGI_FORMAT fmt, u32 slot, bool need_uav, Reblur& rb = s_rb)
	{
		ID3D12Device* dev = HW.pDevice->Native();
		D3D12_SHADER_RESOURCE_VIEW_DESC sv = {};
		sv.Format = fmt;
		sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
		sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
		sv.Texture2D.MipLevels = 1;
		dev->CreateShaderResourceView(res, &sv, rb_cpu_slot(slot, false, rb));
		if (need_uav)
		{
			D3D12_UNORDERED_ACCESS_VIEW_DESC uv = {};
			uv.Format = fmt;
			uv.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
			dev->CreateUnorderedAccessView(res, nullptr, &uv, rb_cpu_slot(slot, true, rb));
		}
	}

	void release_reblur(Reblur& rb = s_rb)
	{
		for (ID3D12PipelineState* p : rb.psos)
			if (p)
				p->Release();
		rb.psos.clear();
		for (ID3DTexture2D* t : rb.pool)
			safe_release(t);
		rb.pool.clear();
		safe_release(rb.viewz);
		safe_release(rb.norm);
		safe_release(rb.rad);
		safe_release(rb.out);
		safe_release(rb.mv);
		safe_release(rb.cpu_heap);
		if (rb.cb)
			rb.cb->Unmap(0, nullptr);
		rb.cb_ptr = nullptr;
		safe_release(rb.cb);
		safe_release(rb.root);
		if (rb.inst)
		{
			nrd::DestroyInstance(*rb.inst);
			rb.inst = nullptr;
		}
		rb.w = rb.h = 0;
		rb.perm = 0;
		rb.have_prev = false;
		rb.failed = false;
	}

	void release_reblur_views(Reblur& rb = s_rb)
	{
		if (rb.views && HW.pContext)
		{
			HW.pContext->FreeStaticDescriptor(rb.viewz_uav.cpu);
			HW.pContext->FreeStaticDescriptor(rb.norm_uav.cpu);
			HW.pContext->FreeStaticDescriptor(rb.rad_uav.cpu);
			HW.pContext->FreeStaticDescriptor(rb.out_srv.cpu);
			HW.pContext->FreeStaticDescriptor(rb.mv_uav.cpu);
		}
		rb.views = false;
		rb.viewz_uav = rb.norm_uav = rb.rad_uav = rb.out_srv = rb.mv_uav = {};
	}

	bool ensure_reblur(u32 w, u32 h, Reblur& rb = s_rb)
	{
		if (rb.inst && rb.w == w && rb.h == h)
			return true;
		if (rb.failed)
			return false;
		if (rb.inst || rb.viewz)
			HW.pDevice->WaitIdle();
		release_reblur(rb);
		rb.failed = true;
		auto fail = [&rb](const char* what) {
			Msg("! RTX: NRD REBLUR: %s", what);
			release_reblur(rb);
			rb.failed = true;
			return false;
		};
		if (!rb.views)
		{
			if (!alloc_view(rb.viewz_uav) || !alloc_view(rb.norm_uav) || !alloc_view(rb.rad_uav) || !alloc_view(rb.out_srv) ||
			    !alloc_view(rb.mv_uav))
				return fail("descriptors");
			rb.views = true;
		}

		const nrd::DenoiserDesc dd = { 1, nrd::Denoiser::REBLUR_DIFFUSE };
		nrd::InstanceCreationDesc icd = {};
		icd.denoisers = &dd;
		icd.denoisersNum = 1;
		if (nrd::CreateInstance(icd, rb.inst) != nrd::Result::SUCCESS || !rb.inst)
		{
			rb.inst = nullptr;
			return fail("CreateInstance");
		}
		const nrd::InstanceDesc* desc = nrd::GetInstanceDesc(*rb.inst);
		if (!desc)
			return fail("GetInstanceDesc");
		ID3D12Device* dev = HW.pDevice->Native();
		{
			const UINT max_srv = _max(desc->descriptorPoolDesc.perSetTexturesMaxNum, 1u);
			const UINT max_uav = _max(desc->descriptorPoolDesc.perSetStorageTexturesMaxNum, 1u);
			if (max_srv > 24 || max_uav > 12)
				return fail("too many resources per dispatch");
			D3D12_DESCRIPTOR_RANGE1 r_srv = { D3D12_DESCRIPTOR_RANGE_TYPE_SRV, max_srv, desc->resourcesBaseRegisterIndex,
			                                  desc->resourcesSpaceIndex, D3D12_DESCRIPTOR_RANGE_FLAG_DESCRIPTORS_VOLATILE, 0 };
			D3D12_DESCRIPTOR_RANGE1 r_uav = { D3D12_DESCRIPTOR_RANGE_TYPE_UAV, max_uav, desc->resourcesBaseRegisterIndex,
			                                  desc->resourcesSpaceIndex, D3D12_DESCRIPTOR_RANGE_FLAG_DESCRIPTORS_VOLATILE, 0 };
			D3D12_ROOT_PARAMETER1 rp[3] = {};
			rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
			rp[0].Descriptor = { desc->constantBufferRegisterIndex, desc->constantBufferAndSamplersSpaceIndex, D3D12_ROOT_DESCRIPTOR_FLAG_NONE };
			rp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
			rp[1].DescriptorTable = { 1, &r_srv };
			rp[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
			rp[2].DescriptorTable = { 1, &r_uav };
			D3D12_STATIC_SAMPLER_DESC smp[4] = {};
			const u32 n_smp = _min(desc->samplersNum, 4u);
			for (u32 i = 0; i < n_smp; ++i)
			{
				const bool linear = desc->samplers[i] == nrd::Sampler::LINEAR_CLAMP;
				smp[i].Filter = linear ? D3D12_FILTER_MIN_MAG_MIP_LINEAR : D3D12_FILTER_MIN_MAG_MIP_POINT;
				smp[i].AddressU = smp[i].AddressV = smp[i].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
				smp[i].MaxLOD = D3D12_FLOAT32_MAX;
				smp[i].ShaderRegister = desc->samplersBaseRegisterIndex + i;
				smp[i].RegisterSpace = desc->constantBufferAndSamplersSpaceIndex;
				smp[i].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
			}
			D3D12_VERSIONED_ROOT_SIGNATURE_DESC rs = {};
			rs.Version = D3D_ROOT_SIGNATURE_VERSION_1_1;
			rs.Desc_1_1 = { _countof(rp), rp, n_smp, smp, D3D12_ROOT_SIGNATURE_FLAG_NONE };
			ID3DBlob* blob = nullptr;
			ID3DBlob* err = nullptr;
			HRESULT hr = D3D12SerializeVersionedRootSignature(&rs, &blob, &err);
			if (SUCCEEDED(hr))
				hr = dev->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&rb.root));
			if (FAILED(hr) && err)
				Msg("! RTX: NRD REBLUR root signature: %s", (const char*)err->GetBufferPointer());
			safe_release(blob);
			safe_release(err);
			if (FAILED(hr))
				return fail("root signature");
		}
		rb.psos.resize(desc->pipelinesNum, nullptr);
		for (u32 i = 0; i < desc->pipelinesNum; ++i)
		{
			const nrd::PipelineDesc& pd = desc->pipelines[i];
			if (!pd.computeShaderDXIL.bytecode || !pd.computeShaderDXIL.size)
				return fail("pipeline without DXIL");
			D3D12_COMPUTE_PIPELINE_STATE_DESC cd = {};
			cd.pRootSignature = rb.root;
			cd.CS = { pd.computeShaderDXIL.bytecode, SIZE_T(pd.computeShaderDXIL.size) };
			if (FAILED(dev->CreateComputePipelineState(&cd, IID_PPV_ARGS(&rb.psos[i]))))
			{
				Msg("! RTX: NRD REBLUR pipeline %u (%s) failed", i, pd.shaderIdentifier);
				return fail("pipeline");
			}
		}
		rb.perm = desc->permanentPoolSize;
		const u32 pool_n = desc->permanentPoolSize + desc->transientPoolSize;
		rb.pool.resize(pool_n, nullptr);
		u64 bytes = 0;
		auto make_tex = [&](ID3DTexture2D*& tex, u32 tw, u32 th, DXGI_FORMAT fmt) -> bool {
			D3D11_TEXTURE2D_DESC d = {};
			d.Width = tw;
			d.Height = th;
			d.MipLevels = d.ArraySize = 1;
			d.Format = fmt;
			d.SampleDesc.Count = 1;
			d.Usage = D3D11_USAGE_DEFAULT;
			d.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
			bytes += u64(tw) * th * 8u; // upper estimate
			return SUCCEEDED(HW.pDevice->CreateTexture2D(&d, nullptr, &tex));
		};
		for (u32 i = 0; i < pool_n; ++i)
		{
			const nrd::TextureDesc& td = (i < desc->permanentPoolSize) ? desc->permanentPool[i] : desc->transientPool[i - desc->permanentPoolSize];
			const DXGI_FORMAT fmt = nrd_to_dxgi(td.format);
			if (fmt == DXGI_FORMAT_UNKNOWN)
				return fail("unsupported pool format");
			if (!make_tex(rb.pool[i], (w + td.downsampleFactor - 1) / td.downsampleFactor, (h + td.downsampleFactor - 1) / td.downsampleFactor, fmt))
				return fail("pool texture");
		}
		if (!make_tex(rb.viewz, w, h, DXGI_FORMAT_R32_FLOAT) || !make_tex(rb.norm, w, h, DXGI_FORMAT_R10G10B10A2_UNORM) ||
		    !make_tex(rb.rad, w, h, DXGI_FORMAT_R16G16B16A16_FLOAT) || !make_tex(rb.out, w, h, DXGI_FORMAT_R16G16B16A16_FLOAT) ||
		    !make_tex(rb.mv, w, h, DXGI_FORMAT_R16G16B16A16_FLOAT))
			return fail("input/output textures");
		auto uav_view = [&](ID3DTexture2D* tex, DXGI_FORMAT fmt, StaticView& v) {
			D3D12_UNORDERED_ACCESS_VIEW_DESC u = {};
			u.Format = fmt;
			u.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
			dev->CreateUnorderedAccessView(tex->Native(), nullptr, &u, v.cpu);
		};
		uav_view(rb.viewz, DXGI_FORMAT_R32_FLOAT, rb.viewz_uav);
		uav_view(rb.norm, DXGI_FORMAT_R10G10B10A2_UNORM, rb.norm_uav);
		uav_view(rb.rad, DXGI_FORMAT_R16G16B16A16_FLOAT, rb.rad_uav);
		uav_view(rb.mv, DXGI_FORMAT_R16G16B16A16_FLOAT, rb.mv_uav);
		{
			D3D12_SHADER_RESOURCE_VIEW_DESC sv = {};
			sv.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
			sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
			sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
			sv.Texture2D.MipLevels = 1;
			dev->CreateShaderResourceView(rb.out->Native(), &sv, rb.out_srv.cpu);
		}

		D3D12_DESCRIPTOR_HEAP_DESC hd = {};
		hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
		hd.NumDescriptors = (pool_n + 5u) * 2u;
		hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
		if (FAILED(dev->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&rb.cpu_heap))))
			return fail("CPU descriptor heap");
		rb.cpu_inc = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
		for (u32 i = 0; i < pool_n; ++i)
		{
			const nrd::TextureDesc& td = (i < desc->permanentPoolSize) ? desc->permanentPool[i] : desc->transientPool[i - desc->permanentPoolSize];
			rb_create_views(rb.pool[i]->Native(), nrd_to_dxgi(td.format), i, true, rb);
		}
		rb_create_views(rb.viewz->Native(), DXGI_FORMAT_R32_FLOAT, pool_n + 0, false, rb);
		rb_create_views(rb.norm->Native(), DXGI_FORMAT_R10G10B10A2_UNORM, pool_n + 1, false, rb);
		rb_create_views(rb.mv->Native(), DXGI_FORMAT_R16G16B16A16_FLOAT, pool_n + 2, true, rb);
		rb_create_views(rb.rad->Native(), DXGI_FORMAT_R16G16B16A16_FLOAT, pool_n + 3, false, rb);
		rb_create_views(rb.out->Native(), DXGI_FORMAT_R16G16B16A16_FLOAT, pool_n + 4, true, rb);

		rb.cb = create_buffer(u64(kReblurFrames) * kReblurMaxDispatches * kReblurCbStride, D3D12_HEAP_TYPE_UPLOAD,
		                        D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ);
		void* cb_map = nullptr;
		if (!rb.cb || FAILED(rb.cb->Map(0, nullptr, &cb_map)))
			return fail("constant buffer");
		rb.cb_ptr = static_cast<u8*>(cb_map);
		rb.w = w;
		rb.h = h;
		rb.failed = false;
		rb.have_prev = false;
		Msg("* RTX: NRD REBLUR_DIFFUSE initialized (%ux%u, %u pipelines, ~%.1f MB)", w, h, desc->pipelinesNum, double(bytes) / 1048576.0);
		return true;
	}

	// This frame's REBLUR dispatches with their resources resolved to our textures (recorded later by rb_record)
	bool rb_prepare(std::vector<NrdPass>& passes, dx12::Resource* mv_res, bool reset, float max_dist, Reblur& rb = s_rb)
	{
		const u32 pool_n = u32(rb.pool.size());
		const bool restart = reset || !rb.have_prev;
		const Fvector2 jn = upscale_jitter_ndc();
		// NRD: sampleUv = pixelUv + cameraJitter (pixels). The raster moved by +jitter (NDC), so a pixel shows the point
		// that sits -jitter away in the unjittered frame
		const Fvector2 jit = { -0.5f * jn.x * float(rb.w), 0.5f * jn.y * float(rb.h) };

		nrd::CommonSettings cs = {};
		memcpy(cs.viewToClipMatrix, &Device.mProject._11, sizeof(float) * 16);
		memcpy(cs.viewToClipMatrixPrev, restart ? &Device.mProject._11 : &rb.prev_proj._11, sizeof(float) * 16);
		memcpy(cs.worldToViewMatrix, &Device.mView._11, sizeof(float) * 16);
		memcpy(cs.worldToViewMatrixPrev, restart ? &Device.mView._11 : &rb.prev_view._11, sizeof(float) * 16);
		cs.cameraJitter[0] = _max(-0.5f, _min(jit.x, 0.5f));
		cs.cameraJitter[1] = _max(-0.5f, _min(jit.y, 0.5f));
		cs.cameraJitterPrev[0] = restart ? cs.cameraJitter[0] : rb.prev_jitter.x;
		cs.cameraJitterPrev[1] = restart ? cs.cameraJitter[1] : rb.prev_jitter.y;
		cs.resourceSize[0] = cs.resourceSizePrev[0] = u16(rb.w);
		cs.resourceSize[1] = cs.resourceSizePrev[1] = u16(rb.h);
		cs.rectSize[0] = cs.rectSizePrev[0] = u16(rb.w);
		cs.rectSize[1] = cs.rectSizePrev[1] = u16(rb.h);
		cs.denoisingRange = max_dist;
		cs.timeDeltaBetweenFrames = Device.fTimeDelta * 1000.f;
		cs.frameIndex = rb.frame;
		cs.accumulationMode = restart ? nrd::AccumulationMode::RESTART : nrd::AccumulationMode::CONTINUE;
		// SSS motion vectors (copied by rt_gip_nrd_pack): (current - previous) in UV (screenspace_mvectors.h), previous = current - mv
		cs.isMotionVectorInWorldSpace = mv_res == nullptr;
		cs.motionVectorScale[0] = mv_res ? -1.f : 0.f;
		cs.motionVectorScale[1] = mv_res ? -1.f : 0.f;
		cs.motionVectorScale[2] = 0.f;
		cs.strandMaterialID = 1.f; // grass and leaves (rt_gip_nrd_pack): NRD's tweaks for thin geometry
		if (rb.volume)
		{
			// RTX: each atlas tile is a virtual plane at its slice depth. Spatial filtering only;
			// temporal reprojection belongs to the froxel grid, never to NRD's surface-motion model.
			memcpy(cs.worldToViewMatrix, &Fidentity._11, sizeof(float) * 16);
			memcpy(cs.worldToViewMatrixPrev, &Fidentity._11, sizeof(float) * 16);
			memcpy(cs.viewToClipMatrixPrev, cs.viewToClipMatrix, sizeof(float) * 16);
			cs.cameraJitter[0] = cs.cameraJitter[1] = cs.cameraJitterPrev[0] = cs.cameraJitterPrev[1] = 0.f;
			cs.motionVectorScale[0] = cs.motionVectorScale[1] = cs.motionVectorScale[2] = 0.f;
			cs.strandMaterialID = 999.f;
		}
		nrd::SetCommonSettings(*rb.inst, cs);

		nrd::ReblurSettings rs = {};
		rs.maxAccumulatedFrameNum = 30;
		rs.maxFastAccumulatedFrameNum = 6;
		rs.historyFixFrameNum = 3;
		rs.enableAntiFirefly = true;
		if (!rb.volume && (ps_rtx_gi_shade & 4))
		{
			// RTX: NRD defaults (prepass 30 px, blur up to 30 px at half resolution) smeared the short colour
			// bleed next to objects; REBLUR still scales the radius by hit distance, so far bounce stays smooth
			rs.diffusePrepassBlurRadius = 12.f;
			rs.maxBlurRadius = 20.f;
		}
		if (rb.volume)
		{
			rs.maxAccumulatedFrameNum = rs.maxFastAccumulatedFrameNum = rs.maxStabilizedFrameNum = 0;
			rs.historyFixFrameNum = 0;
			rs.diffusePrepassBlurRadius = 3.f;
			rs.minBlurRadius = 1.f; rs.maxBlurRadius = 4.f;
			rs.minMaterialForDiffuse = 0.f; // adjacent depth tiles have different material IDs
			rs.planeDistanceSensitivity = 0.005f;
		}
		nrd::SetDenoiserSettings(*rb.inst, 1, &rs);

		rb.prev_view = Device.mView;
		rb.prev_proj = Device.mProject;
		rb.prev_jitter.set(cs.cameraJitter[0], cs.cameraJitter[1]);
		rb.have_prev = true;

		const nrd::Identifier id = 1;
		const nrd::DispatchDesc* dispatches = nullptr;
		u32 n_disp = 0;
		if (nrd::GetComputeDispatches(*rb.inst, &id, 1, dispatches, n_disp) != nrd::Result::SUCCESS)
			return false;
		const u32 fslot = rb.frame % kReblurFrames;
		rb.frame++;
		const D3D12_GPU_VIRTUAL_ADDRESS cb_base = rb.cb->GetGPUVirtualAddress() + u64(fslot) * kReblurMaxDispatches * kReblurCbStride;
		u8* cb_cpu = rb.cb_ptr + u64(fslot) * kReblurMaxDispatches * kReblurCbStride;
		D3D12_GPU_VIRTUAL_ADDRESS prev_cb = 0;
		if (n_disp > kReblurMaxDispatches)
		{
			Msg("! RTX: NRD REBLUR wants %u dispatches (max %u)", n_disp, kReblurMaxDispatches);
			return false;
		}
		passes.clear();
		passes.reserve(n_disp);
		for (u32 di = 0; di < n_disp; ++di)
		{
			const nrd::DispatchDesc& dd = dispatches[di];
			NrdPass rec;
			rec.pso = rb.psos[dd.pipelineIndex];
			rec.gw = dd.gridWidth;
			rec.gh = dd.gridHeight;
			if (dd.constantBufferDataSize && dd.constantBufferData)
			{
				if (dd.constantBufferDataMatchesPreviousDispatch && prev_cb)
					rec.cb = prev_cb;
				else
				{
					if (dd.constantBufferDataSize > kReblurCbStride)
						return false;
					memcpy(cb_cpu + di * kReblurCbStride, dd.constantBufferData, dd.constantBufferDataSize);
					rec.cb = cb_base + u64(di) * kReblurCbStride;
					prev_cb = rec.cb;
				}
			}
			for (u32 ri = 0; ri < dd.resourcesNum; ++ri)
			{
				const nrd::ResourceDesc& rd = dd.resources[ri];
				u32 slot = 0;
				dx12::Resource* rptr = nullptr;
				switch (rd.type)
				{
				case nrd::ResourceType::PERMANENT_POOL: slot = rd.indexInPool; rptr = rb.pool[slot]; break;
				case nrd::ResourceType::TRANSIENT_POOL: slot = rb.perm + rd.indexInPool; rptr = rb.pool[slot]; break;
				case nrd::ResourceType::IN_VIEWZ: slot = pool_n + 0; rptr = rb.viewz; break;
				case nrd::ResourceType::IN_NORMAL_ROUGHNESS: slot = pool_n + 1; rptr = rb.norm; break;
				case nrd::ResourceType::IN_MV: slot = pool_n + 2; rptr = rb.mv; break;
				case nrd::ResourceType::IN_DIFF_RADIANCE_HITDIST: slot = pool_n + 3; rptr = rb.rad; break;
				case nrd::ResourceType::OUT_DIFF_RADIANCE_HITDIST: slot = pool_n + 4; rptr = rb.out; break;
				default:
					Msg("! RTX: NRD REBLUR asks for resource type %u", u32(rd.type));
					return false;
				}
				if (!rb.logged && rptr)
				{
					const D3D12_RESOURCE_DESC nd = rptr->Native()->GetDesc();
					Msg("* RTX: REBLUR dispatch %u (%s): res type %u, %s, flags 0x%x, fmt %u", di,
					    nrd::GetInstanceDesc(*rb.inst)->pipelines[dd.pipelineIndex].shaderIdentifier, u32(rd.type),
					    rd.descriptorType == nrd::DescriptorType::TEXTURE ? "srv" : "uav", u32(nd.Flags), u32(nd.Format));
				}
				if (rd.descriptorType == nrd::DescriptorType::TEXTURE)
				{
					if (rec.srv_n >= 24)
						return false;
					rec.srv_slots[rec.srv_n] = slot;
					rec.srv_res[rec.srv_n] = rptr;
					rec.srv_n++;
				}
				else
				{
					if (rec.uav_n >= 12)
						return false;
					rec.uav_slots[rec.uav_n] = slot;
					rec.uav_res[rec.uav_n] = rptr;
					rec.uav_n++;
				}
			}
			passes.push_back(rec);
		}
		rb.logged = true;
		return true;
	}

	// Records the prepared REBLUR dispatches (inside ExecuteNative). Leaves NRD's root signature bound.
	void rb_record(dx12::Context::NativeRecorder& r, const std::vector<NrdPass>& passes, ID3D12RootSignature* root,
	               ID3D12DescriptorHeap* cpu_heap, UINT cpu_inc)
	{
		ID3D12Device* dev = HW.pDevice->Native();
		const UINT inc = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
		ID3D12GraphicsCommandList* l = r.List();
		l->SetComputeRootSignature(root);
		const D3D12_CPU_DESCRIPTOR_HANDLE cpu_base = cpu_heap->GetCPUDescriptorHandleForHeapStart();
		std::vector<dx12::Resource*> prev_uav;
		for (const NrdPass& p : passes)
		{
			D3D12_RESOURCE_BARRIER bars[12] = {};
			UINT n_bars = 0;
			for (u32 i = 0; i < p.srv_n; ++i)
				r.Transition(p.srv_res[i], D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
			for (u32 i = 0; i < p.uav_n; ++i)
			{
				dx12::Resource* ur = p.uav_res[i];
				const bool already = std::find(prev_uav.begin(), prev_uav.end(), ur) != prev_uav.end();
				r.Transition(ur, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
				if (already)
				{
					bars[n_bars].Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
					bars[n_bars].UAV.pResource = ur->Native();
					n_bars++;
				}
			}
			l = r.List();
			if (n_bars)
				l->ResourceBarrier(n_bars, bars);
			prev_uav.assign(p.uav_res, p.uav_res + p.uav_n);
			l->SetPipelineState(p.pso);
			if (p.cb)
				l->SetComputeRootConstantBufferView(0, p.cb);
			D3D12_CPU_DESCRIPTOR_HANDLE c;
			D3D12_GPU_DESCRIPTOR_HANDLE g;
			if (p.srv_n && r.AllocTempViews(p.srv_n, c, g))
			{
				for (u32 i = 0; i < p.srv_n; ++i)
				{
					const D3D12_CPU_DESCRIPTOR_HANDLE src = { cpu_base.ptr + SIZE_T(p.srv_slots[i] * 2u) * cpu_inc };
					const D3D12_CPU_DESCRIPTOR_HANDLE dst = { c.ptr + SIZE_T(i) * inc };
					dev->CopyDescriptorsSimple(1, dst, src, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
				}
				l->SetComputeRootDescriptorTable(1, g);
			}
			if (p.uav_n && r.AllocTempViews(p.uav_n, c, g))
			{
				for (u32 i = 0; i < p.uav_n; ++i)
				{
					const D3D12_CPU_DESCRIPTOR_HANDLE src = { cpu_base.ptr + SIZE_T(p.uav_slots[i] * 2u + 1u) * cpu_inc };
					const D3D12_CPU_DESCRIPTOR_HANDLE dst = { c.ptr + SIZE_T(i) * inc };
					dev->CopyDescriptorsSimple(1, dst, src, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
				}
				l->SetComputeRootDescriptorTable(2, g);
			}
			l->Dispatch(p.gw, p.gh, 1);
		}
	}

	// RTX: NRD spatial reconstruction of the volumetric light field. Each slice has a constant guide depth
	// and a checkerboard material ID so kernels cannot mix adjacent atlas tiles. Froxel temporal accumulation stays
	// separate: NRD's surface reprojection is inapplicable to air and would trail the moving player light.
	u32 denoise_fog_lights(bool reset)
	{
		if (!create_pipeline(L"rt_fog_nrd_pack.hlsl", s_fn_pso, s_fn_failed) ||
		    !ensure_reblur(kFogX * kVolTiles, kFogY * kVolTiles, s_fog_rb))
			return 0xFFFFFFFFu;
		s_fog_rb.volume = true;
		std::vector<NrdPass> passes;
		if (!rb_prepare(passes, nullptr, reset, 201.f, s_fog_rb)) return 0xFFFFFFFFu;
		std::array<float, kConstants> c = {};
		u32* cu = reinterpret_cast<u32*>(c.data());
		cu[0] = s_fl_srv[2].index;
		cu[1] = s_fog_rb.rad_uav.index; cu[2] = s_fog_rb.viewz_uav.index;
		cu[3] = s_fog_rb.norm_uav.index; cu[4] = s_fog_rb.mv_uav.index;
		dx12::Resource* input = s_fl_tex[2];
		dx12::Resource* rad = s_fog_rb.rad; dx12::Resource* viewz = s_fog_rb.viewz;
		dx12::Resource* norm = s_fog_rb.norm; dx12::Resource* mv = s_fog_rb.mv; dx12::Resource* out = s_fog_rb.out;
		ID3D12PipelineState* pso = s_fn_pso;
		ID3D12RootSignature* root = s_root; ID3D12RootSignature* nrd_root = s_fog_rb.root;
		ID3D12DescriptorHeap* heap = HW.pContext->ShaderVisibleHeap();
		ID3D12DescriptorHeap* cpu_heap = s_fog_rb.cpu_heap; const UINT inc = s_fog_rb.cpu_inc;
		RCache.OnFrameEnd();
		HW.pContext->ExecuteNative([=](dx12::Context::NativeRecorder& r) {
			r.Transition(input, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
			for (auto* t : {rad, viewz, norm, mv}) r.Transition(t, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
			auto* l = r.List();
			l->SetDescriptorHeaps(1, &heap); l->SetComputeRootSignature(root); l->SetPipelineState(pso);
			l->SetComputeRoot32BitConstants(0, kConstants, c.data(), 0);
			l->Dispatch((kFogX*kVolTiles+7)/8, (kFogY*kVolTiles+7)/8, 1);
			rb_record(r, passes, nrd_root, cpu_heap, inc);
			r.Transition(out, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
		});
		RCache.OnFrameEnd();
		return s_fog_rb.out_srv.index;
	}

	void release_fog_denoiser()
	{
		release_reblur(s_fog_rb);
		release_reblur_views(s_fog_rb);
	}
#else
	u32 denoise_fog_lights(bool) { return 0xFFFFFFFFu; }
	void release_fog_denoiser() {}

#endif

	void ensure_gip_timer()
	{
		if (s_gip_qheap)
			return;
		D3D12_QUERY_HEAP_DESC qd = {};
		qd.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
		qd.Count = Scene::kRing * kGipTs;
		if (SUCCEEDED(HW.pDevice->Native()->CreateQueryHeap(&qd, IID_PPV_ARGS(&s_gip_qheap))))
		{
			s_gip_qread = create_buffer(u64(Scene::kRing) * kGipTs * 8u, D3D12_HEAP_TYPE_READBACK,
			                            D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST);
			if (HW.pDevice->Queue())
				HW.pDevice->Queue()->GetTimestampFrequency(&s_gip_qfreq);
		}
	}

	void release_gip_all()
	{
		safe_release(s_gip_qheap);
		safe_release(s_gip_qread);
		s_gip_qfreq = 0;
		s_gip_prev_nrd = -1;
		if (s_gip_tex._get())
			s_gip_tex->surface_set(nullptr);
		s_gip_tex = nullptr;
		gip_release_tex(s_gip_raw);
		gip_release_tex(s_gip_out);
		if (s_hud_gi_tex._get())
			s_hud_gi_tex->surface_set(nullptr);
		s_hud_gi_tex = nullptr;
		gip_release_tex(s_hud_gi_out);
		for (int i = 0; i < 2; ++i)
			gip_release_tex(s_hud_gi_hist[i]);
		s_hud_gi_w = s_hud_gi_h = 0;
		s_hud_gi_reset = true;
		s_hud_gi_active = false;
		if (s_sky_up_tex._get())
			s_sky_up_tex->surface_set(nullptr);
		s_sky_up_tex = nullptr;
		gip_release_tex(s_sky_up_out);
		s_sky_up_ready = false;
		if (s_rain_tex._get())
			s_rain_tex->surface_set(nullptr);
		s_rain_tex = nullptr;
		gip_release_tex(s_rain_out);
		for (int i = 0; i < 2; ++i)
			gip_release_tex(s_rain_hist[i]);
		s_rain_w = s_rain_h = 0;
		s_rain_reset = true;
		s_rain_active = false;
		gip_release_tex(s_rr_diff); gip_release_tex(s_rr_spec); gip_release_tex(s_rr_nrm);
		// RTX: drop the references too: a ref_texture left to the static destructors outlives the resource
		// manager and crashed the game on exit (CTexture::~CTexture)
		if (s_mat_primary_texture._get()) s_mat_primary_texture->surface_set(nullptr);
		s_mat_primary_texture = nullptr;
		gip_release_tex(s_ph_tex);
		if (s_mat_texture._get()) s_mat_texture->surface_set(nullptr);
		s_mat_texture = nullptr;
		gip_release_tex(s_mat_screen); gip_release_tex(s_mat_low); gip_release_tex(s_mat_debug);
		s_mat_w = s_mat_h = s_mat_screen_frame = 0;
		s_mat_screen_srv = s_mat_debug_srv = 0xFFFFFFFFu;
		if (s_mat_color_view.cpu.ptr && HW.pContext) HW.pContext->FreeStaticDescriptor(s_mat_color_view.cpu);
		s_mat_color_view = {}; s_mat_color_native = nullptr;
		s_ph_w = s_ph_h = 0;
		s_ph_frame = 0;
		s_rr_w = s_rr_h = 0;
		s_rr_valid = false;
		for (int i = 0; i < 2; ++i)
		{
			gip_release_tex(s_gip_hist[i]);
			gip_release_tex(s_gip_z[i]);
		}
		for (int i = 0; i < 3; ++i)
		{
			safe_release(s_sharc_buf[i]);
			if (s_sharc_alloc && HW.pContext)
				HW.pContext->FreeStaticDescriptor(s_sharc_uav[i].cpu);
			s_sharc_uav[i] = {};
		}
		s_sharc_alloc = false;
		s_sharc_clear = true;
		s_gip_rw = s_gip_rh = s_gip_fw = s_gip_fh = 0;
		s_gip_reset = true;
		s_gip_active = false;
		s_gip_prev_half = -1;
		s_sharc_cap = 0;
#ifdef XR_NRD_SDK
		release_reblur();
		release_reblur_views();
#endif
	}
}

bool gip_active()
{
	return s_gip_active && s_gip_last_frame == Device.dwFrame;
}

namespace
{
// RTX: one rt_stats line for the per-pixel GI
void log_gip_stats()
{
	Msg("* RTX: gip (rt_gi_pixel %d): %s, denoiser %s, cache %u entries, update %s, GPU %.3f ms [update %.3f, resolve %.3f, trace %.3f, denoise %.3f]; "
	    "gi lights %u (%u static xrLC lights skipped), upscaler jitter (%.4f, %.4f) NDC",
	    ps_rtx_gi_pixel, gip_active() ? "on" : "off", s_gip_used_nrd ? "NRD REBLUR" : "own", s_sharc_cap,
	    ps_rtx_sharc_update_opaque ? "opaque" : "alpha-tested",
	    s_gip_ms[0] + s_gip_ms[1] + s_gip_ms[2] + s_gip_ms[3], s_gip_ms[0], s_gip_ms[1], s_gip_ms[2], s_gip_ms[3],
	    s_gi_lights_n, s_gi_lights_static_skipped, upscale_jitter_ndc().x, upscale_jitter_ndc().y);
}
}

bool gip(CRenderTarget* t)
{
	s_gip_active = false;
	if (!t || Device.m_SecondViewport.IsSVPFrame())
		return false;
	if (!ps_rtx_enable || !ps_rtx_gi || !ps_rtx_gi_pixel || !s_scene.ready || !s_scene.tlas)
	{
		s_gip_reset = true;
		return false;
	}
	if (!check_device() ||
	    !create_pipeline(L"rt_sharc_update.hlsl", s_su_pso, s_su_failed) ||
	    !create_pipeline(L"rt_sharc_resolve.hlsl", s_sr_pso, s_sr_failed) ||
	    !create_pipeline(L"rt_gip.hlsl", s_gp_pso, s_gp_failed))
		return false;

	update_frame_scene();

	auto surf_ptr = [](CRT* rt) -> dx12::Resource* {
		dx12::Resource* r = rt && rt->pTexture ? rt->pTexture->surface_get() : nullptr;
		if (r)
			r->Release();
		return r;
	};
	CRT* position = t->rt_Position._get();
	dx12::Resource* pos_res = surf_ptr(position);
	dx12::Resource* mv_res = surf_ptr(t->rt_ssfx_motion_vectors._get());
	if (!position || !pos_res)
		return false;
	const u32 fw = position->dwWidth;
	const u32 fh = position->dwHeight;
	// RTX: NRD REBLUR denoises at the trace resolution (half: a quarter of the pixels, as NRD's README suggests for
	// a cheap diffuse signal) and rt_gip_nrd_out upsamples to the render resolution by the nearest depth
	bool use_nrd = false;
#ifdef XR_NRD_SDK
	use_nrd = ps_rtx_gi_pixel_denoiser != 0 && !s_rb.failed && !rr_raw();
#endif
	const u32 scale = (ps_rtx_gi_pixel_half && !rr_full()) ? 2u : 1u;
	const u32 rw = (fw + scale - 1u) / scale;
	const u32 rh = (fh + scale - 1u) / scale;
	if (!ensure_position_srv(pos_res) || !ensure_sharc() || !ensure_gip_targets(fw, fh, rw, rh, false))
		return false;
#ifdef XR_NRD_SDK
	if (use_nrd && (!create_pipeline(L"rt_gip_nrd_pack.hlsl", s_gn_pso, s_gn_failed) ||
	                !create_pipeline(L"rt_gip_nrd_out.hlsl", s_go_pso, s_go_failed) || !ensure_reblur(rw, rh)))
		use_nrd = false;
#endif
	const bool gi_raw = rr_raw();
	if (gi_raw && !create_pipeline(L"rt_gip_raw_out.hlsl", s_gro_pso, s_gro_failed))
		return false;
	if (!use_nrd && !gi_raw && (!create_pipeline(L"rt_gip_temporal.hlsl", s_gt_pso, s_gt_failed) ||
	                 !create_pipeline(L"rt_gip_spatial.hlsl", s_gs_pso, s_gs_failed) || !ensure_gip_targets(fw, fh, rw, rh, true)))
		return false;
	const bool has_mv = mv_res && RImplementation.o.ssfx_motionvectors && ensure_mv_srv(mv_res);
	const u32 kSharcCapacity = s_sharc_cap;

	// GPU time of the passes from kRing frames ago: update, resolve, trace, denoise (+ pack/out), total
	ensure_gip_timer();
	const u32 q_slot = s_gip_frame % Scene::kRing;
	if (s_gip_frame >= Scene::kRing && s_gip_qread && s_gip_qfreq)
	{
		void* qp = nullptr;
		const SIZE_T off = SIZE_T(q_slot) * kGipTs * 8u;
		D3D12_RANGE qr = { off, off + kGipTs * 8u };
		if (SUCCEEDED(s_gip_qread->Map(0, &qr, &qp)) && qp)
		{
			const u64* ts = reinterpret_cast<const u64*>(static_cast<const u8*>(qp) + off);
			for (u32 k = 0; k + 1 < kGipTs; ++k)
				s_gip_ms[k] = ts[k + 1] > ts[k] ? float(double(ts[k + 1] - ts[k]) * 1000.0 / double(s_gip_qfreq)) : 0.f;
			D3D12_RANGE empty = { 0, 0 };
			s_gip_qread->Unmap(0, &empty);
		}
	}
	s_gip_used_nrd = use_nrd;

	const u32 frame_idx = s_gip_frame++;
	const bool reset = s_gip_reset || Device.dwPrecacheFrame != 0 || s_gip_last_frame == 0 ||
	                   (Device.dwFrame - s_gip_last_frame > 3) || s_gip_prev_half != int(scale) ||
	                   s_gip_prev_nrd != (use_nrd ? 1 : (gi_raw ? 2 : 0)) ||
	                   Device.vCameraPosition.distance_to(s_gip_prev_pos) > 5.0f ||
	                   Device.vCameraDirection.dotproduct(s_gip_prev_dir) < 0.7f;
	const bool clear = s_sharc_clear;

	// Shared SHaRC constants (rt_gip_common.hlsli GipConstants)
	auto sharc_constants = [&](std::array<float, kConstants>& c, u32 w, u32 h, u32 step, u32 out_uav) {
		common_constants(c.data(), w, h, frame_idx);
		u32* cu = reinterpret_cast<u32*>(c.data());
		cu[20] = w; cu[21] = h; cu[22] = frame_idx;
		cu[27] = fw; cu[28] = fh; cu[29] = step; cu[30] = out_uav;
		cu[31] = s_sharc_uav[0].index; cu[32] = s_sharc_uav[1].index; cu[33] = s_sharc_uav[2].index;
		cu[34] = kSharcCapacity;
		c[35] = _max(ps_rtx_sharc_scale, 1.f);
		c[36] = 1.f; // RTX: sky / bounce shares, set for the final gather below
		cu[37] = u32(_max(1, _min(ps_rtx_sharc_bounces, 6)));
		c[38] = compute_terrain_high_dist();
		c[39] = 1.f;
		c[40] = s_gip_prev_pos.x; c[41] = s_gip_prev_pos.y; c[42] = s_gip_prev_pos.z;
		// RTX: the cache holds only indirect light now (direct light is evaluated at every query), so a shorter
		// window responds faster without the noise fought with 64 frames. Values of NVIDIA's RTXGI sample.
		cu[43] = 24u; // accumulation window (frames)
		cu[44] = 64u; // stale frames before eviction
		cu[45] = 0u; cu[46] = 0u; cu[47] = 0u;
	};
	const u32 uw = (fw + 4u) / 5u, uh = (fh + 4u) / 5u;
	std::array<float, kConstants> uc = {}, rc = {}, gc = {}, tc = {}, sc = {}, pc = {}, oc = {};
	sharc_constants(uc, uw, uh, 5u, 0u);
	reinterpret_cast<u32*>(uc.data())[46] = ps_rtx_sharc_update_opaque ? 1u : 0u;
	sharc_constants(rc, kSharcCapacity, 1u, 1u, 0u);
	reinterpret_cast<u32*>(rc.data())[45] = clear ? 1u : 0u;
	sharc_constants(gc, rw, rh, scale, s_gip_raw.uav.index);
	reinterpret_cast<u32*>(gc.data())[45] = u32(_max(1, _min(ps_rtx_gi_pixel_rays, 4))) | (u32(_max(0.f, _min(ps_rtx_gi_bleed, 8.f)) * 100.f + 0.5f) << 8) | (u32(_max(0.f, _min(ps_rtx_gi_bleed_sky, 8.f)) * 100.f + 0.5f) << 18);
	gc[36] = ps_rtx_gi_sky; gc[39] = ps_rtx_gi_bounce; // RTX
	reinterpret_cast<u32*>(gc.data())[46] = (ps_rtx_gi_pixel_grass ? 1u : 0u) | ((ps_rtx_gi_shade & 2) ? 2u : 0u) | ((ps_rtx_gi_shade & 8) ? 4u : 0u) | ((ps_rtx_gi_shade & 16) ? 8u : 0u); // bit 1 short segments; debug 8 bounces only, 16 sky only
	reinterpret_cast<u32*>(gc.data())[47] = ps_rtx_gi_pixel_gbuf ? 1u : 0u;
	// RTX: rt_gi_shade 32: GI misses read the old ambient cubemap (comparison); update pass and gather alike
	reinterpret_cast<u32*>(gc.data())[47] |= (ps_rtx_gi_shade & 32) ? 2u : 0u;
	reinterpret_cast<u32*>(uc.data())[47] |= (ps_rtx_gi_shade & 32) ? 2u : 0u;

	const u32 curr_idx = s_gip_frame & 1u;
	const u32 prev_idx = curr_idx ^ 1u;
	if (!use_nrd)
	{
		using namespace DirectX;
		const XMMATRIX inv_vp = XMLoadFloat4x4(reinterpret_cast<const XMFLOAT4X4*>(gc.data()));
		const XMVECTOR cam = XMVectorSet(Device.vCameraPosition.x, Device.vCameraPosition.y, Device.vCameraPosition.z, 0.f);
		const XMVECTOR cdir = XMVectorSet(Device.vCameraDirection.x, Device.vCameraDirection.y, Device.vCameraDirection.z, 0.f);
		auto ray_z1 = [&](float ndc_x, float ndc_y) {
			XMVECTOR p = XMVector4Transform(XMVectorSet(ndc_x, ndc_y, 1.f, 1.f), inv_vp);
			p = XMVectorScale(p, 1.f / XMVectorGetW(p));
			const XMVECTOR d = XMVector3Normalize(XMVectorSubtract(p, cam));
			float cv = XMVectorGetX(XMVector3Dot(d, cdir));
			if (fabsf(cv) < 1e-4f)
				cv = cv >= 0.f ? 1e-4f : -1e-4f;
			return XMVectorScale(d, 1.f / cv);
		};
		const XMVECTOR tl = ray_z1(-1.f, 1.f);
		const XMVECTOR dx = XMVectorSubtract(ray_z1(1.f, 1.f), tl);
		const XMVECTOR dy = XMVectorSubtract(ray_z1(-1.f, -1.f), tl);
		memcpy(tc.data(), &s_gip_prev_vp, sizeof(Fmatrix));
		tc[16] = Device.vCameraPosition.x; tc[17] = Device.vCameraPosition.y; tc[18] = Device.vCameraPosition.z;
		tc[19] = gc[19];
		u32* tu = reinterpret_cast<u32*>(tc.data());
		tu[20] = rw; tu[21] = rh; tu[22] = (reset || rr_raw()) ? 1u : 0u; tu[23] = has_mv ? 1u : 0u;
		XMStoreFloat3(reinterpret_cast<XMFLOAT3*>(tc.data() + 24), tl);
		tu[27] = s_gip_raw.srv.index;
		XMStoreFloat3(reinterpret_cast<XMFLOAT3*>(tc.data() + 28), dx);
		tu[31] = s_gip_hist[prev_idx].srv.index;
		XMStoreFloat3(reinterpret_cast<XMFLOAT3*>(tc.data() + 32), dy);
		tu[35] = has_mv ? s_mv_srv.index : 0u;
		tc[36] = s_gip_prev_pos.x; tc[37] = s_gip_prev_pos.y; tc[38] = s_gip_prev_pos.z;
		tu[39] = s_gip_z[prev_idx].srv.index;
		tc[40] = s_gip_prev_dir.x; tc[41] = s_gip_prev_dir.y; tc[42] = s_gip_prev_dir.z;
		tu[43] = fw; tu[44] = fh; tu[45] = scale;
		tu[46] = s_gip_hist[curr_idx].uav.index;
		tu[47] = s_gip_z[curr_idx].uav.index;

		u32* su = reinterpret_cast<u32*>(sc.data());
		su[0] = fw; su[1] = fh; su[2] = rw; su[3] = rh;
		su[4] = s_gip_hist[curr_idx].srv.index;
		su[5] = scale;
		su[6] = s_gip_out.uav.index;
		sc[7] = gc[19];
	}

#ifdef XR_NRD_SDK
	std::vector<NrdPass> nrd_passes;
	if (use_nrd)
	{
		if (!rb_prepare(nrd_passes, has_mv ? mv_res : nullptr, reset, gc[19]))
		{
			s_rb.failed = true; // fall back to the own filter from the next frame on
			return false;
		}
		const Fmatrix& v = Device.mView;
		const float view[12] = { v._11, v._12, v._13, 0.f, v._21, v._22, v._23, 0.f, v._31, v._32, v._33, 0.f };
		memcpy(pc.data(), view, sizeof(view));
		u32* pu = reinterpret_cast<u32*>(pc.data());
		pu[12] = rw; pu[13] = rh;
		pu[14] = s_gip_raw.srv.index;
		pu[15] = s_rb.rad_uav.index;
		pu[16] = s_rb.viewz_uav.index;
		pu[17] = s_rb.norm_uav.index;
		pc[18] = gc[19];
		pc[19] = 3.0f; pc[20] = 0.1f; pc[21] = 20.0f; // ReblurHitDistanceParameters defaults
		pu[22] = has_mv ? s_mv_srv.index : 0xFFFFFFFFu;
		pu[23] = s_rb.mv_uav.index;
		pu[24] = scale; pu[25] = fw; pu[26] = fh;
		u32* ou = reinterpret_cast<u32*>(oc.data());
		ou[0] = fw; ou[1] = fh;
		ou[2] = s_rb.out_srv.index;
		ou[3] = s_gip_raw.srv.index;
		ou[4] = s_gip_out.uav.index;
		oc[5] = gc[19];
		ou[6] = scale; ou[7] = rw; ou[8] = rh;
	}
	dx12::Resource* rb_rad = s_rb.rad;
	dx12::Resource* rb_viewz = s_rb.viewz;
	dx12::Resource* rb_norm = s_rb.norm;
	dx12::Resource* rb_out = s_rb.out;
	dx12::Resource* rb_mv = s_rb.mv;
	ID3D12RootSignature* rb_root = s_rb.root;
	ID3D12DescriptorHeap* rb_heap = s_rb.cpu_heap;
	const UINT rb_inc = s_rb.cpu_inc;
	ID3D12PipelineState* pso_gn = s_gn_pso;
	ID3D12PipelineState* pso_go = s_go_pso;
#endif

	std::array<float, kConstants> roc = {};
	if (gi_raw)
	{
		u32* ru = reinterpret_cast<u32*>(roc.data());
		ru[0] = fw; ru[1] = fh; ru[3] = s_gip_raw.srv.index; ru[4] = s_gip_out.uav.index;
		roc[5] = gc[19];
		ru[6] = scale; ru[7] = rw; ru[8] = rh;
		ru[2] = frame_idx; // RTX: stochastic upsampling under RR
	}
	ID3D12PipelineState* pso_gro = s_gro_pso;

	std::vector<Read> reads;
	scene_reads(reads, false);
	const D3D12_RESOURCE_STATES srv_state = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
	const D3D12_RESOURCE_STATES both_srv = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
	const D3D12_GPU_VIRTUAL_ADDRESS env_va = update_env_constants(reads, false);
	if (!env_va)
		return false;
	reads.push_back({ pos_res, both_srv });
	if (has_mv)
		reads.push_back({ mv_res, both_srv });

	ID3D12Resource* sharc0 = s_sharc_buf[0];
	ID3D12Resource* sharc1 = s_sharc_buf[1];
	ID3D12Resource* sharc2 = s_sharc_buf[2];
	dx12::Resource* raw_res = s_gip_raw.tex;
	dx12::Resource* hist_curr = s_gip_hist[curr_idx].tex;
	dx12::Resource* hist_prev = s_gip_hist[prev_idx].tex;
	dx12::Resource* z_curr = s_gip_z[curr_idx].tex;
	dx12::Resource* z_prev = s_gip_z[prev_idx].tex;
	dx12::Resource* out_res = s_gip_out.tex;
	ID3D12PipelineState* pso_su = s_su_pso;
	ID3D12PipelineState* pso_sr = s_sr_pso;
	ID3D12PipelineState* pso_gp = s_gp_pso;
	ID3D12PipelineState* pso_gt = s_gt_pso;
	ID3D12PipelineState* pso_gs = s_gs_pso;
	ID3D12RootSignature* root = s_root;
	ID3D12Resource* tlas = s_scene.tlas;
	ID3D12DescriptorHeap* heap = HW.pContext->ShaderVisibleHeap();
	const D3D12_GPU_VIRTUAL_ADDRESS geom_va = s_scene.geom_base_buf ? s_scene.geom_base_buf->GetGPUVirtualAddress() : 0;
	const D3D12_GPU_DESCRIPTOR_HANDLE pos_gpu = s_pos_gpu;
	const D3D12_GPU_DESCRIPTOR_HANDLE tbl_uav = s_gip_raw.uav_tbl_gpu;
	const bool first_use = clear;
	const bool transition_sharc = s_sharc_fresh;
	s_sharc_fresh = false;
	ID3D12QueryHeap* qheap = s_gip_qheap;
	ID3D12Resource* qread = s_gip_qread;
	const u32 q_base = q_slot * kGipTs;

	RCache.OnFrameEnd();
	HW.pContext->ExecuteNative([=](dx12::Context::NativeRecorder& r) {
		for (const Read& x : reads)
			r.Transition(x.res, x.state);
		r.Transition(raw_res, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		ID3D12GraphicsCommandList* l = r.List();
		auto stamp = [&](u32 k) {
			if (qheap)
				r.List()->EndQuery(qheap, D3D12_QUERY_TYPE_TIMESTAMP, q_base + k);
		};
		stamp(0);
		if (transition_sharc)
		{
			// the SHaRC buffers stay in UNORDERED_ACCESS from their first use on
			D3D12_RESOURCE_BARRIER b[3] = {};
			ID3D12Resource* bufs[3] = { sharc0, sharc1, sharc2 };
			for (int i = 0; i < 3; ++i)
			{
				b[i].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
				b[i].Transition.pResource = bufs[i];
				b[i].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
				b[i].Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
				b[i].Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
			}
			l->ResourceBarrier(3, b);
		}
		D3D12_RESOURCE_BARRIER uavb = {};
		uavb.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
		auto bind_rt = [&]() {
			l = r.List();
			l->SetDescriptorHeaps(1, &heap);
			l->SetComputeRootSignature(root);
			l->SetComputeRootShaderResourceView(1, tlas->GetGPUVirtualAddress());
			l->SetComputeRootDescriptorTable(2, tbl_uav);
			l->SetComputeRootDescriptorTable(3, pos_gpu);
			l->SetComputeRootShaderResourceView(4, geom_va);
			l->SetComputeRootConstantBufferView(5, env_va);
		};
		bind_rt();
		if (first_use)
		{
			// clear the cache (the resolve shader in clear mode); regular update + resolve from the next frame on
			l->SetPipelineState(pso_sr);
			l->SetComputeRoot32BitConstants(0, kConstants, rc.data(), 0);
			l->Dispatch(_min((kSharcCapacity + 63u) / 64u, 32768u), _max(1u, (kSharcCapacity + 63u) / 64u / 32768u), 1);
			l->ResourceBarrier(1, &uavb);
			stamp(1);
		}
		else
		{
			l->SetPipelineState(pso_su);
			l->SetComputeRoot32BitConstants(0, kConstants, uc.data(), 0);
			l->Dispatch((uw + 7u) / 8u, (uh + 7u) / 8u, 1);
			l->ResourceBarrier(1, &uavb);
			stamp(1);
			l->SetPipelineState(pso_sr);
			l->SetComputeRoot32BitConstants(0, kConstants, rc.data(), 0);
			l->Dispatch(_min((kSharcCapacity + 63u) / 64u, 32768u), _max(1u, (kSharcCapacity + 63u) / 64u / 32768u), 1);
			l->ResourceBarrier(1, &uavb);
		}
		stamp(2);
		l->SetPipelineState(pso_gp);
		l->SetComputeRoot32BitConstants(0, kConstants, gc.data(), 0);
		l->Dispatch((rw + 7u) / 8u, (rh + 7u) / 8u, 1);
		stamp(3);

#ifdef XR_NRD_SDK
		if (use_nrd)
		{
			r.Transition(raw_res, srv_state);
			r.Transition(rb_rad, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
			r.Transition(rb_viewz, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
			r.Transition(rb_norm, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
			r.Transition(rb_mv, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
			l = r.List();
			l->SetPipelineState(pso_gn);
			l->SetComputeRoot32BitConstants(0, kConstants, pc.data(), 0);
			l->Dispatch((rw + 7u) / 8u, (rh + 7u) / 8u, 1);

			rb_record(r, nrd_passes, rb_root, rb_heap, rb_inc);

			r.Transition(rb_out, srv_state);
			r.Transition(out_res, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
			bind_rt();
			l->SetPipelineState(pso_go);
			l->SetComputeRoot32BitConstants(0, kConstants, oc.data(), 0);
			l->Dispatch((fw + 7u) / 8u, (fh + 7u) / 8u, 1);
		}
		else
#endif
		if (gi_raw)
		{
			r.Transition(raw_res, srv_state);
			r.Transition(out_res, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
			l = r.List();
			l->SetPipelineState(pso_gro);
			l->SetComputeRoot32BitConstants(0, kConstants, roc.data(), 0);
			l->Dispatch((fw + 7u) / 8u, (fh + 7u) / 8u, 1);
		}
		else
		{
			r.Transition(raw_res, srv_state);
			r.Transition(hist_prev, srv_state);
			r.Transition(z_prev, srv_state);
			r.Transition(hist_curr, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
			r.Transition(z_curr, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
			l = r.List();
			l->SetPipelineState(pso_gt);
			l->SetComputeRoot32BitConstants(0, kConstants, tc.data(), 0);
			l->Dispatch((rw + 7u) / 8u, (rh + 7u) / 8u, 1);

			r.Transition(hist_curr, srv_state);
			r.Transition(z_curr, srv_state);
			r.Transition(out_res, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
			l = r.List();
			l->SetPipelineState(pso_gs);
			l->SetComputeRoot32BitConstants(0, kConstants, sc.data(), 0);
			l->Dispatch((fw + 7u) / 8u, (fh + 7u) / 8u, 1);
		}
		stamp(4);
		if (qheap && qread)
			r.List()->ResolveQueryData(qheap, D3D12_QUERY_TYPE_TIMESTAMP, q_base, kGipTs, qread, u64(q_base) * 8u);
		r.Transition(out_res, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
	});
	RCache.OnFrameEnd();

	s_sharc_clear = false;
	s_gip_prev_vp = Device.mFullTransform;
	s_gip_prev_pos = Device.vCameraPosition;
	s_gip_prev_dir = Device.vCameraDirection;
	s_gip_last_frame = Device.dwFrame;
	s_gip_reset = false;
	s_gip_prev_half = int(scale);
	s_gip_prev_nrd = use_nrd ? 1 : (gi_raw ? 2 : 0);
	s_gip_active = true;
	return true;
}

bool hud_gi_active()
{
	return s_hud_gi_active && ps_rtx_gi_hud != 0 && s_hud_gi_last_frame == Device.dwFrame;
}

bool hud_gi(CRenderTarget* t)
{
	s_hud_gi_active = false;
	if (!t || Device.m_SecondViewport.IsSVPFrame())
		return false;
	if (!ps_rtx_enable || !ps_rtx_gi || !ps_rtx_gi_hud || !s_scene.ready || !s_scene.tlas)
	{
		s_hud_gi_reset = true;
		return false;
	}
	const bool ddgi_ok = ps_rtx_gi_probes != 0 && s_gi_irr && s_gi_dist && s_gi_state;
	const bool sharc_ok = ps_rtx_gi_pixel != 0 && s_sharc_alloc && s_sharc_buf[0] && s_sharc_buf[1] && s_sharc_buf[2];
	if (!ddgi_ok && !sharc_ok)
		return false;
	if (!check_device() || !create_pipeline(L"rt_hud_gi.hlsl", s_hgi_pso, s_hgi_failed))
		return false;

	auto surf_ptr = [](CRT* rt) -> dx12::Resource* {
		dx12::Resource* r = rt && rt->pTexture ? rt->pTexture->surface_get() : nullptr;
		if (r) r->Release();
		return r;
	};
	CRT* position = t->rt_Position._get();
	dx12::Resource* pos_res = surf_ptr(position);
	dx12::Resource* mv_res = surf_ptr(t->rt_ssfx_motion_vectors._get());
	if (!position || !pos_res || !ensure_position_srv(pos_res))
		return false;
	const u32 w = position->dwWidth, h = position->dwHeight;
	if (!s_hud_gi_out.tex || s_hud_gi_w != w || s_hud_gi_h != h)
	{
		if (s_hud_gi_out.tex)
			HW.pDevice->WaitIdle();
		if (s_hud_gi_tex._get())
			s_hud_gi_tex->surface_set(nullptr);
		s_hud_gi_tex = nullptr;
		if (!gip_make(s_hud_gi_out, w, h, DXGI_FORMAT_R16G16B16A16_FLOAT) ||
		    !gip_make(s_hud_gi_hist[0], w, h, DXGI_FORMAT_R16G16B16A16_FLOAT) ||
		    !gip_make(s_hud_gi_hist[1], w, h, DXGI_FORMAT_R16G16B16A16_FLOAT))
			return false;
		s_hud_gi_tex = DEV->_CreateTexture("$user$rtx_hud_gi");
		s_hud_gi_tex->surface_set(s_hud_gi_out.tex);
		s_hud_gi_w = w; s_hud_gi_h = h;
		s_hud_gi_reset = true;
	}
	const bool has_mv = mv_res && RImplementation.o.ssfx_motionvectors && ensure_mv_srv(mv_res);
	const u32 frame_idx = s_hud_gi_frame++;
	const u32 curr_idx = frame_idx & 1u, prev_idx = curr_idx ^ 1u;
	const bool reset = s_hud_gi_reset || Device.dwPrecacheFrame != 0 || s_hud_gi_last_frame == 0 ||
	                   (Device.dwFrame - s_hud_gi_last_frame > 3);

	std::array<float, kConstants> c = {};
	common_constants(c.data(), w, h, frame_idx);
	u32* cu = reinterpret_cast<u32*>(c.data());
	cu[20] = w; cu[21] = h; cu[22] = frame_idx;
	cu[23] = sharc_ok ? 1u : 0u;
	cu[27] = w; cu[28] = h;
	cu[29] = has_mv ? 1u : 0u;
	cu[30] = s_hud_gi_hist[curr_idx].uav.index;
	cu[31] = sharc_ok ? s_sharc_uav[0].index : 0u;
	cu[32] = sharc_ok ? s_sharc_uav[1].index : 0u;
	cu[33] = sharc_ok ? s_sharc_uav[2].index : 0u;
	cu[34] = sharc_ok ? s_sharc_cap : 0u;
	c[35] = _max(ps_rtx_sharc_scale, 1.f);
	c[36] = hud_clip_scale_x();
	cu[37] = has_mv ? s_mv_srv.index : 0u;
	c[38] = hud_clip_scale_y();
	c[39] = reset ? 1.f : 0.f;
	cu[45] = s_hud_gi_hist[prev_idx].srv.index;
	cu[46] = s_hud_gi_out.uav.index;
	cu[47] = ddgi_ok ? 1u : 0u;

	std::vector<Read> reads;
	const D3D12_RESOURCE_STATES srv_state = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
	const D3D12_RESOURCE_STATES both_srv = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
	const D3D12_GPU_VIRTUAL_ADDRESS env_va = update_env_constants(reads, false);
	if (!env_va)
		return false;
	reads.push_back({ pos_res, both_srv });
	if (has_mv)
		reads.push_back({ mv_res, both_srv });
	reads.push_back({ s_hud_gi_hist[prev_idx].tex, srv_state });

	dx12::Resource* hist_cur = s_hud_gi_hist[curr_idx].tex;
	dx12::Resource* out_res = s_hud_gi_out.tex;
	ID3D12PipelineState* pso = s_hgi_pso;
	ID3D12RootSignature* root = s_root;
	ID3D12Resource* tlas = s_scene.tlas;
	ID3D12DescriptorHeap* heap = HW.pContext->ShaderVisibleHeap();
	const D3D12_GPU_VIRTUAL_ADDRESS geom_va = s_scene.geom_base_buf ? s_scene.geom_base_buf->GetGPUVirtualAddress() : 0;
	const D3D12_GPU_DESCRIPTOR_HANDLE pos_gpu = s_pos_gpu;
	const D3D12_GPU_DESCRIPTOR_HANDLE tbl_uav = s_hud_gi_out.uav_tbl_gpu;

	RCache.OnFrameEnd();
	HW.pContext->ExecuteNative([=](dx12::Context::NativeRecorder& r) {
		for (const Read& x : reads)
			r.Transition(x.res, x.state);
		r.Transition(hist_cur, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		r.Transition(out_res, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		ID3D12GraphicsCommandList* l = r.List();
		l->SetDescriptorHeaps(1, &heap);
		l->SetComputeRootSignature(root);
		l->SetPipelineState(pso);
		l->SetComputeRoot32BitConstants(0, kConstants, c.data(), 0);
		l->SetComputeRootShaderResourceView(1, tlas->GetGPUVirtualAddress());
		l->SetComputeRootDescriptorTable(2, tbl_uav);
		l->SetComputeRootDescriptorTable(3, pos_gpu);
		l->SetComputeRootShaderResourceView(4, geom_va);
		l->SetComputeRootConstantBufferView(5, env_va);
		l->Dispatch((w + 7u) / 8u, (h + 7u) / 8u, 1);
		r.Transition(out_res, both_srv);
	});
	RCache.OnFrameEnd();

	s_hud_gi_last_frame = Device.dwFrame;
	s_hud_gi_reset = false;
	s_hud_gi_active = true;
	return true;
}

bool rain_active()
{
	return s_rain_active && ps_rtx_enable != 0 && ps_rtx_rain != 0 && s_rain_last_frame == Device.dwFrame;
}

bool rain_exposure(CRenderTarget* t)
{
	s_rain_active = false;
	if (!t || Device.m_SecondViewport.IsSVPFrame())
		return false;
	if (!ps_rtx_enable || !ps_rtx_rain || !s_scene.ready || !s_scene.tlas)
	{
		s_rain_reset = true;
		return false;
	}
	if (!check_device() || !create_pipeline(L"rt_rain.hlsl", s_rain_pso, s_rain_failed))
		return false;

	auto surf_ptr = [](CRT* rt) -> dx12::Resource* {
		dx12::Resource* r = rt && rt->pTexture ? rt->pTexture->surface_get() : nullptr;
		if (r) r->Release();
		return r;
	};
	CRT* position = t->rt_Position._get();
	dx12::Resource* pos_res = surf_ptr(position);
	dx12::Resource* mv_res = surf_ptr(t->rt_ssfx_motion_vectors._get());
	if (!position || !pos_res || !ensure_position_srv(pos_res))
		return false;
	const u32 fw = position->dwWidth, fh = position->dwHeight;
	const u32 rw = _max(1u, (fw + 1u) / 2u), rh = _max(1u, (fh + 1u) / 2u);
	if (!s_rain_out.tex || s_rain_w != rw || s_rain_h != rh)
	{
		if (s_rain_out.tex)
			HW.pDevice->WaitIdle();
		if (s_rain_tex._get())
			s_rain_tex->surface_set(nullptr);
		s_rain_tex = nullptr;
		if (!gip_make(s_rain_out, rw, rh, DXGI_FORMAT_R16G16_FLOAT) ||
		    !gip_make(s_rain_hist[0], rw, rh, DXGI_FORMAT_R16G16_FLOAT) ||
		    !gip_make(s_rain_hist[1], rw, rh, DXGI_FORMAT_R16G16_FLOAT))
			return false;
		s_rain_tex = DEV->_CreateTexture("$user$rtx_rain");
		s_rain_tex->surface_set(s_rain_out.tex);
		s_rain_w = rw; s_rain_h = rh;
		s_rain_reset = true;
	}
	const bool has_mv = mv_res && RImplementation.o.ssfx_motionvectors && ensure_mv_srv(mv_res);
	const u32 frame_idx = s_rain_frame++;
	const u32 curr_idx = frame_idx & 1u, prev_idx = curr_idx ^ 1u;
	const bool reset = s_rain_reset || Device.dwPrecacheFrame != 0 || s_rain_last_frame == 0 ||
	                   (Device.dwFrame - s_rain_last_frame > 3);

	float wind_x = 0.f, wind_z = 0.f;
	if (g_pGamePersistent && g_pGamePersistent->Environment().CurrentEnv)
	{
		const CEnvDescriptorMixer& env = *g_pGamePersistent->Environment().CurrentEnv;
		const float tilt = clampr(env.wind_velocity * 0.015f, 0.f, 0.30f);
		wind_x = -sinf(env.wind_direction) * tilt;
		wind_z = -cosf(env.wind_direction) * tilt;
	}

	std::array<float, kConstants> c = {};
	common_constants(c.data(), fw, fh, frame_idx);
	u32* cu = reinterpret_cast<u32*>(c.data());
	cu[20] = rw; cu[21] = rh; cu[22] = frame_idx;
	cu[23] = kMaskStatic | (ps_rtx_trees ? kMaskTrees : 0u) | (ps_rtx_dyn ? kMaskDyn : 0u);
	cu[27] = fw; cu[28] = fh;
	cu[29] = has_mv ? 1u : 0u;
	cu[30] = s_rain_hist[curr_idx].uav.index;
	c[35] = clampr(Device.fTimeDelta, 0.001f, 0.2f);
	c[36] = wind_x;
	cu[37] = has_mv ? s_mv_srv.index : 0u;
	c[38] = wind_z;
	c[39] = reset ? 1.f : 0.f;
	cu[45] = s_rain_hist[prev_idx].srv.index;
	cu[46] = s_rain_out.uav.index;

	std::vector<Read> reads;
	scene_reads(reads, true);
	const D3D12_RESOURCE_STATES srv_state = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
	const D3D12_RESOURCE_STATES both_srv = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
	const D3D12_GPU_VIRTUAL_ADDRESS env_va = update_env_constants(reads, true);
	if (!env_va)
		return false;
	reads.push_back({ pos_res, both_srv });
	if (has_mv)
		reads.push_back({ mv_res, both_srv });
	reads.push_back({ s_rain_hist[prev_idx].tex, srv_state });

	dx12::Resource* hist_cur = s_rain_hist[curr_idx].tex;
	dx12::Resource* out_res = s_rain_out.tex;
	ID3D12PipelineState* pso = s_rain_pso;
	ID3D12RootSignature* root = s_root;
	ID3D12Resource* tlas = s_scene.tlas;
	ID3D12DescriptorHeap* heap = HW.pContext->ShaderVisibleHeap();
	const D3D12_GPU_VIRTUAL_ADDRESS geom_va = s_scene.geom_base_buf ? s_scene.geom_base_buf->GetGPUVirtualAddress() : 0;
	const D3D12_GPU_DESCRIPTOR_HANDLE pos_gpu = s_pos_gpu;
	const D3D12_GPU_DESCRIPTOR_HANDLE tbl_uav = s_rain_out.uav_tbl_gpu;

	RCache.OnFrameEnd();
	HW.pContext->ExecuteNative([=](dx12::Context::NativeRecorder& r) {
		for (const Read& x : reads)
			r.Transition(x.res, x.state);
		r.Transition(hist_cur, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		r.Transition(out_res, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		ID3D12GraphicsCommandList* l = r.List();
		l->SetDescriptorHeaps(1, &heap);
		l->SetComputeRootSignature(root);
		l->SetPipelineState(pso);
		l->SetComputeRoot32BitConstants(0, kConstants, c.data(), 0);
		l->SetComputeRootShaderResourceView(1, tlas->GetGPUVirtualAddress());
		l->SetComputeRootDescriptorTable(2, tbl_uav);
		l->SetComputeRootDescriptorTable(3, pos_gpu);
		l->SetComputeRootShaderResourceView(4, geom_va);
		l->SetComputeRootConstantBufferView(5, env_va);
		l->Dispatch((rw + 7u) / 8u, (rh + 7u) / 8u, 1);
		r.Transition(out_res, both_srv);
	});
	RCache.OnFrameEnd();

	s_rain_last_frame = Device.dwFrame;
	s_rain_reset = false;
	s_rain_active = true;
	return true;
}


bool rr_guides(CRenderTarget* t)
{
	s_rr_valid = false;
	if (!t || !g_rtx_rr_live || Device.m_SecondViewport.IsSVPFrame())
		return false;
	if (!check_device() || !create_pipeline(L"rt_rr_guides.hlsl", s_rrg_pso, s_rrg_failed))
		return false;
	auto surf_ptr = [](CRT* rt) -> dx12::Resource* {
		dx12::Resource* r = rt && rt->pTexture ? rt->pTexture->surface_get() : nullptr;
		if (r)
			r->Release();
		return r;
	};
	CRT* position = t->rt_Position._get();
	dx12::Resource* pos_res = surf_ptr(position);
	dx12::Resource* col_res = surf_ptr(t->rt_Color._get());
	dx12::Resource* mv_res = surf_ptr(t->rt_ssfx_motion_vectors._get());
	if (!position || !pos_res || !col_res)
		return false;
	const u32 w = position->dwWidth, h = position->dwHeight;
	if (!ensure_position_srv(pos_res) || !ensure_gbuf_color_srv(col_res))
		return false;
	if (!s_rr_diff.tex || s_rr_w != w || s_rr_h != h)
	{
		if (s_rr_diff.tex)
			HW.pDevice->WaitIdle();
		if (!gip_make(s_rr_diff, w, h, DXGI_FORMAT_R8G8B8A8_UNORM) || !gip_make(s_rr_spec, w, h, DXGI_FORMAT_R8G8B8A8_UNORM) ||
		    !gip_make(s_rr_nrm, w, h, DXGI_FORMAT_R16G16B16A16_FLOAT))
			return false;
		s_rr_w = w; s_rr_h = h;
		Msg("* RTX: DLSS RR guide buffers %ux%u", w, h);
	}
	const bool has_mv = mv_res && RImplementation.o.ssfx_motionvectors && ensure_mv_srv(mv_res);

	std::array<float, kConstants> tmp = {}, c = {};
	common_constants(tmp.data(), w, h, Device.dwFrame);
	u32* cu = reinterpret_cast<u32*>(c.data());
	cu[0] = w; cu[1] = h;
	cu[2] = s_gbuf_col_srv.index;
	cu[3] = has_mv ? s_mv_srv.index : 0xFFFFFFFFu;
	cu[4] = s_rr_diff.uav.index; cu[5] = s_rr_spec.uav.index; cu[6] = s_rr_nrm.uav.index;
	c[7] = tmp[19];
	c[8] = ps_rtx_refl_smooth; c[9] = ps_rtx_refl_weapon_smooth;
	const Fmatrix& iv = Device.mInvView;
	c[12] = iv._11; c[13] = iv._12; c[14] = iv._13;
	c[16] = iv._21; c[17] = iv._22; c[18] = iv._23;
	c[20] = iv._31; c[21] = iv._32; c[22] = iv._33;

	std::vector<Read> reads;
	const D3D12_GPU_VIRTUAL_ADDRESS env_va = update_env_constants(reads, false);
	if (!env_va)
		return false;
	const D3D12_RESOURCE_STATES both_srv = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
	reads.push_back({ pos_res, both_srv });
	reads.push_back({ col_res, both_srv });
	if (has_mv)
		reads.push_back({ mv_res, both_srv });
	dx12::Resource* outs[3] = { s_rr_diff.tex, s_rr_spec.tex, s_rr_nrm.tex };
	ID3D12PipelineState* pso = s_rrg_pso;
	ID3D12RootSignature* root = s_root;
	ID3D12DescriptorHeap* heap = HW.pContext->ShaderVisibleHeap();
	const D3D12_GPU_DESCRIPTOR_HANDLE pos_gpu = s_pos_gpu;
	const D3D12_GPU_DESCRIPTOR_HANDLE tbl_uav = s_rr_diff.uav_tbl_gpu;
	ID3D12Resource* tlas = s_scene.tlas;
	const D3D12_GPU_VIRTUAL_ADDRESS geom_va = s_scene.geom_base_buf ? s_scene.geom_base_buf->GetGPUVirtualAddress() : 0;

	RCache.OnFrameEnd();
	HW.pContext->ExecuteNative([=](dx12::Context::NativeRecorder& r) {
		for (const Read& x : reads)
			r.Transition(x.res, x.state);
		for (dx12::Resource* o : outs)
			r.Transition(o, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		ID3D12GraphicsCommandList* l = r.List();
		l->SetDescriptorHeaps(1, &heap);
		l->SetComputeRootSignature(root);
		l->SetPipelineState(pso);
		l->SetComputeRoot32BitConstants(0, kConstants, c.data(), 0);
		if (tlas)
			l->SetComputeRootShaderResourceView(1, tlas->GetGPUVirtualAddress());
		l->SetComputeRootDescriptorTable(2, tbl_uav);
		l->SetComputeRootDescriptorTable(3, pos_gpu);
		if (geom_va)
			l->SetComputeRootShaderResourceView(4, geom_va);
		l->SetComputeRootConstantBufferView(5, env_va);
		l->Dispatch((w + 7u) / 8u, (h + 7u) / 8u, 1);
		for (dx12::Resource* o : outs)
			r.Transition(o, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
	});
	RCache.OnFrameEnd();
	s_rr_valid = true;
	return true;
}


// RTX: the material editor and the player's marks. The shared primary pass writes the surface under the
// crosshair (world or HUD) to a 1x1 target, copied every frame it is wanted into a ring of readback buffers; the CPU
// reads a slot a few frames later. Picking (F8): that surface is the selection and gets an outline (debug view 18 over
// the frame); confirming fixes it and the outline goes; the sliders write a live adjustment of its base texture (GPU
// rows, at once); saving keeps it in logs/rt_materials_user.ltx and appends a report line. rt_mat_mark marks at once.
namespace
{
	GipTex s_mark_tex;
	const u32 kPickRing = 8;
	ID3D12Resource* s_pick_rb[kPickRing] = {};
	u32 s_pick_written[kPickRing] = {};
	int s_mark_state = 0; // 0 idle, 1 requested, 2 copied at s_mark_frame
	u32 s_mark_frame = 0, s_mark_shot = 0;
	string256 s_mark_result = "";
	// editor: 0 off, 1 picking (outline follows the crosshair), 2 editing, 3 weapon tab (outline on the chosen part)
	int s_edit_state = 0;
	int s_edit_saved_debug = 0;
	u32 s_sel_tex = 0xFFFFFFFFu;
	u32 s_pick_last[4] = { 0xFFFFFFFFu, 0, 0, 0 };
	// RTX: a click in the editor picks the surface under the mouse (world or a weapon part): 0 idle, 1 requested,
	// 2 copied at s_click_frame; the pixel rides in the primary pass constants (0xFFFFFFFF: the crosshair)
	int s_click_state = 0;
	u32 s_click_frame = 0, s_pick_xy = 0xFFFFFFFFu;
	string512 s_click_result = "none";
	// RTX: the player's note on the problem (category and free text), written into the report lines
	xr_string s_note_cat, s_note_text;
	xr_string s_edit_name;
	u32 s_edit_kind = 0, s_edit_flags = 0, s_edit_metal = 0, s_edit_tex = 0xFFFFFFFFu;
	MatTweak s_edit_backup;
	bool s_edit_had = false;
	xr_vector<xr_string> s_hud_names;
	xr_vector<u32> s_hud_idx, s_hud_flags;
	// RTX: the editor's gloss histogram of the selected texture (16 bins over its visible pixels), read back like picks
	GipTex s_hist_tex;
	ID3D12Resource* s_hist_rb[8] = {};
	u32 s_hist_written[8] = {};
	u32 s_hist[16] = {};
	// RTX: the editor's 2D view of the selected texture, $user$rtx_mat_preview (512x512), -1: off
	int s_preview_mode = -1;
	GipTex s_preview;
	ref_texture s_preview_texture;
	ID3D12PipelineState* s_preview_pso = nullptr;
	bool s_preview_failed = false;
}

void mat_mark_result(LPCSTR text)
{
	xr_strcpy(s_mark_result, text);
	Msg("* RTX: %s", text);
}

static bool mat_model_on() { return ps_rtx_enable && ps_rtx_mat_classes && ps_rtx_mat_detail > 0.f && ps_rtx_mat_raster; }

void mat_mark()
{
	if (!ps_rtx_enable || !g_pGameLevel || !s_scene.ready) { mat_mark_result("mark: no ray traced level"); return; }
	if (!mat_model_on()) { mat_mark_result("mark: the surface material model is off"); return; }
	if (s_mark_state != 0) return;
	s_mark_state = 1;
	s_mark_shot = Device.dwFrame;
	xr_strcpy(s_mark_result, "mark: pending");
	RImplementation.Screenshot(IRender_interface::SM_NORMAL, nullptr); // the look being reported, before the mark applies
}

LPCSTR mat_mark_last() { return s_mark_result; }

static xr_string tex_name_of(u32 tex)
{
	for (const auto& t : s_scene.textures)
		if (t.view.index == tex && t.tex._get()) return mat_name(*t.tex->cName);
	return "";
}

static void mat_report_line(LPCSTR action, const xr_string& name, u32 kind, u32 flags, u32 metal, const MatTweak* tw)
{
	const u32 cls = (flags >> kGeomClassShift) & 255u, recipe = (flags >> kGeomRecipeShift) & 15u;
	xr_string object = kind == 2 ? "HUD (hands/weapon)" : "level geometry";
	collide::rq_result rq;
	if (kind == 1 && g_pGameLevel->ObjectSpace.RayPick(Device.vCameraPosition, Device.vCameraDirection, 300.f, collide::rqtObject, rq,
		g_pGameLevel->CurrentViewEntity()) && rq.O)
		object = xr_string(*rq.O->cName()) + " / " + (rq.O->cNameVisual().size() ? *rq.O->cNameVisual() : "?");
	string_path path; metal_report_path(path);
	IReader* old = FS.r_open(path);
	xr_vector<u8> keep;
	if (old) { keep.assign((u8*)old->pointer(), (u8*)old->pointer() + old->length()); FS.r_close(old); }
	IWriter* w = FS.w_open(path);
	if (!w) return;
	if (!keep.empty()) w->w(keep.data(), u32(keep.size()));
	string64 stamp; timestamp(stamp);
	const auto* env = g_pGamePersistent ? g_pGamePersistent->Environment().CurrentEnv : nullptr;
	string512 tweak = "";
	if (tw) { string512 v; tweak_format(*tw, v, sizeof(v)); xr_sprintf(tweak, "\ttweak2=%s", v); }
	string1024 note = "";
	if (!s_note_cat.empty() || !s_note_text.empty())
		xr_sprintf(note, "\tcategory=%s\tcomment=%s", s_note_cat.empty() ? "other" : s_note_cat.c_str(), s_note_text.c_str());
	w->w_printf("%s\t%s\ttexture=%s\tobject=%s\tclass=%s\trecipe=%s\tmetal=%.2f\tlevel=%s\tpos=%.2f,%.2f,%.2f\tdir=%.3f,%.3f,%.3f\tweather=%s\train=%.2f\tscreenshot_frame=%u%s%s\r\n",
		stamp, action, name.c_str(), object.c_str(), cls < 12 ? kMatNames[cls] : "?",
		recipe < s_metal_names.size() ? s_metal_names[recipe].c_str() : "?", (metal & 0x100u) ? float(metal & 255u) / 255.f : -1.f,
		*g_pGameLevel->name(), Device.vCameraPosition.x, Device.vCameraPosition.y, Device.vCameraPosition.z,
		Device.vCameraDirection.x, Device.vCameraDirection.y, Device.vCameraDirection.z,
		g_pGamePersistent ? *g_pGamePersistent->Environment().GetWeather() : "?", env ? env->rain_density : 0.f, s_mark_shot, tweak, note);
	FS.w_close(w);
}

static void mat_mark_process(const u32 v[4])
{
	const u32 tex = v[0], flags = v[1], metal = v[2], kind = v[3];
	if (kind == 0 || tex == 0xFFFFFFFFu) { mat_mark_result("mark: nothing under the crosshair"); return; }
	const xr_string name = tex_name_of(tex);
	if (name.empty()) { mat_mark_result("mark: the surface has no known base texture"); return; }
	MatTweak& t = s_tweaks[name];
	const bool undo = t.off;
	t.off = !undo;
	string512 text;
	if (undo) xr_sprintf(text, "mark removed: %s", name.c_str());
	else xr_sprintf(text, "marked: %s, metal off", name.c_str());
	if (t.empty()) s_tweaks.erase(name);
	metal_user_save();
	s_sharc_clear = true; s_gip_reset = true; s_refl_hist_reset = true;
	mat_report_line(undo ? "unmark" : "mark", name, kind, flags, metal, nullptr);
	mat_mark_result(text);
	xrLogger::FlushLog();
}

// the editor's outline is debug view 18, drawn over the frame while a selection is shown
static void edit_outline(bool on)
{
	if (on && ps_rtx_debug_view != 18) { s_edit_saved_debug = ps_rtx_debug_view; ps_rtx_debug_view = 18; }
	if (!on && ps_rtx_debug_view == 18) ps_rtx_debug_view = s_edit_saved_debug;
}

// "ok;name;world|hud;class;active recipe;<tweak_format>" with the sliders' starting values where the texture has none
static void edit_values(LPCSTR head)
{
	const auto it = s_tweaks.find(s_edit_name);
	MatTweak t = it == s_tweaks.end() ? MatTweak() : it->second;
	const u32 cls = (s_edit_flags >> kGeomClassShift) & 255u;
	int recipe = t.recipe >= 0 ? t.recipe : int((s_edit_flags >> kGeomRecipeShift) & 15u);
	const bool none = recipe == 0;
	if (!t.metal) {
		const int from = none ? _max(recipe_index("trim"), 0) : recipe;
		RTMetalRule r; memcpy(&r, &s_mat_classes[kMatRowRecipes + from], sizeof(r));
		t.m_prior = r.prior; t.m_gw = r.gloss_weight; t.m_thr = r.gloss_lo; t.m_soft = r.gloss_hi - r.gloss_lo; t.m_rust = r.rust_weight; t.m_dark = r.dark_hi;
	}
	if (!t.levels && cls > 0 && cls < 11) { t.r_lo = s_mat_classes[cls].rough_min; t.r_hi = s_mat_classes[cls].rough_max; }
	string512 v; tweak_format(t, v, sizeof(v));
	xr_sprintf(s_mark_result, "%s;%s;%s;%s;%s;%s", head, s_edit_name.c_str(), s_edit_kind == 2 ? "hud" : "world", cls < 12 ? kMatNames[cls] : "?",
		none ? (t.metal ? "trim" : "-") : s_metal_names[recipe].c_str(), v);
}

static void edit_begin(const xr_string& name, u32 tex, u32 kind, u32 flags, u32 metal)
{
	s_edit_name = name; s_edit_tex = tex; s_edit_kind = kind; s_edit_flags = flags; s_edit_metal = metal;
	const auto it = s_tweaks.find(name);
	s_edit_had = it != s_tweaks.end();
	s_edit_backup = s_edit_had ? it->second : MatTweak();
	s_mark_shot = Device.dwFrame;
	RImplementation.Screenshot(IRender_interface::SM_NORMAL, nullptr); // the look before any change, for the report
}

static void edit_exit()
{
	s_preview_mode = -1;
	edit_outline(false);
	s_edit_state = 0;
	s_sel_tex = 0xFFFFFFFFu;
	s_click_state = 0; s_pick_xy = 0xFFFFFFFFu;
	s_note_cat.clear(); s_note_text.clear();
}

// rt_mat_edit <pick|confirm|set rb rc mb mc recipe off|save|report|reset|cancel|recipes|hud|hudsel i>
void mat_edit(LPCSTR args)
{
	string256 cmd = ""; float rb = 0, rc = 1, mb = 0, mc = 1; string64 rec = "-"; int off = 0;
	sscanf(args ? args : "", "%63s", cmd);
	if (!xr_strcmp(cmd, "recipes")) {
		xr_string list;
		for (const auto& n : s_metal_names) { if (!list.empty()) list += ","; list += n; }
		xr_strcpy(s_mark_result, list.c_str());
		return;
	}
	if (!xr_strcmp(cmd, "pick")) {
		if (!ps_rtx_enable || !g_pGameLevel || !s_scene.ready) { xr_strcpy(s_mark_result, "error;no ray traced level"); return; }
		if (!mat_model_on()) { xr_strcpy(s_mark_result, "error;the surface material model is off (MCM: materials)"); return; }
		s_edit_state = 1; s_sel_tex = 0xFFFFFFFFu; s_pick_last[3] = 0;
		edit_outline(true);
		xr_strcpy(s_mark_result, "picking");
		return;
	}
	if (!xr_strcmp(cmd, "confirm")) {
		if (s_edit_state != 1) { xr_strcpy(s_mark_result, "error;not picking"); return; }
		const xr_string name = s_pick_last[3] ? tex_name_of(s_pick_last[0]) : xr_string();
		if (name.empty()) { xr_strcpy(s_mark_result, "error;nothing under the crosshair"); return; }
		edit_begin(name, s_pick_last[0], s_pick_last[3], s_pick_last[1], s_pick_last[2]);
		s_edit_state = 2; s_sel_tex = s_pick_last[0]; memset(s_hist, 0, sizeof(s_hist));
		edit_outline(false);
		edit_values("ok");
		return;
	}
	if (!xr_strcmp(cmd, "click")) { // click <x 0..1> <y 0..1>: the surface under the mouse becomes the selection
		float x = -1.f, y = -1.f; sscanf(args, "%*s %f %f", &x, &y);
		if (!ps_rtx_enable || !g_pGameLevel || !s_scene.ready || !mat_model_on() || x < 0.f || x > 1.f || y < 0.f || y > 1.f) {
			xr_strcpy(s_mark_result, "error;no ray traced level or bad point"); return;
		}
		const u32 w = _max(s_ph_w, 1u), h = _max(s_ph_h, 1u);
		s_pick_xy = _min(u32(x * w), w - 1) | (_min(u32(y * h), h - 1) << 16);
		s_click_state = 1;
		xr_strcpy(s_click_result, "pending");
		xr_strcpy(s_mark_result, "pending");
		return;
	}
	if (!xr_strcmp(cmd, "clickpoll")) {
		xr_strcpy(s_mark_result, s_click_state != 0 ? "pending" : s_click_result);
		return;
	}
	if (!xr_strcmp(cmd, "note")) { // note <category>;<free text>
		const char* v = args; while (*v && *v != ' ') ++v; while (*v == ' ') ++v;
		xr_string all = v;
		for (char& ch : all) if (ch == '\t' || ch == '\r' || ch == '\n') ch = ' ';
		const size_t sep = all.find(';');
		s_note_cat = sep == xr_string::npos ? all : all.substr(0, sep);
		s_note_text = sep == xr_string::npos ? xr_string() : all.substr(sep + 1);
		if (s_note_text.size() > 400) s_note_text.resize(400);
		xr_strcpy(s_mark_result, "ok");
		return;
	}
	if (!xr_strcmp(cmd, "hud")) {
		s_hud_names.clear(); s_hud_idx.clear(); s_hud_flags.clear();
		for (const auto& h : s_hud_texs) {
			const xr_string n = tex_name_of(h.first);
			if (n.empty() || std::find(s_hud_names.begin(), s_hud_names.end(), n) != s_hud_names.end()) continue;
			s_hud_names.push_back(n); s_hud_idx.push_back(h.first); s_hud_flags.push_back(h.second);
		}
		xr_string list = std::to_string(s_hud_names.size()).c_str();
		for (const auto& n : s_hud_names) if (list.size() + n.size() + 1 < sizeof(s_mark_result)) list += ";" + n;
		xr_strcpy(s_mark_result, list.c_str());
		return;
	}
	if (!xr_strcmp(cmd, "hudname")) { // the list from "hud", one name at a time (the status holds 255 characters)
		int i = -1; sscanf(args, "%*s %d", &i);
		xr_strcpy(s_mark_result, i >= 0 && i < int(s_hud_names.size()) ? s_hud_names[i].c_str() : "");
		return;
	}
	if (!xr_strcmp(cmd, "hudsel")) {
		int i = -1; sscanf(args, "%*s %d", &i);
		if (i < 0 || i >= int(s_hud_names.size())) { xr_strcpy(s_mark_result, "error;no such part"); return; }
		if (s_edit_state == 2 || s_edit_state == 3) { // leaving the previous selection unsaved restores it
			if (s_edit_had) s_tweaks[s_edit_name] = s_edit_backup; else s_tweaks.erase(s_edit_name);
		}
		edit_begin(s_hud_names[i], s_hud_idx[i], 2, s_hud_flags[i], 0);
		s_edit_state = 3; s_sel_tex = s_hud_idx[i]; memset(s_hist, 0, sizeof(s_hist));
		edit_outline(true);
		edit_values("ok");
		return;
	}
	if (s_edit_state != 2 && s_edit_state != 3) {
		if (!xr_strcmp(cmd, "cancel")) edit_exit();
		xr_strcpy(s_mark_result, "error;nothing selected");
		return;
	}
	if (!xr_strcmp(cmd, "set")) { // set <tweak_format values>
		MatTweak t;
		const char* v = args; while (*v && *v != ' ') ++v;
		if (!tweak_parse(v, t)) { xr_strcpy(s_mark_result, "error;bad values"); return; }
		if (t.empty()) s_tweaks.erase(s_edit_name); else s_tweaks[s_edit_name] = t;
		edit_outline(false); // editing hides the chosen part's outline (the histogram keeps the selection)
		edit_values("ok");
		return;
	}
	if (!xr_strcmp(cmd, "preview")) { // preview <-1|0 albedo|1 gloss|2 metal|3 roughness>
		int m = -1; sscanf(args, "%*s %d", &m);
		s_preview_mode = clampr(m, -1, 3);
		xr_sprintf(s_mark_result, "preview;%d", s_preview_mode);
		return;
	}
	if (!xr_strcmp(cmd, "hist")) {
		string256 h = "hist";
		for (u32 i = 0; i < 16; ++i) { string16 n; xr_sprintf(n, ";%u", s_hist[i]); xr_strcat(h, n); }
		xr_strcpy(s_mark_result, h);
		return;
	}
	if (!xr_strcmp(cmd, "report")) { // tells, changes nothing (the screenshot was taken when the surface was chosen)
		const auto it = s_tweaks.find(s_edit_name);
		const MatTweak t = it == s_tweaks.end() ? MatTweak() : it->second;
		mat_report_line("report", s_edit_name, s_edit_kind, s_edit_flags, s_edit_metal, &t);
		string256 text; xr_sprintf(text, "reported;%s", s_edit_name.c_str());
		mat_mark_result(text);
		xrLogger::FlushLog();
		return;
	}
	if (!xr_strcmp(cmd, "copy")) { // this adjustment on every loaded texture of the same folder
		const size_t slash = s_edit_name.rfind('\\');
		const xr_string folder = slash == xr_string::npos ? xr_string() : s_edit_name.substr(0, slash + 1);
		const auto it = s_tweaks.find(s_edit_name);
		if (folder.empty() || it == s_tweaks.end()) { xr_strcpy(s_mark_result, "error;nothing to copy"); return; }
		const MatTweak t = it->second;
		std::set<xr_string> names;
		for (const auto& tx : s_scene.textures) if (tx.tex._get()) names.insert(mat_name(*tx.tex->cName));
		u32 n = 0;
		for (const auto& name : names)
			if (name != s_edit_name && name.compare(0, folder.size(), folder) == 0 && name.find('\\', folder.size()) == xr_string::npos) { s_tweaks[name] = t; ++n; }
		metal_user_save();
		string256 note; xr_sprintf(note, "copy to %s (%u textures)", folder.c_str(), n);
		mat_report_line(note, s_edit_name, s_edit_kind, s_edit_flags, s_edit_metal, &t);
		xr_sprintf(s_mark_result, "copied;%u;%s", n, folder.c_str());
		return;
	}
	if (!xr_strcmp(cmd, "reset")) { // back to the shipped config (its [texture_tweak] if any)
		const auto b = s_tweaks_base.find(s_edit_name);
		if (b != s_tweaks_base.end()) s_tweaks[s_edit_name] = b->second; else s_tweaks.erase(s_edit_name);
		edit_values("ok");
		return;
	}
	if (!xr_strcmp(cmd, "save")) {
		const bool report = false;
		metal_user_save();
		const auto it = s_tweaks.find(s_edit_name);
		const MatTweak t = it == s_tweaks.end() ? MatTweak() : it->second;
		mat_report_line(report ? "report" : "tweak", s_edit_name, s_edit_kind, s_edit_flags, s_edit_metal, &t);
		s_sharc_clear = true; s_gip_reset = true; s_refl_hist_reset = true;
		string256 text;
		xr_sprintf(text, "%s;%s", report ? "reported" : "saved", s_edit_name.c_str());
		edit_exit();
		mat_mark_result(text);
		xrLogger::FlushLog();
		return;
	}
	if (!xr_strcmp(cmd, "cancel")) {
		if (s_edit_had) s_tweaks[s_edit_name] = s_edit_backup; else s_tweaks.erase(s_edit_name);
		edit_exit();
		xr_strcpy(s_mark_result, "cancelled");
		return;
	}
	xr_strcpy(s_mark_result, "error;unknown command");
}

// RTX: the surface under the clicked pixel becomes the editor's selection (as F8 + confirm, or a weapon part)
static void click_process(const u32 v[4])
{
	const u32 tex = v[0], flags = v[1], metal = v[2], kind = v[3];
	const xr_string name = (kind == 0 || tex == 0xFFFFFFFFu) ? xr_string() : tex_name_of(tex);
	if (name.empty()) { xr_strcpy(s_click_result, "none"); return; }
	if (s_edit_state == 2 || s_edit_state == 3) { // leaving the previous selection unsaved restores it
		if (s_edit_had) s_tweaks[s_edit_name] = s_edit_backup; else s_tweaks.erase(s_edit_name);
	}
	edit_begin(name, tex, kind, flags, metal);
	s_edit_state = kind == 2 ? 3 : 2; s_sel_tex = tex; memset(s_hist, 0, sizeof(s_hist));
	edit_outline(true);
	edit_values("ok");
	xr_strcpy(s_click_result, s_mark_result);
}

// RTX: the pick ring. A mark reads its slot once; the picking editor follows the newest finished slot.
static void mat_mark_poll()
{
	const u32 f = Device.dwFrame;
	auto read_slot = [](u32 slot, u32 v[4]) -> bool {
		void* p = nullptr;
		const D3D12_RANGE range = { 0, 16 };
		if (!s_pick_rb[slot] || FAILED(s_pick_rb[slot]->Map(0, &range, &p))) return false;
		memcpy(v, p, 16);
		const D3D12_RANGE none = { 0, 0 };
		s_pick_rb[slot]->Unmap(0, &none);
		return true;
	};
	if (s_mark_state == 2 && f >= s_mark_frame + Scene::kRing + 2) {
		s_mark_state = 0;
		u32 v[4];
		if (read_slot(s_mark_frame % kPickRing, v)) mat_mark_process(v); else mat_mark_result("mark: readback failed");
	}
	if (s_edit_state == 2 || s_edit_state == 3) {
		const u32 slot = (f + 8 - (Scene::kRing + 2)) % 8;
		void* p = nullptr;
		const D3D12_RANGE range = { 0, 64 };
		if (s_hist_written[slot] && s_hist_written[slot] + Scene::kRing + 2 <= f && s_hist_rb[slot] && SUCCEEDED(s_hist_rb[slot]->Map(0, &range, &p))) {
			memcpy(s_hist, p, sizeof(s_hist));
			const D3D12_RANGE none = { 0, 0 };
			s_hist_rb[slot]->Unmap(0, &none);
		}
	}
	if (s_click_state == 2 && f >= s_click_frame + Scene::kRing + 2) {
		s_click_state = 0; s_pick_xy = 0xFFFFFFFFu;
		u32 v[4];
		if (read_slot(s_click_frame % kPickRing, v)) click_process(v); else xr_strcpy(s_click_result, "none");
	}
	if (s_edit_state == 1) {
		const u32 slot = (f + kPickRing - (Scene::kRing + 2)) % kPickRing;
		u32 v[4];
		if (s_pick_written[slot] && s_pick_written[slot] + Scene::kRing + 2 <= f && read_slot(slot, v)) {
			memcpy(s_pick_last, v, sizeof(v));
			s_sel_tex = v[3] ? v[0] : 0xFFFFFFFFu;
		}
	}
}

bool primary_hits(CRenderTarget* t)
{
	s_ph_frame = 0;
	mat_mark_poll();
	if (!t || (!ps_rtx_primary_shared && !(ps_rtx_mat_classes && ps_rtx_mat_detail > 0.f && ps_rtx_mat_raster)) || !ps_rtx_enable || Device.m_SecondViewport.IsSVPFrame() || !s_scene.ready || !s_scene.tlas)
	{
		if (s_mark_state == 1) { s_mark_state = 0; mat_mark_result("mark: primary rays are off"); }
		if (s_edit_state != 0) { edit_exit(); xr_strcpy(s_mark_result, "error;primary rays are off"); }
		return false;
	}
	if (!check_device() || !create_pipeline(L"rt_primary_hits.hlsl", s_ph_pso, s_ph_failed))
		return false;
	CRT* position = t->rt_Position._get();
	dx12::Resource* pos_res = position && position->pTexture ? position->pTexture->surface_get() : nullptr;
	if (pos_res)
		pos_res->Release();
	if (!position || !pos_res || !ensure_position_srv(pos_res))
		return false;
	const u32 w = position->dwWidth, h = position->dwHeight;
	if (!s_ph_tex.tex || s_ph_w != w || s_ph_h != h)
	{
		if (s_ph_tex.tex)
			HW.pDevice->WaitIdle();
		if (!gip_make(s_ph_tex, w, h, DXGI_FORMAT_R32G32B32A32_UINT))
			return false;
		if (!s_mat_primary_texture._get()) s_mat_primary_texture = DEV->_CreateTexture("$user$rtx_mat_primary");
		s_mat_primary_texture->surface_set(s_ph_tex.tex);
		s_ph_w = w; s_ph_h = h;
		Msg("* RTX: shared primary hits %ux%u", w, h);
	}
	update_frame_scene();

	std::array<float, kConstants> c = {};
	common_constants(c.data(), w, h, Device.dwFrame);
	reinterpret_cast<u32*>(c.data())[27] = s_ph_tex.uav.index;
	// RTX: the HUD models for their recipe metalness (the shadow TLAS), and the rt_mat_mark target
	reinterpret_cast<u32*>(c.data())[28] = hud_shadow_mask();
	c[29] = hud_clip_scale_x();
	bool mark = false;
	const u32 pick_slot = Device.dwFrame % kPickRing;
	if (s_mark_state == 1 || s_edit_state == 1 || s_click_state == 1) {
		if (!s_mark_tex.tex) gip_make(s_mark_tex, 1, 1, DXGI_FORMAT_R32G32B32A32_UINT);
		if (!s_pick_rb[pick_slot]) s_pick_rb[pick_slot] = create_buffer(256, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST);
		mark = s_mark_tex.tex && s_pick_rb[pick_slot];
		if (!mark && s_mark_state == 1) { s_mark_state = 0; mat_mark_result("mark: no readback"); }
	}
	reinterpret_cast<u32*>(c.data())[30] = mark ? s_mark_tex.uav.index : 0xFFFFFFFFu;
	reinterpret_cast<u32*>(c.data())[31] = s_edit_state != 0 ? s_sel_tex : 0xFFFFFFFFu;
	reinterpret_cast<u32*>(c.data())[32] = (mark && s_click_state == 1) ? s_pick_xy : 0xFFFFFFFFu; // the clicked pixel
	dx12::Resource* mark_tex = mark ? s_mark_tex.tex : nullptr;
	ID3D12Resource* mark_rb = mark ? s_pick_rb[pick_slot] : nullptr;

	std::vector<Read> reads;
	scene_reads(reads, false);
	const D3D12_GPU_VIRTUAL_ADDRESS env_va = update_env_constants(reads, false);
	if (!env_va)
		return false;
	reads.push_back({ pos_res, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE });
	dx12::Resource* out = s_ph_tex.tex;
	ID3D12PipelineState* pso = s_ph_pso;
	ID3D12RootSignature* root = s_root;
	ID3D12DescriptorHeap* heap = HW.pContext->ShaderVisibleHeap();
	ID3D12Resource* tlas = s_scene.tlas;
	const D3D12_GPU_VIRTUAL_ADDRESS geom_va = s_scene.geom_base_buf ? s_scene.geom_base_buf->GetGPUVirtualAddress() : 0;
	const D3D12_GPU_DESCRIPTOR_HANDLE pos_gpu = s_pos_gpu;
	const D3D12_GPU_DESCRIPTOR_HANDLE tbl_uav = s_ph_tex.uav_tbl_gpu;
	RCache.OnFrameEnd();
	HW.pContext->ExecuteNative([=](dx12::Context::NativeRecorder& r) {
		for (const Read& x : reads)
			r.Transition(x.res, x.state);
		r.Transition(out, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		ID3D12GraphicsCommandList* l = r.List();
		l->SetDescriptorHeaps(1, &heap);
		l->SetComputeRootSignature(root);
		l->SetPipelineState(pso);
		l->SetComputeRoot32BitConstants(0, kConstants, c.data(), 0);
		l->SetComputeRootShaderResourceView(1, tlas->GetGPUVirtualAddress());
		l->SetComputeRootDescriptorTable(2, tbl_uav);
		l->SetComputeRootDescriptorTable(3, pos_gpu);
		l->SetComputeRootShaderResourceView(4, geom_va);
		l->SetComputeRootConstantBufferView(5, env_va);
		if (mark_tex) r.Transition(mark_tex, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		l->Dispatch((w + 7u) / 8u, (h + 7u) / 8u, 1);
		r.Transition(out, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
		if (mark_tex)
		{
			r.Transition(mark_tex, D3D12_RESOURCE_STATE_COPY_SOURCE);
			D3D12_TEXTURE_COPY_LOCATION dst = {}, src = {};
			dst.pResource = mark_rb; dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
			dst.PlacedFootprint.Footprint = { DXGI_FORMAT_R32G32B32A32_UINT, 1, 1, 1, 256 };
			src.pResource = mark_tex->Native(); src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX; src.SubresourceIndex = 0;
			r.List()->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
		}
	});
	RCache.OnFrameEnd();
	if (mark) {
		s_pick_written[pick_slot] = Device.dwFrame;
		if (s_mark_state == 1) { s_mark_state = 2; s_mark_frame = Device.dwFrame; }
		if (s_click_state == 1) { s_click_state = 2; s_click_frame = Device.dwFrame; }
	}
	s_ph_srv = s_ph_tex.srv.index;
	s_ph_frame = Device.dwFrame;
	return true;
}

Fvector4 material_constants() { Fvector4 c; c.set(material_active() ? 1.f : 0.f, float(ps_rtx_mat_raster), s_mat_classes[1].f0, s_mat_classes[2].f0); return c; }

static void mat_check_settings()
{
	static int previous = -1;
	static float detail = -1.f;
	static int probe = -1, probe_hud = -1;
	const int effective = ps_rtx_enable && ps_rtx_mat_classes && ps_rtx_mat_detail > 0.f && ps_rtx_mat_raster;
	if (effective != previous || (effective && (detail != ps_rtx_mat_detail || probe != ps_rtx_mat_metal || probe_hud != ps_rtx_mat_metal_hud))) {
		s_sharc_clear = true; s_gip_reset = true; s_refl_hist_reset = true;
		previous = effective; detail = ps_rtx_mat_detail; probe = ps_rtx_mat_metal; probe_hud = ps_rtx_mat_metal_hud;
		Msg("* RTX: material model %s (classes %d, detail %.2f, raster %d); GI/reflection histories reset", effective ? "049" : "032",ps_rtx_mat_classes,ps_rtx_mat_detail,ps_rtx_mat_raster);
	}
}

bool material_active() { return ps_rtx_enable && ps_rtx_mat_classes && ps_rtx_mat_detail > 0.f && ps_rtx_mat_raster && s_mat_screen_frame == Device.dwFrame; }

// RTX: before lighting, while rt_Color still contains albedo/gloss.
bool materials(CRenderTarget* t)
{
	s_mat_screen_frame = 0;
	const bool debug = ps_rtx_debug_view >= 14 && ps_rtx_debug_view <= 18; // 18: the F8 editor's selection outline
	static int last_debug = -1;
	if (debug && last_debug != ps_rtx_debug_view) {
		Msg("* RTX: material debug %d: unknown/HUD black; bare metal silver, painted blue, wood brown, stone grey, glass cyan, liquid dark blue, ground olive, plastic purple, fabric yellow, organic pink, flora green; detail red=rougher/blue=smoother; mode17 recipe metalness (grey = metal, dark red = no recipe)", ps_rtx_debug_view);
		last_debug = ps_rtx_debug_view;
	}
	if (!ps_rtx_enable || !t || s_ph_frame != Device.dwFrame || !ps_rtx_mat_classes || ps_rtx_mat_detail <= 0.f || !ps_rtx_mat_raster) return false;
	if (!create_pipeline(L"rt_mat_screen.hlsl", s_mat_pso, s_mat_failed)) return false;
	CRT* color = t->rt_Color._get();
	if (!color || !color->pTexture) return false;
	dx12::Resource* albedo = color->pTexture->surface_get();
	if (!albedo) return false;
	albedo->Release();
	const u32 w = color->dwWidth, h = color->dwHeight;
	if (s_mat_w != w || s_mat_h != h || (debug && !s_mat_debug.tex)) {
		HW.pDevice->WaitIdle();
		if (s_mat_texture._get()) s_mat_texture->surface_set(nullptr);
		if (!gip_make(s_mat_screen,w,h,DXGI_FORMAT_R8G8B8A8_UNORM) || !gip_make(s_mat_low,(w+1)/2,(h+1)/2,DXGI_FORMAT_R16_FLOAT)) return false;
		if (debug && !gip_make(s_mat_debug,w,h,DXGI_FORMAT_R8G8B8A8_UNORM)) return false;
		if (!s_mat_texture._get()) s_mat_texture = DEV->_CreateTexture("$user$rtx_mat");
		s_mat_texture->surface_set(s_mat_screen.tex);
		s_mat_w=w; s_mat_h=h;
		Msg("* RTX: screen materials %ux%u RG8 + half luma",w,h);
	}
	if (!s_mat_color_view.cpu.ptr && !alloc_view(s_mat_color_view)) return false;
	if (s_mat_color_native != albedo->Native()) {
		HW.pDevice->WaitIdle(); texture_view(albedo->Native(),s_mat_color_view.cpu); s_mat_color_native = albedo->Native();
	}
	const u32 color_srv = s_mat_color_view.index;
	std::vector<Read> reads;
	const auto env = update_env_constants(reads,false);
	if (!env) return false;
	const auto pso=s_mat_pso; const auto root=s_root; auto* heap=HW.pContext->ShaderVisibleHeap();
	const auto pos_gpu=s_pos_gpu; const auto geom_va=s_scene.geom_base_buf->GetGPUVirtualAddress();
	auto* tlas=s_scene.tlas; auto* primary=s_ph_tex.tex;
	auto* low=s_mat_low.tex; auto* out=s_mat_screen.tex; auto* dbg=s_mat_debug.tex;
	const auto table=s_mat_screen.uav_tbl_gpu;
	std::array<float,kConstants> c={}; auto* u=reinterpret_cast<u32*>(c.data());
	u[23]=color_srv; u[24]=s_mat_low.srv.index; u[26]=debug?s_mat_debug.uav.index:0xFFFFFFFFu;
	// RTX: the editor's gloss histogram while a texture is selected for editing
	const u32 hist_slot = Device.dwFrame % 8;
	bool hist = (s_edit_state == 2 || s_edit_state == 3) && s_sel_tex != 0xFFFFFFFFu;
	if (hist) {
		if (!s_hist_tex.tex) gip_make(s_hist_tex, 16, 1, DXGI_FORMAT_R32_UINT);
		if (!s_hist_rb[hist_slot]) s_hist_rb[hist_slot] = create_buffer(256, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST);
		hist = s_hist_tex.tex && s_hist_rb[hist_slot];
	}
	u[27] = hist ? s_hist_tex.uav.index : 0xFFFFFFFFu;
	dx12::Resource* hist_tex = hist ? s_hist_tex.tex : nullptr;
	ID3D12Resource* hist_rb = hist ? s_hist_rb[hist_slot] : nullptr;
	const u32 low_uav=s_mat_low.uav.index, out_uav=s_mat_screen.uav.index;
	const u32 debug_mode = debug ? u32(ps_rtx_debug_view) : 1u;
	RCache.OnFrameEnd();
	HW.pContext->ExecuteNative([=](dx12::Context::NativeRecorder& r) mutable {
		for (const auto& x:reads) r.Transition(x.res,x.state);
		r.Transition(albedo,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
		r.Transition(primary,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
		r.Transition(low,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		if (hist_tex) r.Transition(hist_tex,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		auto* l=r.List(); l->SetDescriptorHeaps(1,&heap); l->SetComputeRootSignature(root); l->SetPipelineState(pso);
		l->SetComputeRootShaderResourceView(1,tlas->GetGPUVirtualAddress()); l->SetComputeRootDescriptorTable(2,table);
		l->SetComputeRootDescriptorTable(3,pos_gpu); l->SetComputeRootShaderResourceView(4,geom_va); l->SetComputeRootConstantBufferView(5,env);
		auto* v=reinterpret_cast<u32*>(c.data()); v[20]=(w+1)/2; v[21]=(h+1)/2; v[22]=0; v[25]=low_uav;
		l->SetComputeRoot32BitConstants(0,kConstants,c.data(),0); l->Dispatch((v[20]+7)/8,(v[21]+7)/8,1);
		r.Transition(low,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
		if (hist_tex) { // the histogram cleared by the first pass before the second counts into it
			D3D12_RESOURCE_BARRIER ub = {}; ub.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV; ub.UAV.pResource = hist_tex->Native();
			l->ResourceBarrier(1, &ub);
		}
		r.Transition(out,D3D12_RESOURCE_STATE_UNORDERED_ACCESS); if (debug) r.Transition(dbg,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		v[20]=w; v[21]=h; v[22]=debug_mode; v[25]=out_uav;
		l->SetComputeRoot32BitConstants(0,kConstants,c.data(),0); l->Dispatch((w+7)/8,(h+7)/8,1);
		r.Transition(out,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
		if (debug) r.Transition(dbg,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
		if (hist_tex) {
			r.Transition(hist_tex,D3D12_RESOURCE_STATE_COPY_SOURCE);
			D3D12_TEXTURE_COPY_LOCATION dst = {}, src = {};
			dst.pResource = hist_rb; dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
			dst.PlacedFootprint.Footprint = { DXGI_FORMAT_R32_UINT, 16, 1, 1, 256 };
			src.pResource = hist_tex->Native(); src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX; src.SubresourceIndex = 0;
			l->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
		}
	});
	RCache.OnFrameEnd();
	if (hist) s_hist_written[hist_slot] = Device.dwFrame;
	s_mat_screen_srv=s_mat_screen.srv.index; s_mat_debug_srv=debug?s_mat_debug.srv.index:0xFFFFFFFFu;
	s_mat_screen_frame=Device.dwFrame;
	// RTX: the editor's 2D view, through the same material functions (same env constants as this frame)
	if (s_preview_mode >= 0 && (s_edit_state == 2 || s_edit_state == 3) && s_edit_tex != 0xFFFFFFFFu &&
	    create_pipeline(L"rt_mat_preview.hlsl", s_preview_pso, s_preview_failed)) {
		const u32 P = 512;
		bool ok = s_preview.tex != nullptr;
		if (!ok) {
			ok = gip_make(s_preview, P, P, DXGI_FORMAT_R8G8B8A8_UNORM);
			if (ok) {
				if (!s_preview_texture._get()) s_preview_texture = DEV->_CreateTexture("$user$rtx_mat_preview");
				s_preview_texture->surface_set(s_preview.tex);
			}
		}
		if (ok) {
			const auto ti = s_mat_texinfo.find(s_edit_tex);
			std::array<float,kConstants> pc={}; auto* pu=reinterpret_cast<u32*>(pc.data());
			pu[0]=P; pu[1]=s_edit_tex; pu[2]=ti!=s_mat_texinfo.end()?ti->second.bump:0xFFFFFFFFu; pu[3]=s_edit_flags;
			pu[4]=ti!=s_mat_texinfo.end()?ti->second.xmtl:0xFFFFFFFFu; pu[5]=u32(s_preview_mode); pu[6]=s_preview.uav.index; pu[7]=s_edit_kind==2?1u:0u;
			auto* pv=s_preview.tex; const auto ppso=s_preview_pso;
			RCache.OnFrameEnd();
			HW.pContext->ExecuteNative([=](dx12::Context::NativeRecorder& r) {
				r.Transition(pv,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
				auto* l=r.List(); l->SetDescriptorHeaps(1,&heap); l->SetComputeRootSignature(root); l->SetPipelineState(ppso);
				l->SetComputeRootShaderResourceView(1,tlas->GetGPUVirtualAddress()); l->SetComputeRootDescriptorTable(2,table);
				l->SetComputeRootDescriptorTable(3,pos_gpu); l->SetComputeRootShaderResourceView(4,geom_va); l->SetComputeRootConstantBufferView(5,env);
				l->SetComputeRoot32BitConstants(0,kConstants,pc.data(),0); l->Dispatch((P+7)/8,(P+7)/8,1);
				r.Transition(pv,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
			});
			RCache.OnFrameEnd();
		}
	}
	return true;
}

bool rr_get_guides(ID3DResource*& diffuse, ID3DResource*& specular, ID3DResource*& normals)
{
	diffuse = specular = normals = nullptr;
	if (!s_rr_valid)
		return false;
	diffuse = s_rr_diff.tex; specular = s_rr_spec.tex; normals = s_rr_nrm.tex;
	return true;
}

static void lights_surface_pass();

// RTX: called by CRender::render_lights before the shadow maps of its shadowed lights are drawn. Notes which of
// them are ray traced (all of them, but when rt_lights is off or the scene is not ready) so that their shadow maps are
// not drawn (light_skip_smap); the shadow pass itself runs per light right before its accumulation (light_trace)
void light_shadows(xr_vector<light*>& shadowed, const xr_vector<light*>& unshadowed_point, const xr_vector<light*>& unshadowed_spot)
{
	if (s_lstat_frame != Device.dwFrame)
	{
		s_lstat_frame = Device.dwFrame;
		s_lstat_last = s_lstat_cur;
		s_ldump_last.swap(s_ldump_cur);
		s_lstat_cur = {};
		s_ldump_cur.clear();
		// the history textures swap each frame; the camera of the frame before and whether any history is still good
		s_lh_idx ^= 1u;
		s_lh_prev_vp = s_lh_cur_vp;
		s_lh_prev_pos = s_lh_cur_pos;
		s_lh_prev_dir = s_lh_cur_dir;
		s_lh_cur_vp = Device.mFullTransform;
		s_lh_cur_pos = Device.vCameraPosition;
		s_lh_cur_dir = Device.vCameraDirection;
		s_lh_reset_all = s_lh_force_reset || Device.dwPrecacheFrame != 0 || Device.dwFrame - s_lh_roll_frame > 3 ||
		                 s_lh_cur_pos.distance_to(s_lh_prev_pos) > 5.f || s_lh_cur_dir.dotproduct(s_lh_prev_dir) < 0.7f;
		if (s_lh_reset_all)
			s_lstat_hist_resets_total++;
		s_lh_force_reset = false;
		s_lh_roll_frame = Device.dwFrame;
	}
	s_light_groups.clear();
	s_light_call.clear();
	s_light_call_frame = Device.dwFrame;
	s_light_mask_owner = nullptr;
	s_light_mask_key = nullptr;
	s_lsurf_call_rect[0] = s_lsurf_call_rect[1] = INT_MAX;
	s_lsurf_call_rect[2] = s_lsurf_call_rect[3] = -1;
	s_lstat_cur.calls++;
	s_lstat_cur.unshadowed_point += u32(unshadowed_point.size());
	s_lstat_cur.unshadowed_spot += u32(unshadowed_spot.size());
	const bool want_unshadowed = ps_rtx_lights_unshadowed != 0 && ps_rtx_lights_unshadowed_max > 0 &&
	                             (!unshadowed_point.empty() || !unshadowed_spot.empty());
	if (shadowed.empty() && !want_unshadowed)
		return;

	// a volumetric light (light shafts) still reads its shadow map: that one stays drawn
	const bool vol_on = ps_r2_ls_flags.test(R2FLAG_VOLUMETRIC_LIGHTS) && RImplementation.o.advancedpp;
	bool ok = ps_rtx_enable && ps_rtx_lights && s_scene.ready && s_scene.tlas && !Device.m_SecondViewport.IsSVPFrame() &&
	          check_device() && create_pipeline(L"rt_light_shadow.hlsl", s_lights_pso, s_lights_failed);
	CRenderTarget* t = RImplementation.Target;
	CRT* position = ok && t ? t->rt_Position._get() : nullptr;
	dx12::Resource* pos_res = position && position->pTexture ? position->pTexture->surface_get() : nullptr;
	if (pos_res)
		pos_res->Release(); // surface_get adds a reference; the render target keeps the texture
	if (ok && (!pos_res || !ensure_position_srv(pos_res) || !ensure_lights_mask(position->dwWidth, position->dwHeight) ||
	           !ensure_lights_buf()))
		ok = false;
	if (ok && s_lframe.frame != Device.dwFrame)
	{
		// what every pass of the frame shares: the scene's views and the env constants, taken once
		update_frame_scene();
		s_lframe.frame = Device.dwFrame;
		s_lframe.pos = pos_res;
		scene_reads(s_lframe.reads, false);
		s_lframe.env_cb = update_env_constants(s_lframe.reads, false);
		s_lframe.geoms = s_scene.geom_base_buf ? s_scene.geom_base_buf->GetGPUVirtualAddress() : 0;
		s_lframe.reads_done = false;
	}

	static std::vector<light*> keys;
	keys.clear();
	for (light* L : shadowed)
	{
		if (light_covered_by_restir(L))
			continue;
		light* key = (L->flags.type == IRender_Light::OMNIPART && L->m_parent) ? L->m_parent : L; // the point light behind an omnipart face
		auto it = std::find(keys.begin(), keys.end(), key);
		const bool vol = vol_on && L->flags.bVolumetric;
		u32 gidx = 0;
		if (it == keys.end())
		{
			gidx = u32(keys.size());
			keys.push_back(key);
			LightDump d;
			d.type = L->flags.type;
			d.range = L->range;
			d.cone = rad2deg(L->cone);
			d.dist = Device.vCameraPosition.distance_to(L->position);
			d.hud = L->get_hud_mode();
			d.vol = vol;
			d.faces = 1;
			if (s_ldump_cur.size() < 40)
				s_ldump_cur.push_back(d);
			s_lstat_cur.shadowed++;

			if (ok)
			{
				LightGroup g = {};
				g.key = key;
				g.slot = -1;
				g.x0 = g.y0 = INT_MAX;
				g.x1 = g.y1 = -1;
				LightInfo& li = g.info;
				li.pos[0] = L->position.x;
				li.pos[1] = L->position.y;
				li.pos[2] = L->position.z;
				li.range = L->range;
				if (L->flags.type == IRender_Light::SPOT)
				{
					Fvector dir = L->direction;
					dir.normalize_safe();
					li.dir[0] = dir.x;
					li.dir[1] = dir.y;
					li.dir[2] = dir.z;
					const float half = L->cone * 0.5f + 0.05f;
					li.cos_half = half < 1.4f ? cosf(half) : -1.f;
					li.radius = _min(ps_rtx_light_radius * 0.5f, 0.35f);
				}
				else
				{
					// All 6 faces of a point light share one whole-sphere pass and one history slot so faces never show seams
					li.dir[0] = 0.f;
					li.dir[1] = 0.f;
					li.dir[2] = 1.f;
					li.cos_half = -1.f;
					li.radius = _min(ps_rtx_light_radius * 0.7f, 0.35f);
				}
				li.exclude = _max(ps_rtx_light_exclude, 0.f);
				// RTX: the player's flashlight sits on the body, beside/behind the camera: a door jamb or wall at the
				// shoulder cast a wedge of shadow over the lit scene. The raster shadow map's near plane hides such
				// occluders; skip hits this close to the player's light as well.
				if (L->sss_is_playerlight || L->get_hud_mode())
				{
					li.exclude = _max(li.exclude, ps_rtx_light_exclude_player);
					// RTX: GAMMA's torch hangs on the body beside the camera, so a corridor wall next to the player cast
					// a wedge of shadow over the lit scene (the raster shadow map does the same). The shadows of the
					// player's own light are cast from a point moved toward the eye, like a torch held at the head.
					const float k = _min(_max(ps_rtx_light_player_eye, 0.f), 1.f);
					li.pos[0] = L->position.x + (Device.vCameraPosition.x - L->position.x) * k;
					li.pos[1] = L->position.y + (Device.vCameraPosition.y - L->position.y) * k;
					li.pos[2] = L->position.z + (Device.vCameraPosition.z - L->position.z) * k;
				}
				s_light_groups.push_back(g);
			}
		}
		else
		{
			gidx = u32(it - keys.begin());
			if (s_ldump_cur.size() && gidx < s_ldump_cur.size())
				s_ldump_cur[gidx].faces++;
		}
		if (!ok)
			continue;

		// Compute the screen rectangle of this face (spot or one omnipart pyramid) to bound both primary rays and the group's union rect
		LightInfo face_li = s_light_groups[gidx].info;
		if (L->flags.type == IRender_Light::OMNIPART)
		{
			Fvector dir = L->direction;
			dir.normalize_safe();
			face_li.dir[0] = dir.x;
			face_li.dir[1] = dir.y;
			face_li.dir[2] = dir.z;
			face_li.cos_half = cosf(atanf(1.4142f) + 0.05f);
		}
		int fx0 = 0, fy0 = 0, fx1 = -1, fy1 = -1;
		const bool rect_ok = light_screen_rect(face_li, s_lights_w, s_lights_h, fx0, fy0, fx1, fy1);
		if (rect_ok)
		{
			LightGroup& g = s_light_groups[gidx];
			g.x0 = _min(g.x0, fx0);
			g.y0 = _min(g.y0, fy0);
			g.x1 = _max(g.x1, fx1);
			g.y1 = _max(g.y1, fy1);
			g.rect_ok = true;
			s_lsurf_call_rect[0] = _min(s_lsurf_call_rect[0], fx0);
			s_lsurf_call_rect[1] = _min(s_lsurf_call_rect[1], fy0);
			s_lsurf_call_rect[2] = _max(s_lsurf_call_rect[2], fx1);
			s_lsurf_call_rect[3] = _max(s_lsurf_call_rect[3], fy1);
		}

		LightRef r = {};
		r.L = L;
		r.group = gidx;
		r.skip_smap = !vol || fog_light_replaced(L);
		r.rect_ok = rect_ok;
		s_light_call.push_back(r);
		if (!r.skip_smap)
			s_lstat_cur.vol_kept++;
		else
			s_lstat_cur.maps_skipped++;
	}
	// RTX: unshadowed point and spot lights (bShadow=false): pick the N brightest by screen area * luma
	if (ok && want_unshadowed)
	{
		struct UnshCand
		{
			light* L;
			LightInfo li;
			int x0, y0, x1, y1;
			float score;
		};
		static std::vector<UnshCand> cands;
		cands.clear();
		auto add_unshadowed = [&](const xr_vector<light*>& list) {
			for (light* L : list)
			{
				if (!L || L->get_hud_mode() || L->sss_is_playerlight || light_covered_by_restir(L))
					continue;
				LightInfo li = {};
				li.pos[0] = L->position.x;
				li.pos[1] = L->position.y;
				li.pos[2] = L->position.z;
				li.range = L->range;
				if (L->flags.type == IRender_Light::SPOT)
				{
					Fvector dir = L->direction;
					dir.normalize_safe();
					li.dir[0] = dir.x;
					li.dir[1] = dir.y;
					li.dir[2] = dir.z;
					const float half = L->cone * 0.5f + 0.05f;
					li.cos_half = half < 1.4f ? cosf(half) : -1.f;
					li.radius = _min(ps_rtx_light_radius * 0.5f, 0.35f);
				}
				else
				{
					li.dir[0] = 0.f;
					li.dir[1] = 0.f;
					li.dir[2] = 1.f;
					li.cos_half = -1.f;
					li.radius = _min(ps_rtx_light_radius * 0.7f, 0.35f);
				}
				li.exclude = _max(ps_rtx_light_exclude, 0.f);
				int fx0 = 0, fy0 = 0, fx1 = -1, fy1 = -1;
				if (!light_screen_rect(li, s_lights_w, s_lights_h, fx0, fy0, fx1, fy1))
					continue;
				const float area = float(fx1 - fx0 + 1) * float(fy1 - fy0 + 1) / (float(s_lights_w) * float(s_lights_h));
				const float luma = _max(0.2126f * fabsf(L->color.r) + 0.7152f * fabsf(L->color.g) + 0.0722f * fabsf(L->color.b), 0.01f);
				cands.push_back({ L, li, fx0, fy0, fx1, fy1, area * luma });
			}
		};
		add_unshadowed(unshadowed_point);
		add_unshadowed(unshadowed_spot);
		std::sort(cands.begin(), cands.end(), [](const UnshCand& a, const UnshCand& b) { return a.score > b.score; });
		const size_t limit = _min(cands.size(), size_t(ps_rtx_lights_unshadowed_max));
		for (size_t ci = 0; ci < limit; ++ci)
		{
			const UnshCand& c = cands[ci];
			const u32 gidx = u32(s_light_groups.size());
			LightGroup g = {};
			g.key = c.L;
			g.slot = -1;
			g.x0 = c.x0;
			g.y0 = c.y0;
			g.x1 = c.x1;
			g.y1 = c.y1;
			g.rect_ok = true;
			g.info = c.li;
			s_light_groups.push_back(g);
			s_lsurf_call_rect[0] = _min(s_lsurf_call_rect[0], c.x0);
			s_lsurf_call_rect[1] = _min(s_lsurf_call_rect[1], c.y0);
			s_lsurf_call_rect[2] = _max(s_lsurf_call_rect[2], c.x1);
			s_lsurf_call_rect[3] = _max(s_lsurf_call_rect[3], c.y1);
			LightRef r = {};
			r.L = c.L;
			r.group = gidx;
			r.skip_smap = true;
			r.rect_ok = true;
			s_light_call.push_back(r);
			s_lstat_cur.unshadowed_traced++;
		}
	}
	// Soft shadows: a history slot per light group (one per whole point light or spot), the player's own first; the rest stay hard
	const int hist_n = _min(_max(ps_rtx_lights_hist, 0), int(kMaxHistSlots));
	if (ok && ps_rtx_lights_soft && hist_n > 0 && !s_light_groups.empty() &&
	    create_pipeline(L"rt_light_temporal.hlsl", s_ltemp_pso, s_ltemp_failed) &&
	    create_pipeline(L"rt_light_spatial.hlsl", s_lspat_pso, s_lspat_failed) &&
	    ensure_lights_soft(s_lights_w, s_lights_h, hist_rows(hist_n)))
	{
		static std::vector<std::pair<float, u32>> order;
		order.clear();
		for (u32 i = 0; i < s_light_groups.size(); ++i)
		{
			const LightGroup& g = s_light_groups[i];
			if (!g.rect_ok)
				continue;
			const float area = float(g.x1 - g.x0 + 1) * float(g.y1 - g.y0 + 1) / (float(s_lights_w) * float(s_lights_h));
			const float dist = Device.vCameraPosition.distance_to(g.key->position);
			float score = area * g.info.range * g.info.range / (1.f + dist * dist);
			for (const HistSlot& hs : s_hist_slots)
				if (hs.owner == g.key)
					score *= 2.5f; // a light that has a slot keeps it unless another one clearly matters more
			if (g.key->get_hud_mode() || dist < 1.f)
				score = 1e9f; // the player's own light first
			order.push_back({ score, i });
		}
		std::sort(order.begin(), order.end(), [](const std::pair<float, u32>& a, const std::pair<float, u32>& b) { return a.first > b.first; });
		for (const auto& o : order)
		{
			LightGroup& g = s_light_groups[o.second];
			int slot = -1;
			for (int k = 0; k < hist_n; ++k)
				if (s_hist_slots[k].owner == g.key)
				{
					slot = k;
					break;
				}
			bool fresh = false;
			if (slot < 0)
			{
				// a slot not used this frame: an empty one, else the one unused longest
				for (int k = 0; k < hist_n; ++k)
				{
					if (s_hist_slots[k].frame == Device.dwFrame && s_hist_slots[k].owner)
						continue;
					if (slot < 0 || (!s_hist_slots[k].owner && s_hist_slots[slot].owner) ||
					    (s_hist_slots[k].owner && s_hist_slots[slot].owner && s_hist_slots[k].frame < s_hist_slots[slot].frame))
						slot = k;
				}
				if (slot < 0)
					continue; // all slots are used by lights that matter more
				s_hist_slots[slot].owner = g.key;
				fresh = true;
				s_lstat_cur.hist_changes++;
				s_lstat_hist_changes_total++;
			}
			HistSlot& hs = s_hist_slots[slot];
			g.slot = slot;
			if (hs.frame == Device.dwFrame && !fresh)
			{
				// Second call in the same frame (e.g. LP_pending): keep the same moving state without resetting
				g.reset = false;
				g.moving = hs.moving;
			}
			else
			{
				g.reset = fresh || Device.dwFrame - hs.frame > 1;
				g.moving = fresh;
				if (!fresh)
				{
					const float dp = fabsf(hs.pos[0] - g.info.pos[0]) + fabsf(hs.pos[1] - g.info.pos[1]) + fabsf(hs.pos[2] - g.info.pos[2]);
					const float dd = hs.dir[0] * g.info.dir[0] + hs.dir[1] * g.info.dir[1] + hs.dir[2] * g.info.dir[2];
					g.moving = dp > 0.01f || dd < 0.9998f;
				}
				hs.moving = g.moving;
				memcpy(hs.pos, g.info.pos, sizeof(hs.pos));
				memcpy(hs.dir, g.info.dir, sizeof(hs.dir));
				hs.frame = Device.dwFrame;
			}
			s_lstat_cur.soft++;
		}
	}
	s_lsurf_ready = false;
	if (ok && !s_light_call.empty())
		lights_surface_pass();
}

// One compute pass of the lights over a screen rectangle on the shared root signature: uav is its u0 table, trans the resources
// it touches with their states, consts48 the 48 root constants. The scene's views change state once a frame at most: the
// first pass of a frame takes them
static void lights_dispatch(ID3D12PipelineState* pso, D3D12_GPU_DESCRIPTOR_HANDLE uav, std::vector<Read> trans,
                            const float* consts48, int x0, int y0, int x1, int y1)
{
	std::array<float, kConstants> consts;
	memcpy(consts.data(), consts48, sizeof(float) * kConstants);
	dx12::Resource* pos = s_lframe.pos;
	ID3D12Resource* tlas = s_scene.tlas;
	ID3D12RootSignature* root = s_root;
	ID3D12DescriptorHeap* heap = HW.pContext->ShaderVisibleHeap();
	const D3D12_GPU_DESCRIPTOR_HANDLE pos_srv = s_pos_gpu;
	const D3D12_GPU_VIRTUAL_ADDRESS env_cb = s_lframe.env_cb, geoms = s_lframe.geoms;
	if (!s_lframe.reads_done)
	{
		trans.insert(trans.end(), s_lframe.reads.begin(), s_lframe.reads.end());
		s_lframe.reads_done = true;
	}
	const u32 gx = u32(x1 - x0) / 8 + 1, gy = u32(y1 - y0) / 8 + 1;

	RCache.OnFrameEnd();
	HW.pContext->ExecuteNative([=](dx12::Context::NativeRecorder& r) {
		r.Transition(pos, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
		for (const Read& rd : trans)
			r.Transition(rd.res, rd.state);
		ID3D12GraphicsCommandList* l = r.List();
		l->SetDescriptorHeaps(1, &heap);
		l->SetComputeRootSignature(root);
		l->SetPipelineState(pso);
		l->SetComputeRoot32BitConstants(0, kConstants, consts.data(), 0);
		l->SetComputeRootShaderResourceView(1, tlas->GetGPUVirtualAddress());
		l->SetComputeRootDescriptorTable(2, uav);
		l->SetComputeRootDescriptorTable(3, pos_srv);
		l->SetComputeRootShaderResourceView(4, geoms);
		if (env_cb)
			l->SetComputeRootConstantBufferView(5, env_cb);
		l->Dispatch(gx, gy, 1);
	});
	RCache.OnFrameEnd();
}

// The primary rays of the call's lights, once over the union of their rectangles: every pass then starts its shadow ray from
// the same surface point instead of tracing the camera ray itself
static void lights_surface_pass()
{
	int x0 = s_lsurf_call_rect[0], y0 = s_lsurf_call_rect[1], x1 = s_lsurf_call_rect[2], y1 = s_lsurf_call_rect[3];
	s_lsurf_ready = false;
	if (x1 < 0 || !create_pipeline(L"rt_light_surface.hlsl", s_lsurf_pso, s_lsurf_failed))
		return;
	// the second call of a frame (lights with occlusion queries) usually finds its pixels done by the first
	if (s_lsurf_frame == Device.dwFrame && x0 >= s_lsurf_rect[0] && y0 >= s_lsurf_rect[1] && x1 <= s_lsurf_rect[2] && y1 <= s_lsurf_rect[3])
	{
		s_lsurf_ready = true;
		return;
	}
	if (s_lsurf_frame == Device.dwFrame)
	{
		x0 = _min(x0, s_lsurf_rect[0]);
		y0 = _min(y0, s_lsurf_rect[1]);
		x1 = _max(x1, s_lsurf_rect[2]);
		y1 = _max(y1, s_lsurf_rect[3]);
	}
	s_lsurf_frame = Device.dwFrame;
	s_lsurf_rect[0] = x0;
	s_lsurf_rect[1] = y0;
	s_lsurf_rect[2] = x1;
	s_lsurf_rect[3] = y1;
	float c[kConstants] = {};
	common_constants(c, s_lights_w, s_lights_h, 0);
	u32* cu = reinterpret_cast<u32*>(c);
	cu[46] = u32(x0) | (u32(y0) << 16);
	cu[47] = u32(x1) | (u32(y1) << 16);
	lights_dispatch(s_lsurf_pso, s_lsurf_gpu, { { s_lsurf, D3D12_RESOURCE_STATE_UNORDERED_ACCESS } }, c, x0, y0, x1, y1);
	s_lstat_cur.pixels_surface += u64(x1 - x0 + 1) * u64(y1 - y0 + 1);
	s_lsurf_ready = true;
}

// Runs the shadow pass of a shadowed light over its group's screen rectangle into the shared mask, right before its
// accumulation draw. All visible faces of one point light share a group (and its history slot), so consecutive faces
// reuse the mask with zero extra dispatches and never show seams across face boundaries. False: uses its shadow map
bool light_trace(light* L)
{
	const LightRef* ref = find_light_ref(L);
	if (!ref)
	{
		s_light_mask_owner = nullptr;
		return false;
	}
	LightGroup& g = s_light_groups[ref->group];
	s_light_mask_owner = L;
	s_light_mask_frame = Device.dwFrame;
	if (!ref->rect_ok || !g.rect_ok || !s_lsurf_ready)
		return true; // outside the screen: nothing to shade, the mask is not read
	if (s_light_mask_key == g.key)
		return true; // the shared mask already holds this whole point light from an earlier face in the same call
	s_light_mask_key = g.key;

	const int x0 = g.x0, y0 = g.y0, x1 = g.x1, y1 = g.y1;
	const u32 w = s_lights_w, h = s_lights_h;
	const bool soft = g.slot >= 0 && s_lraw && s_lhist[0];
	float c[kConstants] = {};
	common_constants(c, w, h, s_lights_frame_idx++);
	const D3D12_RESOURCE_STATES srv_state = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
	const u32 cur = s_lh_idx & 1u, prv = cur ^ 1u;

	if (!soft || !g.traced_in_call)
	{
		const u32 entry = s_lights_buf_idx++ % kLightBufEntries;
		s_lights_buf_ptr[entry] = g.info;
		u32* cu = reinterpret_cast<u32*>(c);
		cu[27] = s_lsurf_srv.index;
		cu[28] = s_lights_buf_srv.index;
		cu[29] = entry;
		c[30] = ps_rtx_sun_bias.x; // offset along the normal: x + depth * y
		c[31] = ps_rtx_sun_bias.y;
		const Fmatrix& v = Device.mView;
		// RTX: w: the HUD clip scale (x, y) for the HUD pixels' own positions; kMaskHud in g_mask for their self-shadows
		const float view[12] = { v._11, v._12, v._13, hud_clip_scale_x(), v._21, v._22, v._23, hud_clip_scale_y(), v._31, v._32, v._33, 0 };
		memcpy(c + 32, view, sizeof(view));
		cu[23] |= hud_shadow_mask();
		cu[44] = soft ? s_lraw_uav.index : 0;
		cu[45] = soft ? u32(g.slot) : 0xFFFFFFFFu;
		cu[46] = u32(x0) | (u32(y0) << 16);
		cu[47] = u32(x1) | (u32(y1) << 16);
		lights_dispatch(s_lights_pso, s_lights_gpu,
		                { { s_lsurf, srv_state }, { soft ? s_lraw : s_lights_mask, D3D12_RESOURCE_STATE_UNORDERED_ACCESS },
		                  { s_lights_mask, D3D12_RESOURCE_STATE_UNORDERED_ACCESS } },
		                c, x0, y0, x1, y1);
		s_lstat_cur.passes++;
		s_lstat_cur.pixels += u64(x1 - x0 + 1) * u64(y1 - y0 + 1);
		if (!soft)
			return true;

		// temporal accumulation in the group's history slot
		using namespace DirectX;
		CRT* mv = RImplementation.Target->rt_ssfx_motion_vectors._get();
		dx12::Resource* mv_cand = mv && mv->pTexture ? mv->pTexture->surface_get() : nullptr;
		if (mv_cand)
			mv_cand->Release(); // surface_get adds a reference; the render target keeps the texture
		const bool has_mv = mv_cand && RImplementation.o.ssfx_motionvectors && ensure_mv_srv(mv_cand);
		const XMMATRIX inv_vp = XMLoadFloat4x4(reinterpret_cast<const XMFLOAT4X4*>(c));
		const XMVECTOR cam = XMVectorSet(Device.vCameraPosition.x, Device.vCameraPosition.y, Device.vCameraPosition.z, 0.f);
		const XMVECTOR cdir = XMVectorSet(Device.vCameraDirection.x, Device.vCameraDirection.y, Device.vCameraDirection.z, 0.f);
		auto ray_z1 = [&](float ndc_x, float ndc_y) {
			XMVECTOR p = XMVector4Transform(XMVectorSet(ndc_x, ndc_y, 1.f, 1.f), inv_vp);
			p = XMVectorScale(p, 1.f / XMVectorGetW(p));
			const XMVECTOR d = XMVector3Normalize(XMVectorSubtract(p, cam));
			float cv = XMVectorGetX(XMVector3Dot(d, cdir));
			if (fabsf(cv) < 1e-4f)
				cv = cv >= 0.f ? 1e-4f : -1e-4f;
			return XMVectorScale(d, 1.f / cv);
		};
		const XMVECTOR tl = ray_z1(-1.f, 1.f);
		const XMVECTOR dx = XMVectorSubtract(ray_z1(1.f, 1.f), tl);
		const XMVECTOR dy = XMVectorSubtract(ray_z1(-1.f, -1.f), tl);

		float t[kConstants] = {};
		u32* tu = reinterpret_cast<u32*>(t);
		memcpy(t, &s_lh_prev_vp, sizeof(Fmatrix));
		t[16] = Device.vCameraPosition.x;
		t[17] = Device.vCameraPosition.y;
		t[18] = Device.vCameraPosition.z;
		t[19] = c[19];
		tu[20] = w;
		tu[21] = h;
		tu[22] = (g.reset || s_lh_reset_all) ? 1u : 0u;
		tu[23] = has_mv ? 1u : 0u;
		XMStoreFloat3(reinterpret_cast<XMFLOAT3*>(t + 24), tl);
		tu[27] = s_lraw_srv.index;
		XMStoreFloat3(reinterpret_cast<XMFLOAT3*>(t + 28), dx);
		tu[31] = s_lhist_srv[prv].index;
		XMStoreFloat3(reinterpret_cast<XMFLOAT3*>(t + 32), dy);
		tu[35] = has_mv ? s_mv_srv.index : 0u;
		t[36] = s_lh_prev_pos.x;
		t[37] = s_lh_prev_pos.y;
		t[38] = s_lh_prev_pos.z;
		tu[39] = Device.dwFrame;
		t[40] = s_lh_prev_dir.x;
		t[41] = s_lh_prev_dir.y;
		t[42] = s_lh_prev_dir.z;
		t[43] = g.moving ? 3.f : 14.f; // a moving light (the flashlight with the camera) must not leave trails
		tu[44] = cu[46];
		tu[45] = cu[47];
		tu[46] = u32(g.slot);
		std::vector<Read> tt = { { s_lraw, srv_state }, { s_lhist[prv], srv_state }, { s_lhist[cur], D3D12_RESOURCE_STATE_UNORDERED_ACCESS } };
		if (has_mv)
			tt.push_back({ mv_cand, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE });
		lights_dispatch(s_ltemp_pso, s_lhist_uav_gpu[cur], tt, t, x0, y0, x1, y1);
		g.traced_in_call = true;
	}

	float sp[kConstants] = {};
	u32* su = reinterpret_cast<u32*>(sp);
	su[0] = w;
	su[1] = h;
	su[2] = s_lhist_srv[cur].index;
	su[3] = u32(g.slot);
	sp[4] = Device.mProject._22;
	sp[5] = c[19];
	su[6] = Device.dwFrame;
	su[8] = u32(x0) | (u32(y0) << 16);
	su[9] = u32(x1) | (u32(y1) << 16);
	lights_dispatch(s_lspat_pso, s_lights_gpu, { { s_lhist[cur], srv_state }, { s_lights_mask, D3D12_RESOURCE_STATE_UNORDERED_ACCESS } }, sp,
	                x0, y0, x1, y1);
	return true;
}

// Does this shadowed light have a ray traced mask, so that its shadow map is not drawn
bool light_skip_smap(light* L)
{
	const LightRef* r = find_light_ref(L);
	return r && r->skip_smap;
}

// The shared mask holds this light's shadow now (light_trace ran for it just before)
bool light_mask(light* L)
{
	return s_light_mask_owner == L && s_light_mask_frame == Device.dwFrame;
}

// accum_base.ps (the spot and omnipart passes of the shadowed lights, USE_SHADOW): every "shadow( PS )" becomes
// "rtx_light_shadow( PS, pos2d.xy )", which reads s_rtx_light when the constant rtx_light.x is 1 and is shadow( PS )
// otherwise. Always applied on DX12, so toggling rt_lights needs no shader rebuild
bool patch_light_shader(LPCSTR file, LPCSTR data, u32 size, xr_string& patched)
{
	LPCSTR base = file;
	for (LPCSTR p = file; *p; ++p)
		if (*p == '\\' || *p == '/')
			base = p + 1;
	if (!stricmp(base, "accum_omni_unshadowed.ps"))
	{
		const xr_string text(data, size);
		if (text.find("s_rtx_light") != xr_string::npos)
			return false;
		const size_t pl = text.find("plight_local");
		const size_t semi = (pl != xr_string::npos) ? text.find(';', pl) : xr_string::npos;
		if (semi == xr_string::npos)
		{
			Msg("! RTX: %s has no plight_local(...) call: unshadowed point shadows skipped", base);
			return false;
		}
		// Extract the variable assigned from plight_local (default "light")
		xr_string lvar = "light";
		const size_t nl = text.rfind('\n', pl);
		const size_t line_start = (nl == xr_string::npos) ? 0 : nl + 1;
		const size_t eq = text.find('=', line_start);
		if (eq != xr_string::npos && eq < pl)
		{
			size_t e = eq;
			while (e > line_start && (text[e - 1] == ' ' || text[e - 1] == '\t')) --e;
			size_t b = e;
			while (b > line_start && (isalnum(u8(text[b - 1])) || text[b - 1] == '_')) --b;
			if (b < e) lvar = text.substr(b, e - b);
		}
		// Extract SV_Position parameter name (default "pos2d")
		xr_string svpos = "pos2d";
		const size_t sv = text.find("SV_Position");
		if (sv != xr_string::npos)
		{
			size_t c = sv;
			while (c > 0 && text[c] != ':') --c;
			if (text[c] == ':')
			{
				size_t e = c;
				while (e > 0 && (text[e - 1] == ' ' || text[e - 1] == '\t')) --e;
				size_t b = e;
				while (b > 0 && (isalnum(u8(text[b - 1])) || text[b - 1] == '_')) --b;
				if (b < e) svpos = text.substr(b, e - b);
			}
		}
		xr_string body = text;
		const xr_string inj = xr_string("\n\tif (rtx_light.x > 0.5f) { float _rtx_s = s_rtx_light.Load(int3(int2(") + svpos +
		                      ".xy), 0)); if (_rtx_s <= 0.0f) return (float4)0; " + lvar + " *= _rtx_s; }\n";
		body.insert(semi + 1, inj);
		xr_string out = "Texture2D<float> s_rtx_light;\n"
		                "uniform float4 rtx_light; // x: 1 the ray traced mask replaces this unshadowed point light's visibility (r4_rtx)\n"
		                "#line 1\n";
		out += body;
		patched.swap(out);
		Msg("* RTX: %s: unshadowed point shadows read through s_rtx_light (var=%s, pos=%s)", base, lvar.c_str(), svpos.c_str());
		return true;
	}
	if (stricmp(base, "accum_base.ps"))
		return false;
	const xr_string text(data, size);
	if (text.find("rtx_light_shadow") != xr_string::npos)
		return false;

	xr_string body;
	const u32 count = replace_shadow_calls(text, "rtx_light_shadow( PS, pos2d.xy )", body);
	if (!count)
	{
		Msg("! RTX: %s has no shadow( PS ) call: the ray traced light shadows don't reach this pass", base);
		return false;
	}
	// RTX: unshadowed spot shaders (accum_spot_unshadowed.ps) #include accum_base.ps without USE_SHADOW;
	// add an #else branch inside #ifdef USE_SHADOW so they still read the RT mask when rtx_light.x is 1.
	bool unsh_spot_ok = false;
	const size_t rtx_pos = body.find("rtx_light_shadow");
	if (rtx_pos != xr_string::npos)
	{
		size_t if_pos = body.rfind("#ifdef", rtx_pos);
		while (if_pos != xr_string::npos)
		{
			size_t k = if_pos + 6;
			while (k < body.size() && (body[k] == ' ' || body[k] == '\t')) ++k;
			if (body.compare(k, 10, "USE_SHADOW") == 0)
				break;
			if (if_pos == 0) { if_pos = xr_string::npos; break; }
			if_pos = body.rfind("#ifdef", if_pos - 1);
		}
		if (if_pos != xr_string::npos)
		{
			const size_t eol = body.find('\n', if_pos);
			int depth = 1;
			bool has_else = false;
			size_t scan = (eol == xr_string::npos) ? body.size() : eol + 1;
			size_t endif_pos = xr_string::npos;
			while (scan < body.size())
			{
				size_t nl = body.find('\n', scan);
				if (nl == xr_string::npos) nl = body.size();
				size_t t = scan;
				while (t < nl && (body[t] == ' ' || body[t] == '\t')) ++t;
				if (t < nl && body[t] == '#')
				{
					++t;
					while (t < nl && (body[t] == ' ' || body[t] == '\t')) ++t;
					if (body.compare(t, 2, "if") == 0) ++depth;
					else if (depth == 1 && body.compare(t, 4, "else") == 0) { has_else = true; break; }
					else if (body.compare(t, 5, "endif") == 0 && --depth == 0) { endif_pos = scan; break; }
				}
				scan = (nl < body.size()) ? (nl + 1) : nl;
			}
			if (endif_pos != xr_string::npos && !has_else)
			{
				// Extract LHS variable assigned from rtx_light_shadow (default "s")
				xr_string svar = "s";
				const size_t rnl = body.rfind('\n', rtx_pos);
				const size_t rl = (rnl == xr_string::npos) ? 0 : rnl + 1;
				const size_t req = body.find('=', rl);
				if (req != xr_string::npos && req < rtx_pos)
				{
					size_t e = req;
					while (e > rl && (body[e - 1] == ' ' || body[e - 1] == '\t')) --e;
					size_t b = e;
					while (b > rl && (isalnum(u8(body[b - 1])) || body[b - 1] == '_')) --b;
					if (b < e) svar = body.substr(b, e - b);
				}
				const xr_string else_inj = xr_string("\t#else\n\t\tif (rtx_light.x > 0.5f) ") + svar +
				                           " = s_rtx_light.Load(int3(int2(pos2d.xy), 0));\n";
				body.insert(endif_pos, else_inj);
				unsh_spot_ok = true;
			}
		}
	}
	if (!unsh_spot_ok)
		Msg("! RTX: %s: could not inject #else branch in #ifdef USE_SHADOW for unshadowed spots", base);
	xr_string out = "Texture2D<float> s_rtx_light;\n"
	                "uniform float4 rtx_light; // x: 1 the ray traced mask replaces this light's shadow map (r4_rtx)\n"
	                "#define rtx_light_shadow(ps_, pix_) (rtx_light.x > 0.5f ? s_rtx_light.Load(int3(int2(pix_), 0)) : shadow(ps_))\n"
	                "#line 1\n";
	out += body;
	patched.swap(out);
	Msg("* RTX: %s: the local lights' shadow read through rtx_light_shadow (%u place(s), unshadowed spot=%s)", base, count, unsh_spot_ok ? "on" : "off");
	return true;
}

static void log_light_stats()
{
	const LightStats& s = s_lstat_last;
	Msg("* RTX: lights (rt_lights %d): last frame %u shadowed lights, %u ray traced passes over %.1f%% of the screen in all (%u shadow maps not drawn, %u volumetric keep theirs), "
	    "%u unshadowed point + %u spot (%u RT-traced), %u render_lights calls, primary rays over %.1f%% of the screen; soft shadows %s (%d history slots, radius %.2f m, exclude %.2f m): %u lights, "
	    "%u history slots changed hands (%u since start), %u whole-history resets since start",
	    ps_rtx_lights, s.shadowed, s.passes, s_lights_w ? 100.0 * double(s.pixels) / (double(s_lights_w) * double(s_lights_h)) : 0.0,
	    s.maps_skipped, s.vol_kept, s.unshadowed_point, s.unshadowed_spot, s.unshadowed_traced, s.calls,
	    s_lights_w ? 100.0 * double(s.pixels_surface) / (double(s_lights_w) * double(s_lights_h)) : 0.0,
	    ps_rtx_lights_soft ? "on" : "off", ps_rtx_lights_hist, ps_rtx_light_radius, ps_rtx_light_exclude, s.soft, s.hist_changes, s_lstat_hist_changes_total,
	    s_lstat_hist_resets_total);
	static const char* kTypes[] = { "direct", "point", "spot", "omnipart", "reflected" };
	for (const LightDump& d : s_ldump_last)
		Msg("*   light %s range %.1f cone %.0f dist %.1f%s%s%s", d.type < 5 ? kTypes[d.type] : "?", d.range, d.cone, d.dist,
		    d.type == 3 ? " (point light face)" : "", d.hud ? " HUD(player)" : "", d.vol ? " volumetric" : "");
}

// accum_sun_near.ps / accum_sun_far.ps as #included by the sun passes: every "shadow( PS )" becomes
// "rtx_sun_shadow( PS, I.hpos.xy )", which reads s_rtx_sun when the constant rtx_sun.x is 1 (sun_shadows wrote the
// mask this frame) and is shadow( PS ) otherwise. Always applied on DX12, so toggling rt_sun needs no shader rebuild
bool patch_sun_shader(LPCSTR file, LPCSTR data, u32 size, xr_string& patched)
{
	LPCSTR base = file;
	for (LPCSTR p = file; *p; ++p)
		if (*p == '\\' || *p == '/')
			base = p + 1;
	if (stricmp(base, "accum_sun_near.ps") && stricmp(base, "accum_sun_far.ps"))
		return false;
	const xr_string text(data, size);
	if (text.find("rtx_sun_shadow") != xr_string::npos)
		return false;

	xr_string body;
	const u32 count = replace_shadow_calls(text, "rtx_sun_shadow( PS, I.hpos.xy )", body);
	xr_string out = "#define RTX_SUN_DECL\n"
	                "Texture2D<float> s_rtx_sun;\n"
	                "uniform float4 rtx_sun; // x: 1 the ray traced mask replaces the cascaded shadow map (r4_rtx); y: 1 NRD SIGMA sqrt shadow; z: leaf transmission glow\n"
	                "float rtx_sun_mask_sample(float2 pix) { float v = s_rtx_sun.Load(int3(pix, 0)); return rtx_sun.y > 0.5f ? v * v : v; }\n"
	                "#define rtx_sun_shadow(ps_, pix_) (rtx_sun.x > 0.5f ? rtx_sun_mask_sample((pix_)) : shadow(ps_))\n"
	                "#line 1\n";
	out += body;
	if (!count)
	{
		Msg("! RTX: %s has no shadow( PS ) call: the ray traced sun shadows don't reach this sun pass", base);
		return false;
	}
	patched.swap(out);
	Msg("* RTX: %s: the sun's shadow read through rtx_sun_shadow (%u place(s))", base, count);
	return true;
}

// RTX: Atmospherics' lmodel.h: a leaf or grass blade between the camera and the sun glows with the sunlight that
// comes through it. The term (leaf colour x forward lobe toward the sun) rides on the sun pass's ray traced mask, which
// already lets the sun through the other leaves on the way (rt_foliage_trans), so a crown glows at its thin edges and
// stays dark in its dense core. The weak view-only SSS() of the raster depends on GAMMA's fake up-normals of foliage.
// Only in the sun passes (RTX_SUN_DECL, from patch_sun_shader) and while rtx_sun.x is 1.
bool patch_lmodel_shader(LPCSTR file, LPCSTR data, u32 size, xr_string& patched)
{
	LPCSTR base = file;
	for (LPCSTR p = file; *p; ++p)
		if (*p == '\\' || *p == '/')
			base = p + 1;
	if (stricmp(base, "lmodel.h"))
		return false;
	xr_string text(data, size);
	if (text.find("RTX_SUN_DECL") != xr_string::npos)
		return false;
	const char* from = "light += subsurface * albedo;";
	const size_t at = text.find(from);
	if (at == xr_string::npos)
	{
		Msg("! RTX: lmodel.h: no flora SSS term, the leaves don't get the ray traced transmission glow");
		return false;
	}
	const size_t eol = text.find('\n', at);
	text.insert(eol == xr_string::npos ? text.size() : eol + 1,
	            "#ifdef RTX_SUN_DECL\n"
	            "        if (rtx_sun.x > 0.5f) light += albedo * (rtx_sun.z * pow(saturate(dot(-V, L)), 3.0f)); // RTX: sun through the leaf\n"
	            "#endif\n");
	// RTX: consume the same precomputed perceptual roughness as reflections.
	const char* mat_anchor = "float3 light = Lit_BRDF";
	const size_t mat_at = text.find(mat_anchor);
	if (mat_at != xr_string::npos) text.insert(mat_at,
		"#ifdef RTX_MAT_DECL\n"
		"    if (rtx_mat.y > .5f && !m_flora) { float4 M=rtx_mat_read(); if (M.w>.5f) { if (!m_hud || M.w>1.5f) rough=M.x; surf_metal=M.y; { float3 _mf=apply_metal_f0(albedo); float _ml=max(dot(_mf,float3(.2126f,.7152f,.0722f)),1e-4f); float _mt=max(_ml,_rtx_metal_bright); _mf=lerp(_mf*(_mt/_ml),_mt.xxx,saturate((_mt-_ml)/_mt)*.35f); _mf/=max(max(_mf.r,max(_mf.g,_mf.b)),1.f); specular=lerp(M.z>=0.f?M.z.xxx:specular,_mf,M.y); } } }\n"
		"#endif\n    ");
	patched.swap(text);
	Msg("* RTX: lmodel.h: leaves and grass glow with the sun through them (rtx_sun.z)");
	return true;
}

// RTX: the SSS water shaders, patched as they're read. ssfx_water_ssr.ps (the water SSR pass over the water
// geometry) writes the surface's world normal and view depth for rt_water_refl.hlsl while rtx_water.x is 1;
// ssfx_water.ps then takes its reflection from $user$rtx_water (linear HDR) in place of the SSR textures, with the
// same wave offset, and its Fresnel weight scaled by rt_refl_water_intensity (rtx_water.y). rtx_water.x is 0 on
// DX12 frames without the RT path (rt_refl_water 0, second viewport): both shaders run as SSS wrote them
bool patch_water_shader(LPCSTR file, LPCSTR data, u32 size, xr_string& patched)
{
	LPCSTR base = file;
	for (LPCSTR p = file; *p; ++p)
		if (*p == '\\' || *p == '/')
			base = p + 1;
	const bool is_ssr = !stricmp(base, "ssfx_water_ssr.ps");
	const bool is_water = !stricmp(base, "ssfx_water.ps");
	if (!is_ssr && !is_water)
		return false;
	xr_string text(data, size);
	if (text.find("rtx_water") != xr_string::npos)
		return false;

	auto insert_header = [&](const char* hdr) {
		size_t ins = 0;
		const size_t inc = text.find("#include");
		if (inc != xr_string::npos)
		{
			const size_t nl = text.find('\n', inc);
			if (nl != xr_string::npos)
				ins = nl + 1;
		}
		text.insert(ins, hdr);
	};

	if (is_ssr)
	{
		const size_t m = text.find("float4 main( vf I ) : SV_Target");
		const size_t brace = (m != xr_string::npos) ? text.find('{', m) : xr_string::npos;
		if (brace == xr_string::npos)
		{
			Msg("! RTX: %s has an unexpected layout: RT water reflections skipped", base);
			return false;
		}
		text.insert(brace + 1,
			"\n\t// RTX: the surface for rt_water_refl.hlsl in place of the screen space trace\n"
			"\tif (rtx_water.x > 0.5f)\n"
			"\t{\n"
			"\t\tfloat3 _rtx_n = normalize(float3(I.M1.z, I.M2.z, I.M3.z));\n"
			"\t\tif (_rtx_n.y < 0.0f) _rtx_n = -_rtx_n;\n"
			"\t\treturn float4(_rtx_n.x, _rtx_n.z, I.tctexgen.z, 1.0f);\n"
			"\t}\n");
		insert_header("uniform float4 rtx_water; // x: 1 the RT water path runs this frame (r4_rtx)\n#line 2\n");
		patched.swap(text);
		Msg("* RTX: %s: writes the water surface for RT reflections under rt_refl_water 1", base);
		return true;
	}

	const char* k_vib = "reflection = vibrance(reflection, G_SSR_WATER_REFLECTION_VIBRANCE);";
	const char* k_fres = "saturate(fresnel_amount * ssfx_water_setup2.x)";
	const size_t p_vib = text.find(k_vib);
	const size_t p_fres = text.find(k_fres);
	if (p_vib == xr_string::npos || p_fres == xr_string::npos || p_fres < p_vib)
	{
		Msg("! RTX: %s has an unexpected layout: RT water reflections skipped", base);
		return false;
	}
	text.replace(p_fres, strlen(k_fres),
		"((rtx_water.x > 0.5f && rtx_water.w < -0.5f) ? 1.0f : saturate(fresnel_amount * ssfx_water_setup2.x * (rtx_water.x > 0.5f ? rtx_water.y : 1.0f)))");
	// The RT result replaces the SSR one after SSS's vibrance (which greys its screen space hits): the traced colors
	// are kept. Invalid texels (no water there, camera under the surface) hold 0 in rgb and a, so the filtered sample
	// divided by a is the average of the valid ones
	text.insert(p_vib + strlen(k_vib),
		"\n\tif (rtx_water.x > 0.5f)\n"
		"\t{\n"
		"\t\tfloat2 _rtx_uv = PosTc + Waves_Normal.xy * rtx_water.z;\n"
		"\t\tfloat4 _rtx_w = s_rtx_water.SampleLevel(smp_linear, _rtx_uv, 0);\n"
		"\t\tif (_rtx_w.a < 0.05f)\n"
		"\t\t{\n"
		"\t\t\t_rtx_uv = PosTc;\n"
		"\t\t\t_rtx_w = s_rtx_water.SampleLevel(smp_linear, PosTc, 0);\n"
		"\t\t}\n"
		"\t\tif (_rtx_w.a > 0.05f)\n"
		"\t\t{\n"
		"\t\t\t// rt_refl_water_soft: SSS look (a blurred reflection mixed with the sharp one by its perlin, greyed by its vibrance)\n"
		"\t\t\tfloat _rtx_soft = saturate(rtx_water.w);\n"
		"\t\t\tfloat3 _rtx_sharp = _rtx_w.rgb / _rtx_w.a;\n"
		"\t\t\tfloat3 _rtx_col = _rtx_sharp;\n"
		"\t\t\tif (_rtx_soft > 0.01f)\n"
		"\t\t\t{\n"
		"\t\t\t\tfloat2 _rtx_r = _rtx_soft * 9.0f / screen_res.xy;\n"
		"\t\t\t\tfloat4 _rtx_b = _rtx_w;\n"
		"\t\t\t\t[unroll] for (int _i = 0; _i < 8; ++_i)\n"
		"\t\t\t\t{\n"
		"\t\t\t\t\tfloat _a = _i * 0.785398f + 0.39f;\n"
		"\t\t\t\t\tfloat _d = (_i & 1) ? 1.0f : 0.55f;\n"
		"\t\t\t\t\t_rtx_b += s_rtx_water.SampleLevel(smp_linear, _rtx_uv + float2(cos(_a), sin(_a)) * _rtx_r * _d, 0);\n"
		"\t\t\t\t}\n"
		"\t\t\t\tfloat3 _rtx_blur = _rtx_b.rgb / max(_rtx_b.a, 1e-3f);\n"
		"\t\t\t\t_rtx_col = lerp(_rtx_sharp, lerp(_rtx_blur, _rtx_sharp, saturate(water_perlin * ssfx_water.z)), _rtx_soft);\n"
		"\t\t\t}\n"
		"\t\t\treflection = vibrance(LinearTosRGB(max(_rtx_col, 0.0f)), lerp(1.0f, G_SSR_WATER_REFLECTION_VIBRANCE, _rtx_soft));\n"
		"\t\t}\n"
		"\t\telse\n"
		"\t\t\treflection = SSFX_get_image(PosTc, 0);\n"
		"\t}\n");
	insert_header("Texture2D s_rtx_water;\nuniform float4 rtx_water; // x: RT path, y: Fresnel weight scale, z: wave offset scale, w: softness 0..1 or -1 reflection only (r4_rtx)\n#line 2\n");
	patched.swap(text);
	Msg("* RTX: %s: reflection from $user$rtx_water under rt_refl_water 1", base);
	return true;
}

bool patch_rain_shader(LPCSTR file, LPCSTR data, u32 size, xr_string& patched)
{
	LPCSTR base = file;
	for (LPCSTR p = file; *p; ++p)
		if (*p == '\\' || *p == '/')
			base = p + 1;
	if (stricmp(base, "rain_patch_normal.ps") &&
	    stricmp(base, "rain_patch_normal_nomsaa.ps") &&
	    stricmp(base, "rain_patch_normal_msaa.ps"))
		return false;

	xr_string text(data, size);
	if (text.find("rtx_rain") != xr_string::npos)
		return false;
	const size_t call = text.find("shadow_rain(");
	if (call == xr_string::npos)
		return false;

	int depth = 0;
	size_t end = xr_string::npos;
	for (size_t i = call + strlen("shadow_rain"); i < text.size(); ++i)
	{
		if (text[i] == '(')
			++depth;
		else if (text[i] == ')')
		{
			--depth;
			if (depth == 0)
			{
				end = i;
				break;
			}
		}
	}
	if (end == xr_string::npos)
	{
		Msg("! RTX: %s has an unexpected shadow_rain call layout", base);
		return false;
	}

	const xr_string orig = text.substr(call, end - call + 1);
	const xr_string repl = "((rtx_rain.x > 0.5f) ? s_rtx_rain.SampleLevel(smp_linear, tc, 0).r : " + orig + ")";
	text.replace(call, orig.size(), repl);

	size_t ins = 0;
	size_t pos = 0;
	while ((pos = text.find("#include", pos)) != xr_string::npos)
	{
		const size_t nl = text.find('\n', pos);
		if (nl == xr_string::npos)
			break;
		ins = nl + 1;
		pos = ins;
	}
	text.insert(ins, "uniform float4 rtx_rain; // x: RT rain sky exposure active\nTexture2D s_rtx_rain;\n#line 2\n");
	patched.swap(text);
	Msg("* RTX: %s: reads 1/4-res RT rain exposure under rt_rain 1", base);
	return true;
}

bool patch_particle_shader(LPCSTR file, LPCSTR data, u32 size, xr_string& patched)
{
	LPCSTR base = file;
	for (LPCSTR p = file; *p; ++p)
		if (*p == '\\' || *p == '/')
			base = p + 1;
	const bool is_part = !stricmp(base, "particle.ps") || !stricmp(base, "particleTGZ.ps");
	const bool is_rain = !stricmp(base, "effects_rain.ps");
	if (!is_part && !is_rain)
		return false;

	xr_string text(data, size);
	if (text.find("rtx_particle") != xr_string::npos)
		return false;

	if (is_part)
	{
		const size_t p_clip = text.find("clip(");
		const size_t p_res = text.find("float4 result");
		const size_t p_semi = (p_res != xr_string::npos) ? text.find(';', p_res) : xr_string::npos;
		const size_t p_ret = (p_clip != xr_string::npos) ? text.find("return", p_clip) : xr_string::npos;
		if (p_res == xr_string::npos || p_semi == xr_string::npos || p_ret == xr_string::npos)
		{
			Msg("! RTX: %s has an unexpected layout: particle RT lighting skipped", base);
			return false;
		}
		text.insert(p_ret,
			"\tif (rtx_particle.x > 0.5f && rtx_particle.x < 1.5f && rtx_part_sun.w > 0.5f)\n"
			"\t\tresult.rgb = float3(1.0f, 0.0f, 1.0f);\n"
			"\telse if (rtx_particle.x > 0.5f && rtx_particle.x < 1.5f && rtx_particle.y > 0.5f)\n"
			"\t\tresult.rgb = _rtx_p_shade_particle(result.rgb, I.hpos);\n\t");
	}
	else
	{
		const char* k_hemi = "Screen += L_hemi_color.rgb * ssfx_rain_setup.y;";
		const size_t p_struct = text.find("struct p_Rain");
		const size_t p_s_end = (p_struct != xr_string::npos) ? text.find("};", p_struct) : xr_string::npos;
		const size_t p_hemi = text.find(k_hemi);
		if (p_s_end == xr_string::npos || p_hemi == xr_string::npos)
		{
			Msg("! RTX: %s has an unexpected layout: rain RT lighting skipped", base);
			return false;
		}
		text.replace(p_hemi, strlen(k_hemi),
			"if (rtx_particle.x > 1.5f && rtx_part_sun.w > 0.5f)\n"
			"\t\tScreen = float3(0.0f, 1.0f, 1.0f);\n"
			"\telse if (rtx_particle.x > 1.5f && rtx_particle.y > 0.5f)\n"
			"\t\tScreen = _rtx_p_shade_rain(Screen, ssfx_rain_setup.y, I.hpos);\n"
			"\telse\n"
			"\t\tScreen += L_hemi_color.rgb * ssfx_rain_setup.y;");
		text.insert(p_s_end, "\tfloat4 hpos : SV_Position;\n");
	}

	size_t ins = 0;
	size_t pos = 0;
	while ((pos = text.find("#include", pos)) != xr_string::npos)
	{
		const size_t nl = text.find('\n', pos);
		if (nl == xr_string::npos)
			break;
		ins = nl + 1;
		pos = ins;
	}

	static const char* kPartHdr =
		"Texture2D<float>  s_rtx_vol;\n"
		"Texture2D<float4> s_rtx_gi_irr;\n"
		"Texture2D<float2> s_rtx_gi_dist;\n"
		"Texture2D<float4> s_rtx_gi_state;\n"
		"Texture2D<float4> s_rtx_part_lights;\n"
		"Texture2D<float4> s_rtx_rain_lights;\n"
		"uniform float4 rtx_particle;     // x: class (0 none, 1 particle, 2 rain), y: lit active, z: local lights, w: gain\n"
		"uniform float4 rtx_part_vol;     // x: vol active, y: fog phase g, zw: 1 / render size\n"
		"uniform float4 rtx_part_sun;     // xyz: linear sun radiance\n"
		"uniform float4 rtx_part_sun_dir; // xyz: to_sun normalized (world), w: torch scale\n"
		"uniform float4 rtx_part_sky;     // xyz: linear sky+amb fallback, w: fog active\n"
		"uniform float4 rtx_part_gi;      // x: gi active, y: intensity, z: sp0, w: sp1\n"
		"uniform float4 rtx_part_gi_o0;   // xyz: cascade 0 origin\n"
		"uniform float4 rtx_part_gi_o1;   // xyz: cascade 1 origin\n"
		"float3 _rtx_p_srgb_to_lin(float3 c) {\n"
		"    c = max(c, 0.0f);\n"
		"    float3 lo = c / 12.92f;\n"
		"    float3 hi = pow(max((c + 0.055f) / 1.055f, 0.0f), 2.4f);\n"
		"    return (c <= 0.04045f) ? lo : hi;\n"
		"}\n"
		"float3 _rtx_p_lin_to_srgb(float3 c) {\n"
		"    c = max(c, 0.0f);\n"
		"    float3 lo = c * 12.92f;\n"
		"    float3 hi = 1.055f * pow(c, 1.0f / 2.4f) - 0.055f;\n"
		"    return (c < 0.0031308f) ? lo : hi;\n"
		"}\n"
		"float3 _rtx_p_fit_albedo(float3 raw_srgb) {\n"
		"    float3 lin = _rtx_p_srgb_to_lin(saturate(raw_srgb));\n"
		"    float lum = dot(lin, float3(0.2126f, 0.7152f, 0.0722f));\n"
		"    if (lum <= 1e-5f) return 0.0f;\n"
		"    float lum_fit = lerp(0.18f, 0.85f, pow(saturate(lum), 0.55f)) * smoothstep(0.0f, 0.015f, lum);\n"
		"    return min(lin * (lum_fit / lum), 0.90f);\n"
		"}\n"
		"float _rtx_p_hg(float mu, float g) {\n"
		"    float g2 = g * g;\n"
		"    float d = max(1.0f + g2 - 2.0f * g * mu, 1e-3f);\n"
		"    return (1.0f - g2) / (4.0f * 3.14159265f * d * sqrt(d));\n"
		"}\n"
		"float _rtx_p_smoke_phase(float mu, float g) {\n"
		"    return lerp(0.55f * _rtx_p_hg(mu, g) + 0.45f * _rtx_p_hg(mu, -0.30f * g), 0.07957747f, 0.35f);\n"
		"}\n"
		"float _rtx_p_rain_phase(float mu) {\n"
		"    return 0.55f * _rtx_p_hg(mu, 0.60f) + 0.25f * _rtx_p_hg(mu, -0.35f) + 0.20f * 0.07957747f;\n"
		"}\n"
		"float _rtx_p_vol_tile(float2 xy, float z) {\n"
		"    const float2 dims = float2(160.0f, 90.0f);\n"
		"    float2 c = clamp(xy, 0.5f, dims - 0.5f);\n"
		"    float2 tile = float2(fmod(z, 8.0f), floor(z / 8.0f)) * dims;\n"
		"    return s_rtx_vol.SampleLevel(smp_rtlinear, (tile + c) / (dims * 8.0f), 0);\n"
		"}\n"
		"float _rtx_p_vol_vis(float2 uv, float d) {\n"
		"    float s = clamp(log2(max(d, 0.5f) / 0.5f) / log2(400.0f) * 64.0f - 0.5f, 0.0f, 63.0f);\n"
		"    float z0 = floor(s);\n"
		"    float2 xy = uv * float2(160.0f, 90.0f);\n"
		"    return lerp(_rtx_p_vol_tile(xy, z0), _rtx_p_vol_tile(xy, min(z0 + 1.0f, 63.0f)), s - z0);\n"
		"}\n"
		"float3 _rtx_p_atlas3_tile(Texture2D<float4> tex, float2 xy, float z) {\n"
		"    const float2 dims = float2(160.0f, 90.0f);\n"
		"    float2 c = clamp(xy, 0.5f, dims - 0.5f);\n"
		"    float2 tile = float2(fmod(z, 8.0f), floor(z / 8.0f)) * dims;\n"
		"    return tex.SampleLevel(smp_rtlinear, (tile + c) / (dims * 8.0f), 0).rgb;\n"
		"}\n"
		"float3 _rtx_p_atlas3(Texture2D<float4> tex, float2 uv, float d) {\n"
		"    float s = clamp(log2(max(d, 0.5f) / 0.5f) / log2(400.0f) * 64.0f - 0.5f, 0.0f, 63.0f);\n"
		"    float z0 = floor(s);\n"
		"    float2 xy = uv * float2(160.0f, 90.0f);\n"
		"    return lerp(_rtx_p_atlas3_tile(tex, xy, z0), _rtx_p_atlas3_tile(tex, xy, min(z0 + 1.0f, 63.0f)), s - z0);\n"
		"}\n"
		"float2 _rtx_p_gi_oct(float3 v) {\n"
		"    float3 n = v / max(abs(v.x) + abs(v.y) + abs(v.z), 1e-8f);\n"
		"    if (n.z < 0.0f) n.xy = (1.0f - abs(n.yx)) * float2(n.x >= 0.0f ? 1.0f : -1.0f, n.y >= 0.0f ? 1.0f : -1.0f);\n"
		"    return n.xy;\n"
		"}\n"
		"float2 _rtx_p_gi_uv(uint pid, float3 dir, uint res) {\n"
		"    uint col = pid & 63u; uint row = pid >> 6; uint stride = res + 2u;\n"
		"    float2 local_tex = (_rtx_p_gi_oct(dir) * 0.5f + 0.5f) * float(res) + 1.0f;\n"
		"    return (float2(col * stride, row * stride) + local_tex) / float2(64.0f * float(stride), 68.0f * float(stride));\n"
		"}\n"
		"uint _rtx_p_gi_pid(int3 wc, int3 dims, uint base_p) {\n"
		"    int3 p = wc % dims;\n"
		"    if (p.x < 0) p.x += dims.x; if (p.y < 0) p.y += dims.y; if (p.z < 0) p.z += dims.z;\n"
		"    return base_p + uint((p.y * dims.z + p.z) * dims.x + p.x);\n"
		"}\n"
		"float3 _rtx_p_gi_dec_half(float3 enc) { float3 e = max(enc, 0.0f); return e * e * sqrt(e); }\n"
		"float _rtx_p_gi_blend(float3 wp, int3 dims, float sp) {\n"
		"    float3 he = (float3(dims - 1) * 0.5f - 1.0f) * sp;\n"
		"    float3 e = (he - abs(wp - eye_position)) / max(sp, 0.1f);\n"
		"    return saturate(min(e.x, min(e.y, e.z)));\n"
		"}\n"
		"float3 _rtx_p_gi_cascade(float3 wp, float3 bp, float3 wn, int3 orig, int3 dims, uint base_p, float sp, out float out_w) {\n"
		"    out_w = 0.0f;\n"
		"    int3 min_c = orig - dims / 2;\n"
		"    float3 rel = bp / sp - float3(min_c);\n"
		"    int3 bc = clamp(int3(floor(rel)), int3(0, 0, 0), dims - int3(2, 2, 2));\n"
		"    float3 alpha = saturate(rel - float3(bc));\n"
		"    float3 sum_i = 0.0f; float sum_w = 0.0f; float3 fb_i = 0.0f; float fb_w = 0.0f; float conf = 0.0f;\n"
		"    [unroll] for (uint ci = 0u; ci < 8u; ++ci) {\n"
		"        int3 off = int3(int(ci & 1u), int((ci >> 1) & 1u), int((ci >> 2) & 1u));\n"
		"        int3 wc = min_c + bc + off;\n"
		"        uint pid = _rtx_p_gi_pid(wc, dims, base_p);\n"
		"        float4 st = s_rtx_gi_state.Load(int3(int(pid & 63u), int(pid >> 6), 0));\n"
		"        float3 tr = max(lerp(1.0f - alpha, alpha, float3(off)), 0.001f); float tw = tr.x * tr.y * tr.z;\n"
		"        float live = saturate(st.w * 10.0f); conf += tw * live;\n"
		"        if (st.w <= 0.0f) continue;\n"
		"        float3 pp = float3(wc) * sp + st.xyz;\n"
		"        float w_dir = saturate((dot(normalize(pp - wp), wn) + 1.0f) * 0.5f);\n"
		"        float w = (w_dir * w_dir) + 0.2f;\n"
		"        float3 tp = pp - bp; float dist = length(tp);\n"
		"        float2 mom = s_rtx_gi_dist.SampleLevel(smp_rtlinear, _rtx_p_gi_uv(pid, -tp / max(dist, 1e-4f), 16u), 0).xy;\n"
		"        if (dist > mom.x) {\n"
		"            float var = max(abs(mom.y - mom.x * mom.x), 0.015f); float diff = dist - mom.x;\n"
		"            float cheb = var / (var + diff * diff); w *= max(cheb * cheb * cheb, 0.05f);\n"
		"        }\n"
		"        w = max(w, 1e-6f); if (w < 0.2f) w *= (w * w) / 0.04f;\n"
		"        w *= live;\n"
		"        float3 ie = _rtx_p_gi_dec_half(s_rtx_gi_irr.SampleLevel(smp_rtlinear, _rtx_p_gi_uv(pid, wn, 8u), 0).rgb);\n"
		"        if (tw > 0.0f) { fb_i += ie * tw; fb_w += tw; }\n"
		"        float fw = w * tw;\n"
		"        if (fw > 1e-6f) { sum_i += ie * fw; sum_w += fw; }\n"
		"    }\n"
		"    float tot_w = sum_w + fb_w * 1e-4f; if (tot_w <= 1e-8f) return 0.0f;\n"
		"    out_w = conf; float3 g2 = (sum_i + fb_i * 1e-4f) / tot_w; return g2 * g2;\n"
		"}\n"
		"float3 _rtx_p_gi_sample_c(float3 wp, float3 wn, float3 vd, out float cov) {\n"
		"    int3 d0 = int3(16, 9, 16); int3 d1 = int3(16, 8, 16);\n"
		"    int3 o0 = int3(round(rtx_part_gi_o0.xyz)); int3 o1 = int3(round(rtx_part_gi_o1.xyz));\n"
		"    float s0 = rtx_part_gi.z; float s1 = rtx_part_gi.w;\n"
		"    float b0 = _rtx_p_gi_blend(wp, d0, s0); float b1 = _rtx_p_gi_blend(wp, d1, s1);\n"
		"    float3 bdir = wn * 0.2f + vd * 0.8f; float bias0 = 0.225f * s0; float bias1 = 0.225f * s1;\n"
		"    float w0 = 0.0f; float3 irr0 = 0.0f; float w1 = 0.0f; float3 irr1 = 0.0f;\n"
		"    if (b0 > 0.0f) irr0 = _rtx_p_gi_cascade(wp, wp + bdir * bias0, wn, o0, d0, 0u, s0, w0);\n"
		"    float c0 = b0 * smoothstep(0.15f, 0.6f, w0);\n"
		"    if (c0 >= 0.999f) { cov = 1.0f; return irr0 * rtx_part_gi.y; }\n"
		"    if (b1 > 0.0f) irr1 = _rtx_p_gi_cascade(wp, wp + bdir * bias1, wn, o1, d1, 2304u, s1, w1);\n"
		"    float c1 = b1 * smoothstep(0.15f, 0.6f, w1);\n"
		"    cov = c0 + (1.0f - c0) * c1;\n"
		"    if (cov <= 1e-4f) return 0.0f;\n"
		"    return (irr0 * c0 + irr1 * ((1.0f - c0) * c1)) / cov * rtx_part_gi.y;\n"
		"}\n"
		"float3 _rtx_p_amb(float3 wp, float3 vd) {\n"
		"    float3 sky = max(rtx_part_sky.rgb, 0.0f);\n"
		"    if (rtx_part_gi.x < 0.5f) return sky;\n"
		"    float cov0 = 0.0f, cov1 = 0.0f;\n"
		"    float3 u0 = _rtx_p_gi_sample_c(wp, float3(0.0f, 1.0f, 0.0f), vd, cov0);\n"
		"    float3 d0 = _rtx_p_gi_sample_c(wp, float3(0.0f, -1.0f, 0.0f), vd, cov1);\n"
		"    float cov = 0.5f * (cov0 + cov1);\n"
		"    return lerp(sky, 0.5f * (u0 + d0), saturate(cov));\n"
		"}\n"
		"float3 _rtx_p_shade_particle(float3 raw_srgb, float4 hpos) {\n"
		"    float z = rcp(max(hpos.w, 1e-6f));\n"
		"    float3 P = float3((hpos.xy * pos_decompression_params.zw - pos_decompression_params.xy) * z, z);\n"
		"    float3 wp = mul(m_inv_V, float4(P, 1.0f)).xyz;\n"
		"    float d = length(P);\n"
		"    float3 V = normalize(eye_position - wp);\n"
		"    float2 uv = clamp(hpos.xy * rtx_part_vol.zw, 0.5f / float2(160.0f, 90.0f), 1.0f - 0.5f / float2(160.0f, 90.0f));\n"
		"    float vis = (rtx_part_vol.x > 0.5f) ? _rtx_p_vol_vis(uv, d) : 1.0f;\n"
		"    float mu = dot(rtx_part_sun_dir.xyz, -V);\n"
		"    float3 sun_in = rtx_part_sun.rgb * (vis * _rtx_p_smoke_phase(mu, rtx_part_vol.y) * 12.5663706f);\n"
		"    float3 amb_in = _rtx_p_amb(wp, V);\n"
		"    float3 loc_in = (rtx_particle.z > 0.5f) ? max(_rtx_p_atlas3(s_rtx_part_lights, uv, d), 0.0f) : 0.0f;\n"
		"    float3 albedo = _rtx_p_srgb_to_lin(saturate(raw_srgb));\n"
		"    float3 lit = albedo * (sun_in + amb_in + loc_in) * rtx_particle.w;\n"
		"    return saturate(_rtx_p_lin_to_srgb(lit));\n"
		"}\n"
		"float3 _rtx_p_shade_rain(float3 screen_srgb, float rain_bright, float4 hpos) {\n"
		"    float z = rcp(max(hpos.w, 1e-6f));\n"
		"    float3 P = float3((hpos.xy * pos_decompression_params.zw - pos_decompression_params.xy) * z, z);\n"
		"    float3 wp = mul(m_inv_V, float4(P, 1.0f)).xyz;\n"
		"    float d = length(P);\n"
		"    float3 V = normalize(eye_position - wp);\n"
		"    float2 uv = clamp(hpos.xy * rtx_part_vol.zw, 0.5f / float2(160.0f, 90.0f), 1.0f - 0.5f / float2(160.0f, 90.0f));\n"
		"    float vis = (rtx_part_vol.x > 0.5f) ? _rtx_p_vol_vis(uv, d) : 1.0f;\n"
		"    float mu = dot(rtx_part_sun_dir.xyz, -V);\n"
		"    float3 sun_in = rtx_part_sun.rgb * (vis * _rtx_p_rain_phase(mu) * 3.14159265f);\n"
		"    float3 amb_in = _rtx_p_amb(wp, V);\n"
		"    float3 loc_in = (rtx_particle.z > 0.5f) ? max(_rtx_p_atlas3(s_rtx_rain_lights, uv, d), 0.0f) : 0.0f;\n"
		"    float3 scatter = (sun_in + amb_in + loc_in) * (0.28f * rain_bright);\n"
		"    if (rtx_part_sky.w > 0.5f && rtx_fog.x > 0.5f) {\n"
		"        float4 fog = rtx_fog_integral(P, 1.0f);\n"
		"        scatter *= fog.a;\n"
		"    }\n"
		"    float3 screen_lin = _rtx_p_srgb_to_lin(max(screen_srgb, 0.0f)) + max(scatter, 0.0f);\n"
		"    screen_lin = screen_lin / (1.0f + screen_lin * 0.20f);\n"
		"    return saturate(_rtx_p_lin_to_srgb(screen_lin));\n"
		"}\n"
		"#line 2\n";

	text.insert(ins, kRtxFogDecl + xr_string(kPartHdr));
	patched.swap(text);
	Msg("* RTX: %s: forward RT lighting (058: sun/DDGI/sky/local lights)", base);
	return true;
}

// RTX: the patches below change GAMMA's shaders as they are read, but the compiled shader cache was keyed by the
// shader files alone: a changed patch kept running the old compiled code until the cache was deleted by hand
LPCSTR shader_patch_stamp() { return __DATE__ " " __TIME__; }

// RTX: capture the exact G-buffer UV; no ambiguous inverse gloss curve.
bool patch_material_shader(LPCSTR file, LPCSTR data, u32 size, xr_string& patched)
{
	LPCSTR base=file;
	for (LPCSTR p=file; *p; ++p) if (*p=='\\' || *p=='/') base=p+1;
	if (stricmp(base,"gbuffer_stage.h")) return false;
	xr_string text(data,size);
	const char* anchor="gbd.gloss = C.w;";
	const auto at=text.find(anchor);
	if (at==xr_string::npos) { Msg("! RTX: gbuffer_stage material hook not found"); return false; }
	text.insert(at+strlen(anchor),"\n\t_rtx_mat_uv = tc;\n");
	text.insert(0,"#ifndef RTX_MAT_DECL\n#define RTX_MAT_DECL\nTexture2D<float4> s_rtx_mat;\nTexture2D<uint4> s_rtx_mat_primary;\nuniform float4 rtx_mat;\nstatic float2 _rtx_mat_uv=0;\nstatic float _rtx_metal_bright=0;\nfloat4 rtx_mat_read() { if (rtx_mat.x < .5f) return 0; uint w,h; s_rtx_mat.GetDimensions(w,h); int3 p=int3(_rtx_mat_uv*float2(w,h),0); float4 m4=s_rtx_mat.Load(p); float2 m=m4.xy; _rtx_metal_bright=m4.z; if (m.x<=0.f) return 0; uint cls=(s_rtx_mat_primary.Load(p).z>>8u)&255u; float f0=cls==1u?rtx_mat.z:(cls==2u?rtx_mat.w:-1.f); return float4(m,f0,(s_rtx_mat_primary.Load(p).w&0x40000000u)!=0u?2:1); }\n#endif\n");
	patched.swap(text); return true;
}

bool patch_combine_shader(LPCSTR file, LPCSTR data, u32 size, xr_string& patched)
{
	LPCSTR base = file;
	for (LPCSTR p = file; *p; ++p)
		if (*p == '\\' || *p == '/')
			base = p + 1;
	if (!stricmp(base, "hmodel.h"))
	{
		// RTX: under rt_gi 1 ambient diffuse comes from DDGI probes; under rt_refl 1 roughness/F0/env_s come from RT reflections.
		// Only combine_1 defines RTX_GI_COMBINE and RTX_REFL_COMBINE.
		xr_string t(data, size);
		if (t.find("RTX_HMODEL_AO_PATCHED") != xr_string::npos)
			return false;
		const char* k_amb = "env_d += amb_col_lin;";
		const char* k_r4 = "float rough4";
		const char* k_brdf = "hdiffuse  = Amb_BRDF";
		const size_t p_fn = t.find("void hmodel");
		const size_t p_r4 = (p_fn != xr_string::npos) ? t.find(k_r4, p_fn) : xr_string::npos;
		const size_t p_norm = t.find("normal = normalize(normal);");
		const size_t p_amb = t.find(k_amb);
		const size_t p_brdf = (p_amb != xr_string::npos) ? t.find(k_brdf, p_amb) : xr_string::npos;
		if (p_fn == xr_string::npos || p_r4 == xr_string::npos || p_norm == xr_string::npos ||
		    p_amb == xr_string::npos || p_brdf == xr_string::npos || p_norm < p_r4 || p_amb < p_norm)
		{
			Msg("! RTX: hmodel.h has an unexpected layout: RTGI/RT reflections skipped in hmodel");
			return false;
		}
		{
			// reflection debug output after hspecular = 0;
			const char* k_out = "hspecular = 0;";
			const size_t p_out = t.find(k_out, p_brdf);
			if (p_out != xr_string::npos)
			{
				const xr_string out_inj =
					"\n#ifdef RTX_GI_COMBINE\n"
					"    if (rtx_gi_origin1.w > 3.5f) hdiffuse = (rtx_gi_origin1.w > 5.5f) ? _rtx_env_rt : _rtx_env_raster;\n"
					"#endif\n"
					"#ifdef RTX_REFL_COMBINE\n"
					"    if (_rtx_on && rtx_refl_wpn.w > 0.5f)\n"
					"    {\n"
					"        int _rtx_dbg = int(round(rtx_refl_wpn.w));\n"
					"        if (_rtx_dbg == 1)      _rtx_refl_dbg_out = rough.xxx;\n"
					"        else if (_rtx_dbg == 2) _rtx_refl_dbg_out = (max(max(specular.r, specular.g), specular.b) * saturate(1.0f + _rtx_m) * _rtx_i).xxx;\n"
					"        else if (_rtx_dbg == 3) _rtx_refl_dbg_out = specular;\n"
					"        else                    _rtx_refl_dbg_out = _rtx_dbg_refl;\n"
					"    }\n"
					"#endif\n";
				t.insert(p_out + strlen(k_out), out_inj);
			}
		}
		{
			// blend RT reflection radiance into env_s (before Amb_BRDF), using RT caches for rough/invalid fallback
			const xr_string brdf_inj =
				"    float _rtx_rtw = 0.0f;\n"
				"    bool  _rtx_used_rough_rt = false;\n"
				"#ifdef RTX_REFL_COMBINE\n"
				"    float3 _rtx_dbg_refl = 0.0f;\n"
				"    if (_rtx_on)\n"
				"    {\n"
				"        float4 _rtx_s = s_rtx_refl.SampleLevel(smp_linear, _rtx_refl_uv, 0);\n"
				"        float3 _rtx_cube = SRGBToLinear(lerp(e0s, e1s, env_color.w)) * env_col_lin;\n"
				"        float  _rtx_mr = max(rtx_refl_extra.x, 0.05f);\n"
				"        float  _rtx_fade = 1.0f - smoothstep(_rtx_mr - 0.15f, _rtx_mr, rough);\n"
				"        float  _rtx_rt_w = saturate(_rtx_s.a * _rtx_fade);\n"
				"        float  _rtx_kill = saturate(1.0f + _rtx_m) * (m_flora ? min(_rtx_i, 1.0f) : _rtx_i);\n"
				"#ifdef RTX_GI_COMBINE\n"
				"        if (rtx_056.y > 0.5f && _rtx_rough_ok && _rtx_rt_w < 0.999f)\n"
				"        {\n"
				"            float _rtx_rcov = 0.0f; float _rtx_ropen = 0.0f;\n"
				"            float3 _rtx_refl_ddgi = rtx_gi_sample_co(_rtx_rough_wp, vreflectRemap, -v2Pnt, _rtx_rcov, _rtx_ropen);\n"
				"            float3 _rtx_rt_env = _rtx_refl_ddgi;\n"
				"            const float3 _rtx_lw = float3(0.2126f, 0.7152f, 0.0722f);\n"
				"            if (_rtx_rough_has_sharc)\n"
				"            {\n"
				"                float _rtx_dir_scale = clamp(dot(_rtx_refl_ddgi, _rtx_lw) / max(dot(_rtx_rough_ddgi_n, _rtx_lw), 1e-4f), 0.25f, 2.5f);\n"
				"                _rtx_rt_env = lerp(_rtx_refl_ddgi, _rtx_rough_sharc * _rtx_dir_scale, lerp(0.4f, 0.75f, saturate((rough - 0.5f) * 2.0f)));\n"
				"            }\n"
				"            float _rtx_ao_s = (!m_hud && rtx_ao.x > 0.5f) ? s_rtx_ao.SampleLevel(smp_linear, _rtx_refl_uv, 0) : 1.0f;\n"
				"            float _rtx_so = SpecularOcclusion(NdotV, _rtx_ao_s, rough * rough);\n"
				"            float _rtx_sky_vis = _rtx_ropen * _rtx_so * saturate(dot(_rtx_refl_ddgi, _rtx_lw) / max(dot(_rtx_cube, _rtx_lw) * 0.35f, 1e-3f));\n"
				"            float _rtx_cube_share = _rtx_sky_vis * (1.0f - saturate((rough - 0.5f) * 1.3f));\n"
				"            float3 _rtx_rough_env = lerp(_rtx_rt_env * _rtx_so, _rtx_cube * _rtx_so, _rtx_cube_share);\n"
				"            if (m_flora) _rtx_rough_env *= 0.35f;\n"
				"            if (m_terrain) _rtx_rough_env *= 0.55f;\n"
				"            float3 _rtx_fb = lerp(env_s * _rtx_gi_specocc, _rtx_rough_env, _rtx_rcov);\n"
				"            env_s = lerp(_rtx_fb, _rtx_s.rgb, _rtx_rt_w) * _rtx_kill;\n"
				"            _rtx_used_rough_rt = true;\n"
				"        }\n"
				"        else\n"
				"#endif\n"
				"        {\n"
				"            float3 _rtx_unatten = lerp(_rtx_cube, _rtx_s.rgb, _rtx_rt_w);\n"
				"            float3 _rtx_env_clean = lerp(env_s, _rtx_unatten, max(_rtx_rt_w, m_flora ? 0.0f : saturate(_rtx_m)));\n"
				"            env_s = _rtx_env_clean * _rtx_kill;\n"
				"        }\n"
				"        _rtx_rtw = _rtx_rt_w;\n"
				"        _rtx_dbg_refl = _rtx_s.rgb;\n"
				"    }\n"
				"#endif\n"
				"#ifdef RTX_GI_COMBINE\n"
				"    if (!_rtx_used_rough_rt) env_s *= lerp(_rtx_gi_specocc, 1.0f, _rtx_rtw); // RT-traced reflections keep their own light\n"
				"#endif\n"
				"    ";
			t.insert(p_brdf, brdf_inj);
		}
		{
			const xr_string ambient_block =
				"env_d += amb_col_lin;\n"
				"#ifdef RTX_GI_COMBINE\n"
				"    float3 _rtx_env_raster = env_d;\n"
				"    float3 _rtx_env_rt = 0.0f;\n"
				"    float _rtx_gi_specocc = 1.0f;\n"
				"    bool   _rtx_rough_ok = false;\n"
				"    float3 _rtx_rough_wp = 0.0f;\n"
				"    float3 _rtx_rough_ddgi_n = 0.0f;\n"
				"    float3 _rtx_rough_sharc = 0.0f;\n"
				"    bool   _rtx_rough_has_sharc = false;\n"
				"    if (rtx_gi.x > 0.5f && fmod(rtx_gi_origin1.w, 2.0f) > 0.5f && (!m_hud || rtx_056.x > 0.5f))\n"
				"    {\n"
				"        float3 _rtx_wp = mul(m_inv_V, float4(_rtx_viewpos, 1.0f)).xyz;\n"
				"        if (m_hud) _rtx_wp = eye_position + nw * 0.08f;\n"
				"        if (m_terrain && length(_rtx_viewpos) < rtx_ao.z)\n"
				"        {\n"
				"            float _rtx_toff = 0.25f * (ssfx_terrain_offset.x + ssfx_terrain_offset.y + ssfx_terrain_offset.z + ssfx_terrain_offset.w);\n"
				"            float _rtx_eh = saturate(0.25f + _rtx_toff);\n"
				"            float _rtx_push = 0.11f * max(0.0f, 1.0f - _rtx_eh * 1.5f);\n"
				"            float3 _rtx_ev = normalize(_rtx_wp - eye_position);\n"
				"            _rtx_wp -= _rtx_ev * (_rtx_push / max(abs(dot(_rtx_ev, nw)), 0.3f));\n"
				"        }\n"
				"        // RTX: two-sided alpha-tested meshes (leaf litter and other ground decals, bushes) can write a G-buffer\n"
				"        // normal that faces away from the camera; probes then returned the irradiance from below the ground (black,\n"
				"        // with the decal's sharp outline). A visible surface faces the camera, so flip such a normal.\n"
				"        float3 _rtx_nw = (!m_flora && !m_hud && dot(nw, -v2Pnt) < -0.05f) ? -nw : nw; // not flora: edge-on blades crossed the threshold and flickered\n"
        "        float _rtx_cov = 0.0f;\n"
        "        float3 _rtx_irr = m_hud ? 0.0f : rtx_gi_sample_c(_rtx_wp, _rtx_nw, -v2Pnt, _rtx_cov);\n"
        "        _rtx_rough_ok = true; _rtx_rough_wp = _rtx_wp;\n"
        "        _rtx_rough_ddgi_n = m_hud ? rtx_gi_sample(_rtx_wp, _rtx_nw, -v2Pnt) : _rtx_irr;\n"
        "        if (m_flora) _rtx_irr = lerp(_rtx_irr, rtx_gi_sample(_rtx_wp, -_rtx_nw, -v2Pnt), 0.15f);\n"
        "        // RTX: grass and leaves keep part of the raster ambient: its sky cubemap sampled by the blade normal gives\n"
        "        // the light/dark variation across blades that probes sitting inside the grass cannot (they see the same all round)\n"
        "        float _rtx_fcov = (rtx_056.z > 0.5f) ? 1.0f : rtx_refl_extra.y;\n"
        "        if (m_flora) _rtx_cov *= _rtx_fcov;\n"
        "        // RTX: keep the baked sky visibility h (per-vertex hemi) that the raster multiplies env_d by: probes 1.5 m\n"
        "        // apart cannot give the dark depth of grass and undergrowth. Full for flora, rt_gi_hemi share elsewhere.\n"
        "        // RTX: per-pixel indirect diffuse from the SHaRC cache replaces the probes where it is valid\n"
        "        float4 _rtx_gp = (rtx_gip.x > 0.5f && !m_hud) ? s_rtx_gip.SampleLevel(smp_linear, _rtx_refl_uv, 0) : 0.0f;\n"
        "        float4 _rtx_hg = (m_hud && rtx_056.x > 0.5f) ? s_rtx_hud_gi.SampleLevel(smp_linear, _rtx_refl_uv, 0) : 0.0f;\n"
        "        if (m_hud) { if (_rtx_hg.a > 0.5f) { _rtx_irr = _rtx_hg.rgb; _rtx_cov = 1.0f; _rtx_rough_has_sharc = true; _rtx_rough_sharc = _rtx_hg.rgb; } else { _rtx_irr = _rtx_rough_ddgi_n; _rtx_cov = 1.0f; } }\n"
        "        else if (_rtx_gp.a > 0.5f) { _rtx_irr = _rtx_gp.rgb * rtx_gi.y; _rtx_cov = m_flora ? _rtx_fcov : 1.0f; _rtx_ao_gi_scale = lerp(1.0f, rtx_gip.y, _rtx_cov); _rtx_rough_has_sharc = true; _rtx_rough_sharc = _rtx_irr; }\n"
        "        else if (!m_flora || rtx_056.z < 0.5f) _rtx_irr *= lerp(1.0f, vis, m_flora ? 1.0f : rtx_ao.w);\n"
				"        // RTX: artistic knobs. rt_gi_flora_shade darkens the RT indirect light\n"
				"        // on grass and leaves by the baked sky visibility (vis^k), the self-shadowing the raster AO gives undergrowth.\n"
				"        // rt_gi_contrast spreads RT indirect light around the open-sky irradiance (L' = Lsky * (L/Lsky)^c): shade gets\n"
				"        // darker, open ground keeps its light; sun, sky, fog and reflections are not touched.\n"
				"        if (m_flora && rtx_refl_extra.z > 0.0f && rtx_056.z < 0.5f) _rtx_irr *= pow(saturate(vis), rtx_refl_extra.z);\n"
				"        if (abs(rtx_refl_extra.w - 1.0f) > 1e-3f)\n"
				"        {\n"
				"            float3 _rtx_up = (rtx_056.z > 0.5f)\n"
				"                ? s_rtx_sky_up.Load(int3(0, 0, 0)).rgb\n"
				"                : (SRGBToLinear(lerp(env_s0.SampleLevel(smp_base, float3(0.001f, 1.0f, 0.001f), CUBE_MIPS).rgb,\n"
				"                                     env_s1.SampleLevel(smp_base, float3(0.001f, 1.0f, 0.001f), CUBE_MIPS).rgb, env_color.w)) * env_col_lin + amb_col_lin);\n"
				"            const float3 _rtx_lw = float3(0.2126f, 0.7152f, 0.0722f);\n"
				"            float _rtx_t = dot(_rtx_irr, _rtx_lw) / max(dot(_rtx_up, _rtx_lw), 1e-5f);\n"
				"            _rtx_irr *= min(pow(max(_rtx_t, 1e-4f), rtx_refl_extra.w - 1.0f), 4.0f);\n"
				"        }\n"
				"        bool _rtx_no_flat = m_hud ? (_rtx_hg.a > 0.5f && rtx_gip.x > 0.5f && rtx_gip.z > 0.5f) : (_rtx_gp.a > 0.5f && rtx_gip.z > 0.5f);\n"
				"        env_d = lerp(_rtx_env_raster, _rtx_irr + amb_col_lin * (_rtx_no_flat ? 0.0f : rtx_gi_origin0.w), _rtx_cov); // flat fill only on fallbacks\n"
				"        _rtx_env_rt = env_d;\n"
				"        // RTX: how much darker the probes find this spot than the raster ambient; dims the sky-cubemap specular\n"
				"        // below, which otherwise makes rough walls and ceilings in rooms glow with sky at grazing angles (far surfaces)\n"
				"        _rtx_gi_specocc = saturate(dot(env_d, float3(0.3f, 0.6f, 0.1f)) / max(dot(_rtx_env_raster, float3(0.3f, 0.6f, 0.1f)), 1e-4f));\n"
				"    }\n"
				"#endif\n";
			t.replace(p_amb, strlen(k_amb), ambient_block);
		}
		t.insert(p_norm, "float3 _rtx_viewpos = Pnt;\n    ");
		{
			const xr_string mat_inj =
				"#ifdef RTX_REFL_COMBINE\n"
				"#ifdef RTX_MAT_DECL\n"
				"    float4 _rtx_mat = rtx_mat_read();\n"
				"    if (_rtx_mat.w > .5f && !m_flora) { if (!m_hud || _rtx_mat.w > 1.5f) rough = _rtx_mat.x; surf_metal = _rtx_mat.y; { float3 _mf=apply_metal_f0(albedo); float _ml=max(dot(_mf,float3(.2126f,.7152f,.0722f)),1e-4f); float _mt=max(_ml,_rtx_metal_bright); _mf=lerp(_mf*(_mt/_ml),_mt.xxx,saturate((_mt-_ml)/_mt)*.35f); _mf/=max(max(_mf.r,max(_mf.g,_mf.b)),1.f); specular=lerp(_rtx_mat.z>=0.f?_rtx_mat.z.xxx:specular,_mf,_rtx_mat.y); } }\n"
				"#endif\n"
				"    bool  _rtx_on     = (rtx_refl.x > 0.5f);\n"
				"    bool  _rtx_is_hud = m_hud || (_rtx_refl_hud_mv > 0.5f);\n"
				"    float _rtx_sm     = _rtx_is_hud ? rtx_refl_wpn.x : rtx_refl.y;\n"
				"    float _rtx_m      = _rtx_is_hud ? rtx_refl_wpn.y : rtx_refl.z;\n"
				"    float _rtx_i      = _rtx_is_hud ? rtx_refl_wpn.z : rtx_refl.w;\n"
				"    if (_rtx_on)\n"
				"    {\n"
				"        if (!m_flora)\n"
				"        {\n"
				"            rough = (_rtx_sm >= 0.0f) ? lerp(rough, 0.0f, _rtx_sm) : lerp(rough, 1.0f, -_rtx_sm);\n"
				"            rough = clamp(rough, 0.004f, 1.0f);\n"
				"        }\n"
				"        if (_rtx_m >= 0.0f && !m_flora)\n"
				"        {\n"
				"            specular   = lerp(specular, float3(1.0f, 1.0f, 1.0f), _rtx_m);\n"
				"            surf_metal = lerp(surf_metal, 1.0f, _rtx_m);\n"
				"        }\n"
				"        else if (_rtx_m < 0.0f)\n"
				"        {\n"
				"            specular   *= saturate(1.0f + _rtx_m);\n"
				"            surf_metal *= saturate(1.0f + _rtx_m);\n"
				"        }\n"
				"    }\n"
				"#endif\n"
				"    ";
			t.insert(p_r4, mat_inj);
		}
		t.insert(0, "#define RTX_HMODEL_PATCHED 1\n#define RTX_HMODEL_REFL_PATCHED 1\n#define RTX_HMODEL_AO_PATCHED 1\n");
		patched.swap(t);
		Msg("* RTX: hmodel.h: DDGI ambient diffuse + RT reflections in env_s + terrain/GI AO patched");
		return true;
	}
	if (stricmp(base, "combine_1.ps"))
		return false;
	xr_string text(data, size);
	if (text.find("RTX_AO_COMBINE") != xr_string::npos)
		return false;

	auto ident = [](char ch) { return isalnum(u8(ch)) || ch == '_'; };

	// Locate hmodel(...) call
	size_t hm_start = xr_string::npos;
	size_t hm_end = xr_string::npos;
	for (size_t i = 0; i < text.size();)
	{
		const size_t hit = text.find("hmodel", i);
		if (hit == xr_string::npos)
			break;
		size_t j = hit + 6;
		const bool word = (hit == 0 || !ident(text[hit - 1])) && (j >= text.size() || !ident(text[j]));
		while (j < text.size() && (text[j] == ' ' || text[j] == '\t'))
			++j;
		if (!word || j >= text.size() || text[j] != '(')
		{
			i = hit + 6;
			continue;
		}
		int depth = 0;
		size_t k = j;
		while (k < text.size())
		{
			if (text[k] == '(')
				++depth;
			else if (text[k] == ')' && --depth == 0)
			{
				++k;
				break;
			}
			++k;
		}
		while (k < text.size() && (text[k] == ' ' || text[k] == '\t' || text[k] == '\r' || text[k] == '\n'))
			++k;
		if (k < text.size() && text[k] == ';')
		{
			hm_start = hit;
			hm_end = k + 1;
			break;
		}
		i = hit + 6;
	}
	if (hm_end == xr_string::npos)
	{
		Msg("! RTX: %s has no hmodel(...) call: RTGI/RT reflections won't apply in combine_1", base);
		return false;
	}

	const bool has_hud_mask = (text.find("HudMask") != xr_string::npos);
	{
		const xr_string pre_hm = xr_string("\n\t_rtx_refl_uv = I.tc0.xy;\n\t_rtx_ao_gi_scale = 1.0f;\n\t_rtx_refl_hud_mv = ") + (has_hud_mask ? "HudMask;\n\t" : "0.0f;\n\t");
		text.insert(hm_start, pre_hm);
		hm_end += pre_hm.size();
	}

	xr_string gi_inject =
		"\n\t// RTX: replace raster ambient/hemi with DDGI irradiance (preserve raster hmodel on HUD weapon)\n"
		"#ifdef RTX_HMODEL_PATCHED\n"
		"\tif (rtx_gi.x > 0.5f && fmod(rtx_gi_origin1.w, 2.0f) < 0.5f)\n"
		"#else\n"
		"\tif (rtx_gi.x > 0.5f)\n"
		"#endif\n"
		"\t{\n"
		"\t\tfloat3 _rtx_wp = mul(m_inv_V, float4(P.xyz, 1.0f)).xyz;\n"
		"\t\tfloat3 _rtx_wn = normalize(mul((float3x3)m_inv_V, N.xyz));\n"
		"\t\tfloat3 _rtx_vd = normalize(eye_position - _rtx_wp);\n"
		"\t\tif (dot(_rtx_wn, _rtx_vd) < -0.05f) _rtx_wn = -_rtx_wn; // RTX: two-sided decals facing away\n"
		"\t\tfloat _rtx_cov;\n"
		"\t\tfloat3 _rtx_irr = rtx_gi_sample_c(_rtx_wp, _rtx_wn, _rtx_vd, _rtx_cov);\n"
		"\t\tfloat3 _rtx_diff = lerp(hdiffuse, SRGBToLinear(D.rgb) * _rtx_irr, _rtx_cov);\n";
	if (has_hud_mask)
		gi_inject += "\t\thdiffuse = lerp(_rtx_diff, hdiffuse, saturate(HudMask));\n";
	else
		gi_inject += "\t\thdiffuse = _rtx_diff;\n";
	gi_inject += "\t}\n";
	text.insert(hm_end, gi_inject);
	hm_end += gi_inject.size();

	// Skip SSS screen-space indirect light pass inside main() when rtx_gi is active (avoid double bounce)
	size_t il_count = 0;
	for (size_t pos = hm_end;;)
	{
		const size_t hit = text.find("#ifdef", pos);
		if (hit == xr_string::npos)
			break;
		size_t j = hit + 6;
		while (j < text.size() && (text[j] == ' ' || text[j] == '\t'))
			++j;
		if (text.compare(j, 19, "SSFX_INDIRECT_LIGHT") == 0 && (j + 19 >= text.size() || !ident(text[j + 19])))
		{
			size_t line_end = text.find('\n', j + 19);
			if (line_end == xr_string::npos)
				break;
			int depth = 1;
			size_t scan = line_end + 1;
			size_t match_end = xr_string::npos;
			while (scan < text.size())
			{
				size_t nl = text.find('\n', scan);
				if (nl == xr_string::npos)
					nl = text.size();
				size_t t = scan;
				while (t < nl && (text[t] == ' ' || text[t] == '\t'))
					++t;
				if (t < nl && text[t] == '#')
				{
					++t;
					while (t < nl && (text[t] == ' ' || text[t] == '\t'))
						++t;
					if (text.compare(t, 2, "if") == 0)
						++depth;
					else if (text.compare(t, 5, "endif") == 0 && --depth == 0)
					{
						match_end = scan;
						break;
					}
				}
				scan = (nl < text.size()) ? (nl + 1) : nl;
			}
			if (match_end != xr_string::npos)
			{
				text.insert(match_end, "\t}\n");
				text.insert(line_end + 1, "\tif (rtx_gi.x < 0.5f) {\n");
				++il_count;
				pos = match_end + 32;
				continue;
			}
		}
		pos = hit + 6;
	}

	size_t ao_count = 0;
	{
		const char* hm_arg = has_hud_mask ? "HudMask" : "0.0f";
		const char* k_ao_www = "ssfx_ao.Sample(smp_linear, I.tc0).www";
		const size_t p_ao = text.find(k_ao_www);
		if (p_ao != xr_string::npos)
		{
			const xr_string rep = xr_string("_rtx_eval_ao(I.tc0, ") + hm_arg + ", ssfx_ao.Sample(smp_linear, I.tc0).w).xxx";
			text.replace(p_ao, strlen(k_ao_www), rep);
			++ao_count;
		}
		else
		{
			const char* k_ao_w = "ssfx_ao.Sample(smp_linear, I.tc0).w";
			const size_t p_ao_w = text.find(k_ao_w);
			if (p_ao_w != xr_string::npos)
			{
				const xr_string rep = xr_string("_rtx_eval_ao(I.tc0, ") + hm_arg + ", ssfx_ao.Sample(smp_linear, I.tc0).w)";
				text.replace(p_ao_w, strlen(k_ao_w), rep);
				++ao_count;
			}
		}
		const char* k_occ = "hdiffuse *= occ;";
		const size_t p_occ = text.find(k_occ);
		if (p_occ != xr_string::npos)
		{
			const xr_string rep = xr_string("hdiffuse *= (rtx_ao.x > 0.5f ? _rtx_eval_ao(I.tc0, ") + hm_arg + ", occ.x).xxx : occ);";
			text.replace(p_occ, strlen(k_occ), rep);
			++ao_count;
		}
	}

	{
		// RTX debug view (rt_gi_ambient_only): the frame shows the ambient term alone
		const char* k_col = "L.rgb + hdiffuse.rgb;";
		const size_t pc = text.find(k_col);
		if (pc != xr_string::npos)
			text.insert(pc + strlen(k_col), "\n\tif (rtx_gi_origin1.w > 1.5f) color = hdiffuse.rgb;\n"
			                                 "\tif (rtx_ls1.z > 0.5f) color = (rtx_ls1.z < 1.5f) ? L.rgb : hdiffuse.rgb; // studio views\n");
	}

	// Inject _rtx_apply_refl_debug helper right before main(...) and call it before every `return o;`
	{
		const size_t p_main = text.find("_out main");
		if (p_main != xr_string::npos)
		{
			size_t helper_pos = p_main;
			const size_t p_msaa_ifdef = text.rfind("#ifndef MSAA_OPTIMIZATION", p_main);
			if (p_msaa_ifdef != xr_string::npos && p_main - p_msaa_ifdef < 40)
				helper_pos = p_msaa_ifdef;
			const xr_string dbg_fn =
				"void _rtx_apply_refl_debug(inout _out o, float tm_scale) {\n"
				"    if (rtx_refl.x > 0.5f && rtx_refl_wpn.w > 0.5f) {\n"
				"        int dbg = int(round(rtx_refl_wpn.w));\n"
				"        if (dbg == 4) {\n"
				"            tonemap(o.low, o.high, LinearTosRGB(max(_rtx_refl_dbg_out, 0.0f)), tm_scale);\n"
				"        } else {\n"
				"            o.low.rgb = saturate(_rtx_refl_dbg_out);\n"
				"            o.high.rgb = 0.0f;\n"
				"        }\n"
				"    }\n"
				"}\n";
			// RTX: lighting studio grading in place of GAMMA's tonemap() (same result at the default settings)
			const xr_string ls_fn =
				"float3 _rtx_ls_agx(float3 v) {\n"
				"    const float3x3 m = float3x3(0.842479062253094f, 0.0423282422610123f, 0.0423756549057051f, 0.0784335999999992f, 0.878468636469772f, 0.0784336f, 0.0792237451477643f, 0.0791661274605434f, 0.879142973793104f);\n"
				"    const float3x3 mi = float3x3(1.19687900512017f, -0.0528968517574562f, -0.0529716355144438f, -0.0980208811401368f, 1.15190312990417f, -0.0980434501171241f, -0.0990297440797205f, -0.0989611768448433f, 1.15107367264116f);\n"
				"    const float lo = -12.47393f, hi = 4.026069f;\n"
				"    v = mul(max(v, 1e-10f), m);\n"
				"    v = saturate((clamp(log2(v), lo, hi) - lo) / (hi - lo));\n"
				"    float3 v2 = v * v, v4 = v2 * v2;\n"
				"    v = 15.5f * v4 * v2 - 40.14f * v4 * v + 31.96f * v4 - 6.868f * v2 * v + 0.4298f * v2 + 0.1191f * v - 0.00232f;\n"
				"    v = mul(v, mi);\n"
				"    return pow(saturate(v), 2.2f);\n"
				"}\n"
				"float3 _rtx_ls_neutral(float3 c) {\n"
				"    const float sc = 0.76f, ds = 0.15f;\n"
				"    float x = min(c.r, min(c.g, c.b));\n"
				"    float off = (x < 0.08f) ? x - 6.25f * x * x : 0.04f;\n"
				"    c -= off;\n"
				"    float peak = max(c.r, max(c.g, c.b));\n"
				"    if (peak < sc) return c;\n"
				"    float d = 1.0f - sc;\n"
				"    float np = 1.0f - d * d / (peak + d - sc);\n"
				"    c *= np / peak;\n"
				"    float g = 1.0f - 1.0f / (ds * (peak - np) + 1.0f);\n"
				"    return lerp(c, np.xxx, g);\n"
				"}\n"
				"float _rtx_ls_curve(float x) {\n"
				"    float cy[8] = { rtx_ls_c0.x, rtx_ls_c0.y, rtx_ls_c0.z, rtx_ls_c0.w, rtx_ls_c1.x, rtx_ls_c1.y, rtx_ls_c1.z, rtx_ls_c1.w };\n"
				"    float s = saturate(x) * 7.0f;\n"
				"    int i = min(int(s), 6);\n"
				"    float t = s - float(i);\n"
				"    float p0 = cy[max(i - 1, 0)], p1 = cy[i], p2 = cy[i + 1], p3 = cy[min(i + 2, 7)];\n"
				"    if (i == 0) p0 = 2.0f * p1 - p2;\n"
				"    if (i == 6) p3 = 2.0f * p2 - p1;\n"
				"    float t2 = t * t, t3 = t2 * t;\n"
				"    return saturate(0.5f * (2.0f * p1 + (p2 - p0) * t + (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t2 + (3.0f * p1 - p0 - 3.0f * p2 + p3) * t3));\n"
				"}\n"
				"void _rtx_ls_tonemap(out float4 low, out float4 high, float3 rgb, float scale) {\n"
				"    if (rtx_ls0.x < 0.5f) { tonemap(low, high, rgb, scale); return; }\n"
				"    float3 lin = SRGBToLinear(rgb) * scale;\n"
				"    high = float4(LinearTosRGB(lin) / def_hdr, 0);\n"
				"    lin *= exp2(rtx_ls0.y) * rtx_ls_wb.rgb;\n"
				"    if (abs(rtx_ls1.x - 1.0f) > 1e-3f) lin = 0.18f * pow(max(lin, 0.0f) / 0.18f, rtx_ls1.x);\n"
				"    float Y = dot(lin, float3(0.2126f, 0.7152f, 0.0722f));\n"
				"    lin = max(lerp(Y.xxx, lin, rtx_ls1.y), 0.0f);\n"
				"    float3 m;\n"
				"    if (rtx_ls0.z < 0.5f) { m = lin / (lin + 1.0f); m /= rtx_ls0.w / (rtx_ls0.w + 1.0f); }\n"
				"    else if (rtx_ls0.z < 1.5f) m = _rtx_ls_agx(lin);\n"
				"    else m = _rtx_ls_neutral(lin);\n"
				"    float3 d = saturate(LinearTosRGB(saturate(m)));\n"
				"    d = float3(_rtx_ls_curve(d.r), _rtx_ls_curve(d.g), _rtx_ls_curve(d.b));\n"
				"    low = float4(d, 0);\n"
				"}\n";
			text.insert(helper_pos, dbg_fn);
			text.insert(helper_pos, ls_fn);
			for (size_t rp = helper_pos + ls_fn.size() + dbg_fn.size();;)
			{
				const char* k_tm = "tonemap(o.low, o.high, color, tm_scale);";
				const size_t hit = text.find(k_tm, rp);
				if (hit == xr_string::npos)
					break;
				text.replace(hit, strlen(k_tm), "_rtx_ls_tonemap(o.low, o.high, color, tm_scale);");
				rp = hit + 10;
			}
			for (size_t rp = helper_pos + ls_fn.size() + dbg_fn.size();;)
			{
				const size_t hit = text.find("return o;", rp);
				if (hit == xr_string::npos)
					break;
				const xr_string rep = "{ _rtx_apply_refl_debug(o, tm_scale); return o; }";
				text.replace(hit, 9, rep);
				rp = hit + rep.size();
			}
		}
	}

	xr_string hdr;
	hdr.reserve(4608);
	hdr = "#define RTX_GI_COMBINE 1\n"
	      "#define RTX_REFL_COMBINE 1\n"
	      "#define RTX_AO_COMBINE 1\n"
	      "Texture2D<float> s_rtx_ao;\n"
	      "Texture2D<float4> s_rtx_gip;\n"
	      "Texture2D<float4> s_rtx_hud_gi;\n"
	      "Texture2D<float4> s_rtx_sky_up;\n"
	      "uniform float4 rtx_056; // x: hud_gi active, y: rough refl RT, z: honest flora RT\n"
	      "uniform float4 rtx_ls0; // x on, y EV, z tonemapper, w GAMMA white point\n"
	      "uniform float4 rtx_ls1; // x contrast, y saturation, z view\n"
	      "uniform float4 rtx_ls_wb; // white balance gains\n"
	      "uniform float4 rtx_ls_c0; // display curve y at x = 0..3/7\n"
	      "uniform float4 rtx_ls_c1; // display curve y at x = 4/7..1\n"
	      "uniform float4 rtx_gip; // x: per-pixel SHaRC GI active, y: rt_ao_gi\n"
	      "uniform float4 rtx_ao;         // x: active (>0.5), y: terrain push (m), z: terrain high dist (m), w: rt_gi_hemi\n"
	      "uniform float4 ssfx_terrain_offset;\n"
	      "static float _rtx_ao_gi_scale = 1.0f;\n"
	      "Texture2D<float4> s_rtx_refl;\n"
	      "uniform float4 rtx_refl;       // x: active (>0.5), y: smooth, z: metal, w: intensity\n"
	      "uniform float4 rtx_refl_wpn;   // x: smooth, y: metal, z: intensity, w: debug (0..4)\n"
	      "uniform float4 rtx_refl_extra; // x: max_roughness, y: rt_gi_flora, z: rt_gi_flora_shade, w: rt_gi_contrast\n"
	      "static float2 _rtx_refl_uv = 0.0f;\n"
	      "static float _rtx_refl_hud_mv = 0.0f;\n"
	      "static float3 _rtx_refl_dbg_out = 0.0f;\n"
	      "Texture2D<float4> s_rtx_gi_irr;\n"
	      "Texture2D<float2> s_rtx_gi_dist;\n"
	      "Texture2D<float4> s_rtx_gi_state;\n"
	      "uniform float4 rtx_gi;        // x: active (>0.5), y: intensity, z: spacing0, w: spacing1\n"
	      "uniform float4 rtx_gi_origin0; // xyz: cascade 0 integer origin\n"
	      "uniform float4 rtx_gi_origin1; // xyz: cascade 1 integer origin\n"
	      "float2 _rtx_gi_oct(float3 v) {\n"
	      "    float3 n = v / max(abs(v.x) + abs(v.y) + abs(v.z), 1e-8f);\n"
	      "    if (n.z < 0.0f) n.xy = (1.0f - abs(n.yx)) * float2(n.x >= 0.0f ? 1.0f : -1.0f, n.y >= 0.0f ? 1.0f : -1.0f);\n"
	      "    return n.xy;\n"
	      "}\n"
	      "float2 _rtx_gi_uv(uint pid, float3 dir, uint res) {\n"
	      "    uint col = pid & 63u; uint row = pid >> 6; uint stride = res + 2u;\n"
	      "    float2 local_tex = (_rtx_gi_oct(dir) * 0.5f + 0.5f) * float(res) + 1.0f;\n"
	      "    return (float2(col * stride, row * stride) + local_tex) / float2(64.0f * float(stride), 68.0f * float(stride));\n"
	      "}\n"
	      "uint _rtx_gi_pid(int3 wc, int3 dims, uint base_p) {\n"
	      "    int3 p = wc % dims;\n"
	      "    if (p.x < 0) p.x += dims.x; if (p.y < 0) p.y += dims.y; if (p.z < 0) p.z += dims.z;\n"
	      "    return base_p + uint((p.y * dims.z + p.z) * dims.x + p.x);\n"
	      "}\n"
	      "float3 _rtx_gi_dec_half(float3 enc) { float3 e = max(enc, 0.0f); return e * e * sqrt(e); } // RTX: ^2.5, Listing 2\n"
	      "float _rtx_gi_blend(float3 wp, int3 dims, float sp) { // RTX: camera-centred fade, 7.4\n"
	      "    float3 he = (float3(dims - 1) * 0.5f - 1.0f) * sp; float3 e = (he - abs(wp - eye_position)) / max(sp, 0.1f);\n"
	      "    return saturate(min(e.x, min(e.y, e.z)));\n"
	      "}\n"
	      "float3 _rtx_gi_cascade(float3 wp, float3 bp, float3 wn, int3 orig, int3 dims, uint base_p, float sp, out float out_w, out float out_open) {\n"
	      "    out_w = 0.0f; out_open = 0.0f;\n"
	      "    int3 min_c = orig - dims / 2;\n"
	      "    float3 rel = bp / sp - float3(min_c);\n"
	      "    int3 bc = clamp(int3(floor(rel)), int3(0, 0, 0), dims - int3(2, 2, 2));\n"
	      "    float3 alpha = saturate(rel - float3(bc));\n"
	      "    float3 sum_i = 0.0f; float sum_w = 0.0f; float3 fb_i = 0.0f; float fb_w = 0.0f; float conf = 0.0f; float sum_o = 0.0f; float fb_o = 0.0f;\n"
	      "    [unroll] for (uint ci = 0u; ci < 8u; ++ci) {\n"
	      "        int3 off = int3(int(ci & 1u), int((ci >> 1) & 1u), int((ci >> 2) & 1u));\n"
	      "        int3 wc = min_c + bc + off;\n"
	      "        uint pid = _rtx_gi_pid(wc, dims, base_p);\n"
	      "        float4 st = s_rtx_gi_state.Load(int3(int(pid & 63u), int(pid >> 6), 0));\n"
	      "        float3 tr = max(lerp(1.0f - alpha, alpha, float3(off)), 0.001f); float tw = tr.x * tr.y * tr.z;\n"
	      "        float live = saturate(st.w * 10.0f); conf += tw * live; // RTX: trilinear share of live probes\n"
	      "        if (st.w <= 0.0f) continue;\n"
	      "        float3 pp = float3(wc) * sp + st.xyz;\n"
	      "        float w_dir = saturate((dot(normalize(pp - wp), wn) + 1.0f) * 0.5f);\n"
	      "        float w = (w_dir * w_dir) + 0.2f;\n"
	      "        float3 tp = pp - bp; float dist = length(tp);\n"
	      "        float2 mom = s_rtx_gi_dist.SampleLevel(smp_linear, _rtx_gi_uv(pid, -tp / max(dist, 1e-4f), 16u), 0).xy;\n"
	      "        if (dist > mom.x) {\n"
	      "            float var = max(abs(mom.y - mom.x * mom.x), 0.015f); float diff = dist - mom.x;\n"
	      "            float cheb = var / (var + diff * diff); w *= max(cheb * cheb * cheb, 0.05f);\n"
	      "        }\n"
	      "        w = max(w, 1e-6f); if (w < 0.2f) w *= (w * w) / 0.04f;\n"
	      "        w *= live;\n"
	      "        float3 ie = _rtx_gi_dec_half(s_rtx_gi_irr.SampleLevel(smp_linear, _rtx_gi_uv(pid, wn, 8u), 0).rgb);\n"
	      "        float m_open = s_rtx_gi_dist.SampleLevel(smp_linear, _rtx_gi_uv(pid, wn, 16u), 0).x;\n"
	      "        float op = smoothstep(sp * 0.85f, sp * 2.25f, m_open);\n"
	      "        if (tw > 0.0f) { fb_i += ie * tw; fb_o += op * tw; fb_w += tw; }\n"
	      "        float fw = w * tw;\n"
	      "        if (fw > 1e-6f) { sum_i += ie * fw; sum_o += op * fw; sum_w += fw; }\n"
	      "    }\n"
	      "    float tot_w = sum_w + fb_w * 1e-4f; if (tot_w <= 1e-8f) return 0.0f;\n"
	      "    out_w = conf; out_open = (sum_o + fb_o * 1e-4f) / tot_w; float3 g2 = (sum_i + fb_i * 1e-4f) / tot_w; return g2 * g2;\n"
	      "}\n"
	      "// cov: 1 inside the probe volume, fading to 0 at its outer border (callers blend to the raster ambient there)\n"
	      "float3 rtx_gi_sample_co(float3 wp, float3 wn, float3 vd, out float cov, out float open_vis) {\n"
	      "    int3 d0 = int3(16, 9, 16); int3 d1 = int3(16, 8, 16);\n"
	      "    int3 o0 = int3(round(rtx_gi_origin0.xyz)); int3 o1 = int3(round(rtx_gi_origin1.xyz));\n"
	      "    float s0 = rtx_gi.z; float s1 = rtx_gi.w;\n"
	      "    float b0 = _rtx_gi_blend(wp, d0, s0);\n"
	      "    float b1 = _rtx_gi_blend(wp, d1, s1);\n"
	      "    float3 bdir = wn * 0.2f + vd * 0.8f; float bias0 = 0.225f * s0; float bias1 = 0.225f * s1; // Majercik et al. 2021: (0.2N+0.8V)*0.75*spacing*0.3\n"
	      "    float w0 = 0.0f, op0 = 0.0f; float3 irr0 = 0.0f; float w1 = 0.0f, op1 = 0.0f; float3 irr1 = 0.0f;\n"
	      "    if (b0 > 0.0f) irr0 = _rtx_gi_cascade(wp, wp + bdir * bias0, wn, o0, d0, 0u, s0, w0, op0);\n"
	      "    float c0 = b0 * smoothstep(0.15f, 0.6f, w0);\n"
	      "    if (c0 >= 0.999f) { cov = 1.0f; open_vis = op0; return irr0 * rtx_gi.y; }\n"
	      "    if (b1 > 0.0f) irr1 = _rtx_gi_cascade(wp, wp + bdir * bias1, wn, o1, d1, 2304u, s1, w1, op1);\n"
	      "    float c1 = b1 * smoothstep(0.15f, 0.6f, w1);\n"
	      "    cov = c0 + (1.0f - c0) * c1;\n"
	      "    if (cov <= 1e-4f) { open_vis = 0.0f; return 0.0f; }\n"
	      "    open_vis = (op0 * c0 + op1 * ((1.0f - c0) * c1)) / cov;\n"
	      "    return (irr0 * c0 + irr1 * ((1.0f - c0) * c1)) / cov * rtx_gi.y;\n"
	      "}\n"
	      "float3 rtx_gi_sample_c(float3 wp, float3 wn, float3 vd, out float cov) { float o; return rtx_gi_sample_co(wp, wn, vd, cov, o); }\n"
	      "float3 rtx_gi_sample(float3 wp, float3 wn, float3 vd) { float c; return rtx_gi_sample_c(wp, wn, vd, c); }\n"
	      "float _rtx_eval_ao(float2 uv, float hud_mask, float raster_ao) {\n"
	      "    if (rtx_ao.x <= 0.5f) return raster_ao;\n"
	      "    float ao = s_rtx_ao.SampleLevel(smp_linear, uv, 0);\n"
	      "    ao = lerp(1.0f, ao, saturate(_rtx_ao_gi_scale));\n"
	      "    return lerp(ao, raster_ao, saturate(hud_mask));\n"
	      "}\n"
	      "#line 1\n";
	size_t hdr_pos = 0;
	const size_t inc_common = text.find("#include \"common.h\"");
	if (inc_common != xr_string::npos)
	{
		const size_t nl = text.find('\n', inc_common);
		if (nl != xr_string::npos)
			hdr_pos = nl + 1;
	}
	patched = text;
	patched.insert(hdr_pos, hdr);
	Msg("* RTX: %s: RTGI + RT reflections + RTAO (%u place(s)) applied over hmodel (IL skipped in %u place(s))", base, u32(ao_count), u32(il_count));
	return true;
}

void level_loaded()
{
	s_level_dirty = true;
	s_sun_hist_reset = true;
	s_refl_hist_reset = true;
	s_ao_hist_reset = true;
	s_gip_reset = true;
	s_restir_reset = true;
	s_sharc_clear = true;
	reset_light_slots();
}

void level_unload()
{
	if (HW.pDevice)
		release_scene();
	s_level_dirty = false;
	s_sun_hist_reset = true;
	s_refl_hist_reset = true;
	s_ao_hist_reset = true;
	s_restir_reset = true;
	reset_light_slots();
}

void rebuild()
{
	if (RImplementation.Visuals.size())
		s_level_dirty = true;
}

void reload_shaders()
{
	if (s_pso || s_sun_pso || s_sun_temp_pso || s_sun_spat_pso || s_lights_pso || s_lsurf_pso || s_ltemp_pso || s_lspat_pso || s_skin_pso || s_wind_tree_pso || s_wind_grass_pso ||
	    s_gi_trace_pso || s_gi_irr_pso || s_gi_dist_pso || s_refl_pso || s_refl_temp_pso || s_refl_spat_pso || s_water_pso ||
	    s_ao_pso || s_ao_temp_pso || s_ao_spat_pso)
		HW.pDevice->WaitIdle();
	safe_release(s_pso);
	safe_release(s_sun_pso);
	safe_release(s_sun_temp_pso);
	safe_release(s_sun_spat_pso);
	safe_release(s_refl_pso);
	safe_release(s_refl_temp_pso);
	safe_release(s_refl_spat_pso);
	safe_release(s_ao_pso);
	safe_release(s_ao_temp_pso);
	safe_release(s_ao_spat_pso);
	safe_release(s_lights_pso);
	safe_release(s_lsurf_pso);
	safe_release(s_ltemp_pso);
	safe_release(s_lspat_pso);
	safe_release(s_skin_pso);
	safe_release(s_wind_tree_pso);
	safe_release(s_wind_grass_pso);
	safe_release(s_gi_trace_pso);
	safe_release(s_gi_irr_pso);
	safe_release(s_gi_dist_pso);
	safe_release(s_water_pso);
	s_water_failed = false;
	s_shader_failed = false;
	s_sun_failed = false;
	s_sun_temp_failed = false;
	s_sun_spat_failed = false;
	s_lights_failed = false;
	s_lsurf_failed = false;
	s_ltemp_failed = false;
	s_lspat_failed = false;
	s_skin_failed = false;
	s_wind_tree_failed = false;
	s_wind_grass_failed = false;
	s_gi_trace_failed = false;
	s_gi_irr_failed = false;
	s_gi_dist_failed = false;
	s_refl_failed = false;
	s_refl_temp_failed = false;
	s_refl_spat_failed = false;
	s_ao_failed = false;
	s_ao_temp_failed = false;
	s_ao_spat_failed = false;
	safe_release(s_vol_pso);
	s_vol_failed = false;
	safe_release(s_fog_pso);
	s_fog_failed = false;
	safe_release(s_fl_pso);
	s_fl_failed = false;
	safe_release(s_pl_pso); s_pl_failed = false;
	safe_release(s_fn_pso); s_fn_failed = false;
	s_fl_last_frame = 0;
	s_vol_reset = true;
	safe_release(s_su_pso); safe_release(s_sr_pso); safe_release(s_gp_pso); safe_release(s_gt_pso); safe_release(s_gs_pso);
	s_su_failed = s_sr_failed = s_gp_failed = s_gt_failed = s_gs_failed = false;
	safe_release(s_gn_pso); safe_release(s_go_pso); safe_release(s_gro_pso); safe_release(s_rrg_pso); safe_release(s_ph_pso); safe_release(s_mat_pso); s_mat_failed = false;
	s_gn_failed = s_go_failed = s_gro_failed = s_rrg_failed = s_ph_failed = false;
	safe_release(s_hgi_pso); s_hgi_failed = false; s_hud_gi_reset = true;
	safe_release(s_sky_up_pso); s_sky_up_failed = false; s_sky_up_ready = false;
	safe_release(s_rain_pso); s_rain_failed = false; s_rain_reset = true;
	safe_release(s_lg_count_pso); safe_release(s_lg_scan_pso); safe_release(s_lg_fill_pso);
	s_lg_count_failed = s_lg_scan_failed = s_lg_fill_failed = false;
	safe_release(s_restir_temp_pso); safe_release(s_restir_spat_pso); safe_release(s_restir_shade_pso); safe_release(s_restir_denoise_pso);
	s_restir_temp_fail = s_restir_spat_fail = s_restir_shade_fail = s_restir_denoise_fail = false;
	s_restir_reset = true;
#ifdef XR_NRD_SDK
	s_rb.failed = false; // retry REBLUR after a reload
	s_fog_rb.failed = false; s_fog_rb.have_prev = false;
#endif
	s_gip_reset = true;
	s_sun_hist_reset = true;
	s_refl_hist_reset = true;
	s_ao_hist_reset = true;
	Msg("* RTX: shaders will be compiled again");
}

void mat_dump() { mat_log(true); xrLogger::FlushLog(); }
void mat_reload() { s_mat_loaded = false; rebuild(); Msg("* RTX: materials reload queued with scene rebuild (rt_materials.ltx and the player's rt_materials_user.ltx)"); }

void stats()
{
	mat_log(false);
	std::vector<GeomInfo> dynamic_materials;
	for (const auto& entry : s_scene.vis_mat_cache) dynamic_materials.push_back(entry.second.gi);
	mat_log_dynamic(dynamic_materials);
	log_dyn_stats();
	log_water_stats();
	log_light_stats();
	xrLogger::FlushLog();
}

void release()
{
	if (HW.pDevice)
		HW.pDevice->WaitIdle();
	s_pending.reset();
	s_scene.release();
	release_output();
	release_blend();
	release_restir();
	release_sun_mask();
	release_sun_soft();
	release_refl_all();
	release_ao_all();
	gip_release_tex(s_mark_tex); for (auto& rb : s_pick_rb) safe_release(rb); s_mark_state = 0; s_edit_state = 0; // RTX
	gip_release_tex(s_hist_tex); for (auto& rb : s_hist_rb) safe_release(rb); // RTX
	if (s_preview_texture._get()) s_preview_texture->surface_set(nullptr);
	s_preview_texture = nullptr;
	gip_release_tex(s_preview); safe_release(s_preview_pso); s_preview_failed = false; // RTX
	release_vol_all();
	release_fog_all();
	release_gip_all();
	release_water_all();
#ifdef XR_NRD_SDK
	release_nrd_sigma();
	if (s_nrd_rt_views && HW.pContext)
	{
		HW.pContext->FreeStaticDescriptor(s_nrd_viewz_uav.cpu);
		HW.pContext->FreeStaticDescriptor(s_nrd_norm_uav.cpu);
		HW.pContext->FreeStaticDescriptor(s_nrd_pen_uav.cpu);
	}
	s_nrd_rt_views = false;
#endif
	release_lights_soft_views();
	release_lights();
	reset_light_slots();
	release_env_resources();
	s_sun_active = false;
	s_sun_sigma_used = false;
	s_sun_last_frame = 0;
	s_sun_prev_soft = 0;
	s_sun_prev_denoiser = -1;
	safe_release(s_pso);
	safe_release(s_sun_pso);
	safe_release(s_sun_temp_pso);
	safe_release(s_sun_spat_pso);
	safe_release(s_refl_pso);
	safe_release(s_refl_temp_pso);
	safe_release(s_refl_spat_pso);
	safe_release(s_ao_pso);
	safe_release(s_ao_temp_pso);
	safe_release(s_ao_spat_pso);
	safe_release(s_lights_pso);
	safe_release(s_lsurf_pso);
	safe_release(s_ltemp_pso);
	safe_release(s_lspat_pso);
	safe_release(s_skin_pso);
	safe_release(s_wind_tree_pso);
	safe_release(s_wind_grass_pso);
	safe_release(s_gi_trace_pso);
	safe_release(s_gi_irr_pso);
	safe_release(s_gi_dist_pso);
	safe_release(s_hgi_pso);
	safe_release(s_sky_up_pso);
	safe_release(s_rain_pso);
	safe_release(s_root);
	safe_release(s_skin_root);
	safe_release(s_wind_root);
	s_shader_failed = false;
	s_sun_failed = false;
	s_sun_temp_failed = false;
	s_sun_spat_failed = false;
	s_lights_failed = false;
	s_lsurf_failed = false;
	s_ltemp_failed = false;
	s_lspat_failed = false;
	s_skin_failed = false;
	s_wind_tree_failed = false;
	s_wind_grass_failed = false;
	s_gi_trace_failed = false;
	s_gi_irr_failed = false;
	s_gi_dist_failed = false;
	s_refl_failed = false;
	s_refl_temp_failed = false;
	s_refl_spat_failed = false;
	s_ao_failed = false;
	s_ao_temp_failed = false;
	s_ao_spat_failed = false;
	if (s_sun_allocated && HW.pContext)
		HW.pContext->FreeStaticDescriptor(s_sun_cpu);
	s_sun_allocated = false;
	if (s_sun_raw_views_alloc && HW.pContext)
	{
		HW.pContext->FreeStaticDescriptor(s_sun_raw_uav.cpu);
		HW.pContext->FreeStaticDescriptor(s_sun_raw_srv.cpu);
	}
	s_sun_raw_views_alloc = false;
	if (s_sun_hist_views_alloc && HW.pContext)
	{
		for (int i = 0; i < 2; i++)
		{
			HW.pContext->FreeStaticDescriptor(s_sun_hist_uav_cpu[i]);
			HW.pContext->FreeStaticDescriptor(s_sun_hist_srv[i].cpu);
		}
	}
	s_sun_hist_views_alloc = false;
	if (s_mv_allocated && HW.pContext)
		HW.pContext->FreeStaticDescriptor(s_mv_srv.cpu);
	s_mv_allocated = false;
	s_mv_res = nullptr;
	s_caps_device = nullptr;
	// The static descriptor belongs to the context's heap
	if (s_uav_allocated && HW.pContext)
		HW.pContext->FreeStaticDescriptor(s_uav_cpu);
	s_uav_allocated = false;
	if (s_pos_allocated && HW.pContext)
		HW.pContext->FreeStaticDescriptor(s_pos_cpu);
	s_pos_allocated = false;
	s_pos_res = nullptr;
}

void gi_frame(CRenderTarget* t)
{
	s_gi_screen9_ready = false;
	s_gi_active = false;
	if (Device.m_SecondViewport.IsSVPFrame())
		return;
	if (!ps_rtx_enable || !ps_rtx_gi_probes || !s_scene.ready || !s_scene.tlas)
		return;
	if (!check_device() || !ensure_gi_volume())
		return;
	if (!create_pipeline(L"rt_gi_trace.hlsl", s_gi_trace_pso, s_gi_trace_failed) ||
	    !create_pipeline(L"rt_gi_update_irr.hlsl", s_gi_irr_pso, s_gi_irr_failed) ||
	    !create_pipeline(L"rt_gi_update_dist.hlsl", s_gi_dist_pso, s_gi_dist_failed))
		return;

	CTimer gi_timer;
	gi_timer.Start();
	update_frame_scene();

	const float spacing0 = _max(ps_rtx_gi_spacing, 0.5f);
	const float spacing1 = spacing0 * 3.5f;
	if (fabsf(spacing0 - s_gi_last_spacing) > 0.001f)
	{
		reset_gi_volume_state();
		s_gi_last_spacing = spacing0;
	}

	const UINT slot = s_gi_task_slot++ % Scene::kRing;
	if (s_gi_stat_pending[slot] && s_gi_stat_rb[slot])
	{
		const u8* data = nullptr;
		if (SUCCEEDED(s_gi_stat_rb[slot]->Map(0, nullptr, reinterpret_cast<void**>(const_cast<u8**>(&data)))) && data)
		{
			u32 dis = 0, rel = 0, flips = 0, moved = 0;
			static std::vector<Fvector4> s_prev_state;
			const bool have_prev = s_prev_state.size() == kGITotalProbes;
			if (!have_prev)
				s_prev_state.assign(kGITotalProbes, Fvector4().set(0.f, 0.f, 0.f, 0.f));
			for (u32 pid = 0; pid < kGITotalProbes; ++pid)
			{
				const u32 col = pid & 63u;
				const u32 row = pid >> 6;
				const u16* px = reinterpret_cast<const u16*>(data + size_t(row) * s_gi_stat_pitch + size_t(col) * 8);
				const float ox = half_to_float(px[0]);
				const float oy = half_to_float(px[1]);
				const float oz = half_to_float(px[2]);
				const float st = half_to_float(px[3]);
				if (st <= 0.f)
					dis++;
				if (ox * ox + oy * oy + oz * oz > 1e-4f)
					rel++;
				// RTX: classification flips and relocation drift between two readbacks (a static camera must show none)
				Fvector4& pv = s_prev_state[pid];
				if (have_prev)
				{
					// Only probes that carry weight count: the sampler fades them by saturate(w * 10)
					const float g0 = _min(_max(pv.w * 10.f, 0.f), 1.f), g1 = _min(_max(st * 10.f, 0.f), 1.f);
					if (fabsf(g0 - g1) > 0.5f)
						flips++;
					const float dx = ox - pv.x, dy = oy - pv.y, dz = oz - pv.z;
					if (g0 > 0.f && g1 > 0.f && dx * dx + dy * dy + dz * dz > 1e-4f)
						moved++;
				}
				pv.set(ox, oy, oz, st);
			}
			s_gi_stat_rb[slot]->Unmap(0, nullptr);
			s_dyn_stats.gi_probe_flips = flips;
			s_dyn_stats.gi_probe_moved = moved;
			s_dyn_stats.gi_probes_total = kGITotalProbes;
			s_dyn_stats.gi_probes_disabled = dis;
			s_dyn_stats.gi_probes_relocated = rel;
		}
		s_gi_stat_pending[slot] = false;
	}

	// Scroll both toroidal cascades around camera position and queue newly uncovered cells first
	const Fvector& cam = Device.vCameraPosition;
	s_gi_origin[0].set(int(floorf(cam.x / spacing0 + 0.5f)), int(floorf(cam.y / spacing0 + 0.5f)), int(floorf(cam.z / spacing0 + 0.5f)));
	s_gi_origin[1].set(int(floorf(cam.x / spacing1 + 0.5f)), int(floorf(cam.y / spacing1 + 0.5f)), int(floorf(cam.z / spacing1 + 0.5f)));

	auto wrap_dim = [](int v, int d) {
		int m = v % d;
		return m < 0 ? m + d : m;
	};
	auto scan_cascade = [&](int c_idx, const int dims[3], u32 base_probe, const Ivector3& origin) {
		const Ivector3 min_cell = { origin.x - dims[0] / 2, origin.y - dims[1] / 2, origin.z - dims[2] / 2 };
		for (int ly = 0; ly < dims[1]; ++ly)
		{
			const int wy = min_cell.y + ly;
			const int py = wrap_dim(wy, dims[1]);
			for (int lz = 0; lz < dims[2]; ++lz)
			{
				const int wz = min_cell.z + lz;
				const int pz = wrap_dim(wz, dims[2]);
				for (int lx = 0; lx < dims[0]; ++lx)
				{
					const int wx = min_cell.x + lx;
					const int px = wrap_dim(wx, dims[0]);
					const u32 pid = base_probe + u32((py * dims[2] + pz) * dims[0] + px);
					GIProbeMetaCPU& m = s_gi_meta[pid];
					if (!m.valid || m.cell.x != wx || m.cell.y != wy || m.cell.z != wz)
					{
						m.cell = { wx, wy, wz };
						m.cascade = u8(c_idx);
						m.valid = true;
						if (!m.queued)
						{
							m.queued = true;
							s_gi_urgent.push_back({ pid, m.cell, u8(c_idx) });
						}
					}
				}
			}
		}
	};
	scan_cascade(0, kGI0Dims, kGI0Base, s_gi_origin[0]);
	scan_cascade(1, kGI1Dims, kGI1Base, s_gi_origin[1]);

	// RTX: under rt_gi_pixel 1 the probes only light the hits of RT reflections (and the fallback): fewer per frame
	const bool gip_on = ps_rtx_gi_pixel != 0 && s_gip_last_frame + 2u >= Device.dwFrame && s_gip_last_frame != 0;
	const int probes_pf = gip_on ? _min(ps_rtx_gi_probes_per_frame, ps_rtx_gi_probes_per_frame_px) : ps_rtx_gi_probes_per_frame;
	const u32 batch_cap = u32(_max(64, _min(probes_pf, int(kGIMaxBatchProbes))));
	// RTX: 32 fixed rays (relocation/classification, RTXGI style) + rt_gi_rays randomly rotated rays for the lighting
	const u32 rays_per_probe = 32u + u32(_max(32, _min(ps_rtx_gi_rays, int(kGIMaxRaysPerProbe) - 32)));
	static std::vector<GIProbeTask> s_batch_tasks;
	s_batch_tasks.clear();
	s_batch_tasks.reserve(batch_cap);

	while (!s_gi_urgent.empty() && s_batch_tasks.size() < batch_cap)
	{
		const GIUrgentEntry u = s_gi_urgent.back();
		s_gi_urgent.pop_back();
		s_gi_meta[u.pid].queued = false;
		const float sp = (u.cascade == 0) ? spacing0 : spacing1;
		GIProbeTask tk = {};
		tk.base_world_pos[0] = float(u.cell.x) * sp;
		tk.base_world_pos[1] = float(u.cell.y) * sp;
		tk.base_world_pos[2] = float(u.cell.z) * sp;
		tk.packed = (u.pid & 0xFFFFu) | 0x10000u | (u32(u.cascade) << 17);
		tk.spacing = sp;
		s_batch_tasks.push_back(tk);
	}

	const u32 rem = batch_cap - u32(s_batch_tasks.size());
	const u32 c0_want = (rem * 2u) / 3u;
	auto push_rr = [&](u32 count, u32 base, u32 total, u8 c_idx, u32& cursor) {
		const float sp = (c_idx == 0) ? spacing0 : spacing1;
		for (u32 k = 0; k < count && s_batch_tasks.size() < batch_cap; ++k)
		{
			const u32 pid = base + (cursor++ % total);
			const GIProbeMetaCPU& m = s_gi_meta[pid];
			if (!m.valid || m.queued)
				continue;
			GIProbeTask tk = {};
			tk.base_world_pos[0] = float(m.cell.x) * sp;
			tk.base_world_pos[1] = float(m.cell.y) * sp;
			tk.base_world_pos[2] = float(m.cell.z) * sp;
			tk.packed = (pid & 0xFFFFu) | (u32(c_idx) << 17);
			tk.spacing = sp;
			s_batch_tasks.push_back(tk);
		}
	};
	push_rr(c0_want, kGI0Base, kGI0Count, 0, s_gi_cursor[0]);
	push_rr(batch_cap - u32(s_batch_tasks.size()), kGI1Base, kGI1Count, 1, s_gi_cursor[1]);

	const u32 batch_count = u32(s_batch_tasks.size());
	if (!batch_count)
		return;

	void* tmap = nullptr;
	if (FAILED(s_gi_tasks_ring[slot]->Map(0, nullptr, &tmap)))
		return;
	memcpy(tmap, s_batch_tasks.data(), size_t(batch_count) * sizeof(GIProbeTask));
	s_gi_tasks_ring[slot]->Unmap(0, nullptr);

	// Ensure root descriptor tables (u0, t1) always hold valid views on the shared root signature
	CRT* rt_col_gbuf = t ? t->rt_Color._get() : nullptr;
	CRT* rt_pos_gbuf = t ? t->rt_Position._get() : nullptr;
	dx12::Resource* pos_res_gbuf = (rt_pos_gbuf && rt_pos_gbuf->pTexture) ? rt_pos_gbuf->pTexture->surface_get() : nullptr;
	if (pos_res_gbuf) pos_res_gbuf->Release();
	dx12::Resource* col_res_gbuf = (rt_col_gbuf && rt_col_gbuf->pTexture) ? rt_col_gbuf->pTexture->surface_get() : nullptr;
	if (col_res_gbuf) col_res_gbuf->Release();
	if (!s_uav_allocated && rt_col_gbuf)
		ensure_output(rt_col_gbuf->dwWidth, rt_col_gbuf->dwHeight);
	if (!s_pos_allocated && pos_res_gbuf)
		ensure_position_srv(pos_res_gbuf);
	if (!s_uav_allocated || !s_pos_allocated)
		return;

	// Check if debug_view 9 needs G-buffer render right now (while rt_Color still holds albedo)
	bool do_view9 = false;
	dx12::Resource* v9_out = nullptr;
	dx12::Resource* v9_pos = nullptr;
	dx12::Resource* v9_col = nullptr;
	std::array<float, kConstants> v9_consts = {};
	if (ps_rtx_debug_view == 9 && t)
	{
		if (rt_col_gbuf && pos_res_gbuf && col_res_gbuf && create_pipeline() && create_blend() &&
		    ensure_output(rt_col_gbuf->dwWidth, rt_col_gbuf->dwHeight) && ensure_position_srv(pos_res_gbuf) && ensure_gbuf_color_srv(col_res_gbuf))
		{
			do_view9 = true;
			v9_out = s_out;
			v9_pos = pos_res_gbuf;
			v9_col = col_res_gbuf;
			float c9[kConstants] = {};
			common_constants(c9, s_w, s_h, 9);
			const Fmatrix& v = Device.mView;
			const float view[12] = { v._11, v._12, v._13, 0, v._21, v._22, v._23, 0, v._31, v._32, v._33, 0 };
			memcpy(c9 + 28, view, sizeof(view));
			memcpy(v9_consts.data(), c9, sizeof(c9));
		}
	}

	std::vector<Read> reads;
	scene_reads(reads, true);
	const D3D12_GPU_VIRTUAL_ADDRESS env_cb = update_env_constants(reads, true);
	const D3D12_GPU_VIRTUAL_ADDRESS geoms = s_scene.geom_base_buf ? s_scene.geom_base_buf->GetGPUVirtualAddress() : 0;
	ID3D12Resource* tlas = s_scene.tlas;
	ID3D12RootSignature* root = s_root;
	ID3D12DescriptorHeap* heap = HW.pContext->ShaderVisibleHeap();
	const D3D12_GPU_DESCRIPTOR_HANDLE pos_srv = s_pos_gpu;
	const D3D12_GPU_DESCRIPTOR_HANDLE uav_slot = s_uav_gpu;

	const u32 gi_frame_idx = s_gi_frame++;
	// RTX: probe rays skip dynamic objects (NPCs, items). A closed NPC mesh right next to a probe disabled it or made
	// it dark, and as NPCs walked around (companions follow the player) dark probe-cell patches travelled and flickered
	// near the camera. Dynamic objects still cast sun shadows; their contact darkening is for the near-field pass.
	const u32 mask = kMaskStatic | (ps_rtx_trees ? kMaskTrees : 0) | (ps_rtx_grass ? kMaskGrass : 0);
	float gc[12] = {};
	u32* gcu = reinterpret_cast<u32*>(gc);
	gcu[0] = batch_count;
	gcu[1] = rays_per_probe;
	gcu[2] = gi_frame_idx;
	gcu[3] = mask;
	gcu[4] = s_gi_tasks_srv[slot].index;
	gcu[5] = s_gi_rays_uav.index;
	// RTX: a global lighting jump (instant weather change, time skip) speeds the probes up for a second or so; ordinary
	// per-probe noise must never do that (it made light patches near windows boil)
	{
		static float s_prev_sig[8] = {};
		static u32 s_boost_frames = 0;
		float sig[8] = {};
		light* sl = (light*)RImplementation.Lights.sun_adapted._get();
		if (sl)
		{
			sig[0] = sl->color.r; sig[1] = sl->color.g; sig[2] = sl->color.b;
			sig[3] = sl->direction.x * 0.5f; sig[4] = sl->direction.y * 0.5f; sig[5] = sl->direction.z * 0.5f;
		}
		if (g_pGamePersistent && g_pGamePersistent->Environment().CurrentEnv)
		{
			const CEnvDescriptorMixer& e = *g_pGamePersistent->Environment().CurrentEnv;
			sig[6] = (e.hemi_color.x + e.hemi_color.y + e.hemi_color.z) * 0.33f;
			sig[7] = (e.ambient.x + e.ambient.y + e.ambient.z) * 0.33f;
		}
		float dsum = 0.f, bsum = 0.05f;
		for (int i = 0; i < 8; ++i)
		{
			dsum += fabsf(sig[i] - s_prev_sig[i]);
			bsum += fabsf(s_prev_sig[i]);
			s_prev_sig[i] = sig[i];
		}
		if (dsum / bsum > 0.04f)
			s_boost_frames = 90;
		else if (s_boost_frames)
			--s_boost_frames;
		gc[6] = s_boost_frames ? _min(ps_rtx_gi_hysteresis, 0.8f) : ps_rtx_gi_hysteresis;
	}
	gc[7] = 150.f;
	gcu[8] = s_gi_irr_uav.index;
	gcu[9] = s_gi_dist_uav.index;
	gcu[10] = s_gi_state_uav.index;
	gcu[11] = 0;

	std::array<float, 12> trace_c, upd_c;
	memcpy(trace_c.data(), gc, sizeof(gc));
	gcu[5] = s_gi_rays_srv.index;
	memcpy(upd_c.data(), gc, sizeof(gc));

	bool do_stat_rb = false;
	ID3D12Resource* stat_rb = nullptr;
	if (s_gi_stat_rb[slot] && Device.dwTimeGlobal >= s_gi_stat_next_ms)
	{
		s_gi_stat_next_ms = Device.dwTimeGlobal + 1000;
		do_stat_rb = true;
		stat_rb = s_gi_stat_rb[slot];
		s_gi_stat_pending[slot] = true;
	}

	dx12::Resource* gi_irr = s_gi_irr;
	dx12::Resource* gi_dist = s_gi_dist;
	dx12::Resource* gi_state = s_gi_state;
	ID3D12Resource* gi_rays = s_gi_rays;
	const D3D12_RESOURCE_STATES rays_before = s_gi_rays_state;
	s_gi_rays_state = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
	ID3D12PipelineState* pso_trace = s_gi_trace_pso;
	ID3D12PipelineState* pso_irr = s_gi_irr_pso;
	ID3D12PipelineState* pso_dist = s_gi_dist_pso;
	ID3D12PipelineState* pso_dbg = s_pso;
	const u32 v9_w = s_w, v9_h = s_h;
	const UINT stat_pitch = s_gi_stat_pitch;

	bool do_sky_up = false;
	ID3D12PipelineState* pso_sky_up = nullptr;
	dx12::Resource* sky_up_res = nullptr;
	D3D12_GPU_DESCRIPTOR_HANDLE sky_up_uav_tbl = {};
	std::array<float, kConstants> sky_up_c = {};
	if (ps_rtx_gi_flora_rt && create_pipeline(L"rt_sky_up.hlsl", s_sky_up_pso, s_sky_up_failed))
	{
		if (!s_sky_up_out.tex)
		{
			if (gip_make(s_sky_up_out, 1, 1, DXGI_FORMAT_R16G16B16A16_FLOAT))
			{
				s_sky_up_tex = DEV->_CreateTexture("$user$rtx_sky_up");
				s_sky_up_tex->surface_set(s_sky_up_out.tex);
			}
		}
		if (s_sky_up_out.tex)
		{
			do_sky_up = true;
			pso_sky_up = s_sky_up_pso;
			sky_up_res = s_sky_up_out.tex;
			sky_up_uav_tbl = s_sky_up_out.uav_tbl_gpu;
			u32* scu = reinterpret_cast<u32*>(sky_up_c.data());
			scu[30] = s_sky_up_out.uav.index;
		}
	}

	RCache.OnFrameEnd();
	HW.pContext->ExecuteNative([=](dx12::Context::NativeRecorder& r) {
		for (const Read& rd : reads)
			r.Transition(rd.res, rd.state);
		r.Transition(gi_irr, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
		r.Transition(gi_dist, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
		r.Transition(gi_state, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
		ID3D12GraphicsCommandList* l = r.List();
		if (rays_before != D3D12_RESOURCE_STATE_UNORDERED_ACCESS)
		{
			D3D12_RESOURCE_BARRIER rb = {};
			rb.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
			rb.Transition = { gi_rays, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, rays_before, D3D12_RESOURCE_STATE_UNORDERED_ACCESS };
			l->ResourceBarrier(1, &rb);
		}
		l->SetDescriptorHeaps(1, &heap);
		l->SetComputeRootSignature(root);
		l->SetPipelineState(pso_trace);
		l->SetComputeRoot32BitConstants(0, 12, trace_c.data(), 0);
		l->SetComputeRootShaderResourceView(1, tlas->GetGPUVirtualAddress());
		l->SetComputeRootDescriptorTable(2, uav_slot);
		l->SetComputeRootDescriptorTable(3, pos_srv);
		l->SetComputeRootShaderResourceView(4, geoms);
		if (env_cb) l->SetComputeRootConstantBufferView(5, env_cb);
		l->Dispatch((batch_count * rays_per_probe + 63u) / 64u, 1, 1);

		// Transition rays to SRV and atlases to UAV for update passes
		r.Transition(gi_irr, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		r.Transition(gi_dist, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		r.Transition(gi_state, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		l = r.List();
		D3D12_RESOURCE_BARRIER rb_sr = {};
		rb_sr.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
		rb_sr.Transition = { gi_rays, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
		                     D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE };
		l->ResourceBarrier(1, &rb_sr);

		l->SetComputeRoot32BitConstants(0, 12, upd_c.data(), 0);
		l->SetPipelineState(pso_irr);
		l->Dispatch(batch_count, 1, 1);
		l->SetPipelineState(pso_dist);
		l->Dispatch(batch_count, 1, 1);

		if (do_stat_rb)
		{
			r.Transition(gi_state, D3D12_RESOURCE_STATE_COPY_SOURCE);
			l = r.List();
			D3D12_TEXTURE_COPY_LOCATION dst = {}, src = {};
			dst.pResource = stat_rb;
			dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
			dst.PlacedFootprint.Footprint = { DXGI_FORMAT_R16G16B16A16_FLOAT, kGIAtlasCols, kGIAtlasRows, 1, stat_pitch };
			src.pResource = gi_state->Native();
			src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
			src.SubresourceIndex = 0;
			l->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
		}

		// Transition atlases to readable state for combine_1 and debug_view 9/10
		r.Transition(gi_irr, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
		r.Transition(gi_dist, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
		r.Transition(gi_state, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

		if (do_view9)
		{
			r.Transition(v9_out, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
			r.Transition(v9_pos, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
			r.Transition(v9_col, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
			l = r.List();
			l->SetDescriptorHeaps(1, &heap);
			l->SetComputeRootSignature(root);
			l->SetPipelineState(pso_dbg);
			l->SetComputeRoot32BitConstants(0, kConstants, v9_consts.data(), 0);
			l->SetComputeRootShaderResourceView(1, tlas->GetGPUVirtualAddress());
			l->SetComputeRootDescriptorTable(2, uav_slot);
			l->SetComputeRootDescriptorTable(3, pos_srv);
			l->SetComputeRootShaderResourceView(4, geoms);
			if (env_cb) l->SetComputeRootConstantBufferView(5, env_cb);
			l->Dispatch((v9_w + 7) / 8, (v9_h + 7) / 8, 1);
		}
		else
		{
			r.List();
		}
		if (do_sky_up)
		{
			r.Transition(sky_up_res, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
			l = r.List();
			l->SetDescriptorHeaps(1, &heap);
			l->SetComputeRootSignature(root);
			l->SetPipelineState(pso_sky_up);
			l->SetComputeRoot32BitConstants(0, kConstants, sky_up_c.data(), 0);
			l->SetComputeRootShaderResourceView(1, tlas->GetGPUVirtualAddress());
			l->SetComputeRootDescriptorTable(2, sky_up_uav_tbl);
			l->SetComputeRootDescriptorTable(3, pos_srv);
			l->SetComputeRootShaderResourceView(4, geoms);
			if (env_cb) l->SetComputeRootConstantBufferView(5, env_cb);
			l->Dispatch(1, 1, 1);
			r.Transition(sky_up_res, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
		}
	});
	RCache.OnFrameEnd();

	s_gi_active = true;
	s_sky_up_ready = do_sky_up;
	s_gi_screen9_ready = do_view9;
	s_dyn_stats.gi_probes_total = kGITotalProbes;
	s_dyn_stats.gi_batch = batch_count;
	s_dyn_stats.gi_rays_per_frame = batch_count * rays_per_probe;
	s_dyn_stats.gi_cpu_ms = gi_timer.GetElapsed_sec() * 1000.f;
}

bool gi_active()
{
	return s_gi_active && ps_rtx_gi != 0;
}

void set_gi_combine_constants()
{
	const float sp0 = _max(ps_rtx_gi_spacing, 0.5f);
	const float sp1 = sp0 * 3.5f;
	RCache.set_c("rtx_gi", gi_active() ? 1.f : 0.f, ps_rtx_gi_intensity, sp0, sp1);
	RCache.set_c("rtx_gi_origin0", float(s_gi_origin[0].x), float(s_gi_origin[0].y), float(s_gi_origin[0].z), ps_rtx_gi_ambient);
	RCache.set_c("rtx_gi_origin1", float(s_gi_origin[1].x), float(s_gi_origin[1].y), float(s_gi_origin[1].z), (ps_rtx_gi_brdf ? 1.f : 0.f) + 2.f * float(ps_rtx_gi_ambient_only));
	RCache.set_c("rtx_refl", refl_active() ? 1.f : 0.f, ps_rtx_refl_smooth, ps_rtx_refl_metal, ps_rtx_refl_intensity);
	RCache.set_c("rtx_refl_wpn", ps_rtx_refl_weapon_smooth, ps_rtx_refl_weapon_metal, ps_rtx_refl_weapon, float(ps_rtx_refl_debug));
	RCache.set_c("rtx_refl_extra", ps_rtx_refl_max_roughness, ps_rtx_gi_flora, ps_rtx_gi_flora_shade, ps_rtx_gi_contrast);
	RCache.set_c("rtx_gip", gip_active() ? 1.f : 0.f, ps_rtx_ao_gi, (ps_rtx_gi_shade & 1) ? 1.f : 0.f, 0.f);
	RCache.set_c("rtx_ao", ao_active() ? 1.f : 0.f, compute_terrain_depth_push(), compute_terrain_high_dist(), ps_rtx_gi_hemi);
	{
		// RTX: lighting studio
		const float t = ps_rtx_ls_temp * 0.12f, g = ps_rtx_ls_tint * 0.08f;
		const float wr = 1.f + t, wg = 1.f - g, wbb = 1.f - t;
		const float wl = 0.2126f * wr + 0.7152f * wg + 0.0722f * wbb;
		RCache.set_c("rtx_ls0", ps_rtx_ls ? 1.f : 0.f, ps_rtx_ls_ev, float(ps_rtx_ls_tm), _max(ps_rtx_ls_white, 1.f));
		RCache.set_c("rtx_ls1", ps_rtx_ls_contrast, ps_rtx_ls_sat, float(ps_rtx_ls_view), 0.f);
		RCache.set_c("rtx_ls_wb", wr / wl, wg / wl, wbb / wl, 0.f);
		RCache.set_c("rtx_ls_c0", ps_rtx_ls_curve[0], ps_rtx_ls_curve[1], ps_rtx_ls_curve[2], ps_rtx_ls_curve[3]);
		RCache.set_c("rtx_ls_c1", ps_rtx_ls_curve[4], ps_rtx_ls_curve[5], ps_rtx_ls_curve[6], ps_rtx_ls_curve[7]);
	}
	RCache.set_c("rtx_056", hud_gi_active() ? 1.f : 0.f, (ps_rtx_refl_rough_rt && gi_active()) ? 1.f : 0.f, (ps_rtx_gi_flora_rt && gi_active() && s_sky_up_ready) ? 1.f : 0.f, 0.f);
}

void particle_frame_constants(Fvector4& out_vol, Fvector4& out_sun, Fvector4& out_sun_dir, Fvector4& out_sky,
                              Fvector4& out_gi, Fvector4& out_gi0, Fvector4& out_gi1)
{
	static u32 s_cached_frame = u32(-1);
	static Fvector4 s_v[7];
	if (s_cached_frame != Device.dwFrame)
	{
		s_cached_frame = Device.dwFrame;
		CRT* pos = RImplementation.Target ? RImplementation.Target->rt_Position._get() : nullptr;
		const float w = _max(pos ? float(pos->dwWidth) : float(Device.dwWidth), 1.f);
		const float h = _max(pos ? float(pos->dwHeight) : float(Device.dwHeight), 1.f);
		const bool vol_on = ps_rtx_enable && s_vol_active;
		s_v[0].set(vol_on ? 1.f : 0.f, ps_rtx_fog_phase_g, 1.f / w, 1.f / h);

		light* sun_light = (light*)RImplementation.Lights.sun_adapted._get();
		if (sun_light)
		{
			s_v[1].set(srgb_to_linear_ch(sun_light->color.r),
			           srgb_to_linear_ch(sun_light->color.g),
			           srgb_to_linear_ch(sun_light->color.b), ps_rtx_particles_debug ? 1.f : 0.f);
			Fvector to_sun = sun_light->direction;
			to_sun.invert().normalize_safe();
			s_v[2].set(to_sun.x, to_sun.y, to_sun.z, ps_rtx_fog_torch);
		}
		else
		{
			s_v[1].set(0.f, 0.f, 0.f, 0.f);
			s_v[2].set(0.f, 1.f, 0.f, ps_rtx_fog_torch);
		}

		Fvector sky_amb = { 0.f, 0.f, 0.f };
		if (g_pGamePersistent && g_pGamePersistent->Environment().CurrentEnv)
		{
			CEnvDescriptorMixer& envdesc = *g_pGamePersistent->Environment().CurrentEnv;
			const float lh = ps_r2_sun_lumscale_hemi;
			const float la = ps_r2_sun_lumscale_amb + g_pGamePersistent->nv_shader_data.lum_factor;
			const float ex = (envdesc.hemi_color.x * 2.f + EPS) * 2.f * lh;
			const float ey = (envdesc.hemi_color.y * 2.f + EPS) * 2.f * lh;
			const float ez = (envdesc.hemi_color.z * 2.f + EPS) * 2.f * lh;
			const float minamb = 0.001f;
			sky_amb.x = ex * 0.25f + srgb_to_linear_ch(_max(envdesc.ambient.x * 2.f, minamb) * la);
			sky_amb.y = ey * 0.25f + srgb_to_linear_ch(_max(envdesc.ambient.y * 2.f, minamb) * la);
			sky_amb.z = ez * 0.25f + srgb_to_linear_ch(_max(envdesc.ambient.z * 2.f, minamb) * la);
		}
		s_v[3].set(sky_amb.x, sky_amb.y, sky_amb.z, (ps_rtx_enable && ps_rtx_fog && fog_active()) ? 1.f : 0.f);

		const float sp0 = _max(ps_rtx_gi_spacing, 0.5f);
		const float sp1 = sp0 * 3.5f;
		s_v[4].set((ps_rtx_enable && gi_active()) ? 1.f : 0.f, ps_rtx_gi_intensity, sp0, sp1);
		s_v[5].set(float(s_gi_origin[0].x), float(s_gi_origin[0].y), float(s_gi_origin[0].z), 0.f);
		s_v[6].set(float(s_gi_origin[1].x), float(s_gi_origin[1].y), float(s_gi_origin[1].z), 0.f);
	}
	out_vol = s_v[0];
	out_sun = s_v[1];
	out_sun_dir = s_v[2];
	out_sky = s_v[3];
	out_gi = s_v[4];
	out_gi0 = s_v[5];
	out_gi1 = s_v[6];
}

void frame(CRenderTarget* t)
{
	if (!ps_rtx_enable || Device.m_SecondViewport.IsSVPFrame())
		return;
	if (!check_device())
		return;

	// The level's scene, once per level (not tied to the camera)
	if (s_level_dirty)
	{
		s_level_dirty = false;
		release_scene();
		CTimer timer;
		timer.Start();
		if (!prepare_level_scene())
			Msg("! RTX: level scene not built");
		else
			Msg("* RTX: level scene prepared in %.1f ms (GPU build follows)", timer.GetElapsed_sec() * 1000.f);
	}
	std::shared_ptr<BuildBatch> build = std::move(s_pending);
	if (build)
	{
		s_scene.ready = true;
		s_scene.dyn_frame = Device.dwFrame;
	}
	if (!s_scene.ready)
		return;

	// The builds are recorded even without a debug view: later passes use the scene
	const bool view = ps_rtx_debug_view != 0;
	CRT* color = t->rt_Color._get();
	CRT* position = t->rt_Position._get();
	dx12::Resource* pos_res = position && position->pTexture ? position->pTexture->surface_get() : nullptr;
	if (pos_res)
		pos_res->Release(); // surface_get adds a reference; the render target keeps the texture
	const bool can_view = view && color && color->pRT && create_pipeline() && create_blend() &&
	                      ensure_output(color->dwWidth, color->dwHeight) && ensure_position_srv(pos_res);
	const bool view9_precomputed = can_view && ps_rtx_debug_view == 9 && s_gi_screen9_ready;
	const bool need_dbg_dispatch = can_view && !view9_precomputed;
	if (!build && !can_view)
		return;
	if (need_dbg_dispatch)
		update_frame_scene();

	// Constants: clip -> world, the camera, the size, the mode and the instance mask
	float c[kConstants] = {};
	common_constants(c, s_w, s_h, u32(ps_rtx_debug_view));
	{
		const Fmatrix& v = Device.mView;
		const float view_rot[12] = { v._11, v._12, v._13, 0, v._21, v._22, v._23, 0, v._31, v._32, v._33, 0 };
		memcpy(c + 28, view_rot, sizeof(view_rot));
	}
	// mode 13 reads the SSS motion vectors' HUD flag (index in the unused w of the view's first row)
	dx12::Resource* dbg_mv = nullptr;
	reinterpret_cast<u32*>(c)[31] = 0xFFFFFFFFu;
	if (need_dbg_dispatch && ps_rtx_debug_view == 13)
	{
		CRT* mv_rt = t->rt_ssfx_motion_vectors._get();
		dx12::Resource* mv = mv_rt && mv_rt->pTexture ? mv_rt->pTexture->surface_get() : nullptr;
		if (mv)
			mv->Release(); // surface_get adds a reference; the render target keeps the texture
		if (mv && RImplementation.o.ssfx_motionvectors && ensure_mv_srv(mv))
		{
			dbg_mv = mv;
			reinterpret_cast<u32*>(c)[31] = s_mv_srv.index;
		}
	}

	dx12::Resource* out = need_dbg_dispatch ? s_out : nullptr;
	dx12::Resource* pos = need_dbg_dispatch ? pos_res : nullptr;
	const D3D12_GPU_DESCRIPTOR_HANDLE pos_srv = s_pos_gpu;
	ID3D12Resource* tlas = s_scene.tlas;
	ID3D12RootSignature* root = s_root;
	ID3D12PipelineState* pso = s_pso;
	ID3D12DescriptorHeap* heap = HW.pContext->ShaderVisibleHeap();
	const D3D12_GPU_DESCRIPTOR_HANDLE uav = s_uav_gpu;
	const u32 w = s_w, h = s_h;
	std::array<float, kConstants> consts;
	memcpy(consts.data(), c, sizeof(c));
	std::vector<Read> reads;
	D3D12_GPU_VIRTUAL_ADDRESS env_cb = 0;
	if (out)
	{
		const bool need_mats = (ps_rtx_debug_view >= 6 && ps_rtx_debug_view <= 8) || ps_rtx_debug_view == 12;
		scene_reads(reads, need_mats);
		if (ps_rtx_debug_view >= 9 && ps_rtx_debug_view <= 10 && s_gi_irr && s_gi_dist && s_gi_state)
		{
			reads.push_back({ s_gi_irr, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE });
			reads.push_back({ s_gi_dist, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE });
			reads.push_back({ s_gi_state, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE });
		}
		if (ps_rtx_debug_view == 11 && s_ao_out && s_ao_active)
			reads.push_back({ s_ao_out, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE });
		if (dbg_mv)
			reads.push_back({ dbg_mv, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE });
		env_cb = update_env_constants(reads, need_mats);
	}
	const D3D12_GPU_VIRTUAL_ADDRESS geoms = s_scene.geom_base_buf ? s_scene.geom_base_buf->GetGPUVirtualAddress() : 0;

	if (build || out)
	{
		RCache.OnFrameEnd();
		HW.pContext->ExecuteNative([=](dx12::Context::NativeRecorder& r) {
			if (build)
				for (dx12::Resource* in : build->inputs)
				{
					D3D12_RESOURCE_STATES st = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
					if (in->m_bind & D3D11_BIND_VERTEX_BUFFER)
						st |= D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER;
					if (in->m_bind & D3D11_BIND_INDEX_BUFFER)
						st |= D3D12_RESOURCE_STATE_INDEX_BUFFER;
					r.Transition(in, st);
				}
			if (out)
				r.Transition(out, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
			if (pos)
				r.Transition(pos, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
			for (const Read& rd : reads)
				r.Transition(rd.res, rd.state);
			ID3D12GraphicsCommandList* base = r.List();
			ID3D12GraphicsCommandList4* l = nullptr;
			if (FAILED(base->QueryInterface(IID_PPV_ARGS(&l))))
				return;
			if (build)
				record_build(l, *build);
			if (out)
			{
				l->SetDescriptorHeaps(1, &heap);
				l->SetComputeRootSignature(root);
				l->SetPipelineState(pso);
				l->SetComputeRoot32BitConstants(0, kConstants, consts.data(), 0);
				l->SetComputeRootShaderResourceView(1, tlas->GetGPUVirtualAddress());
				l->SetComputeRootDescriptorTable(2, uav);
				l->SetComputeRootDescriptorTable(3, pos_srv);
				l->SetComputeRootShaderResourceView(4, geoms);
				if (env_cb)
					l->SetComputeRootConstantBufferView(5, env_cb);
				l->Dispatch((w + 7) / 8, (h + 7) / 8, 1);
			}
			l->Release();
		});
	}
	s_gi_screen9_ready = false;
	if (!can_view)
	{
		RCache.OnFrameEnd();
		return;
	}

	// Blend the result over rt_Color: the context moves the output from UAV to shader resource (its state is tracked)
	ID3DDeviceContext* ctx = HW.pContext;
	ctx->OMSetRenderTargets(1, &color->pRT, nullptr);
	D3D11_VIEWPORT vp = { 0.f, 0.f, float(s_w), float(s_h), 0.f, 1.f };
	ctx->RSSetViewports(1, &vp);
	ctx->IASetInputLayout(nullptr);
	ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	ctx->VSSetShader(s_vs, nullptr, 0);
	ctx->GSSetShader(nullptr, nullptr, 0);
	ctx->HSSetShader(nullptr, nullptr, 0);
	ctx->DSSetShader(nullptr, nullptr, 0);
	ctx->PSSetShader(s_ps, nullptr, 0);
	ctx->PSSetShaderResources(0, 1, &s_out_srv);
	ctx->RSSetState(s_rs);
	ctx->OMSetDepthStencilState(s_ds, 0);
	const float blend[4] = {};
	ctx->OMSetBlendState(s_bs, blend, 0xffffffff);
	ctx->Draw(3, 0);
	ID3DShaderResourceView* no_srv = nullptr;
	ctx->PSSetShaderResources(0, 1, &no_srv);
	ID3DRenderTargetView* no_rtv = nullptr;
	ctx->OMSetRenderTargets(1, &no_rtv, nullptr);
	RCache.OnFrameEnd();
}
}

#else // DX11 builds: no ray tracing

namespace rtx
{
void frame(CRenderTarget*) {}
void hud_begin() {}
void hud_add(dxRender_Visual*, const Fmatrix*) {}
void scene_update(CRenderTarget*) {}
void prepare_lights() {}
bool restir_di(CRenderTarget*) { return false; }
void restir_apply(CRenderTarget*) {}
bool restir_active() { return false; }
bool light_covered_by_restir(light*) { return false; }
void sun_shadows(CRenderTarget*) {}
void gi_frame(CRenderTarget*) {}
bool gi_active() { return false; }
void set_gi_combine_constants() {}
bool sun_active() { return false; }
bool sun_sigma_active() { return false; }
bool patch_sun_shader(LPCSTR, LPCSTR, u32, xr_string&) { return false; }
bool sun_will_run() { return false; }
bool lights_will_run() { return false; }
bool ao_will_run() { return false; }
bool gi_will_run() { return false; }
bool refl_will_run() { return false; }
bool refl_active() { return false; }
bool reflections(CRenderTarget*) { return false; }
bool ao_active() { return false; }
bool sun_vol_active() { return false; }
bool fog_active() { return false; }
bool fog_shafts_active() { return false; }
void fog_volume(CRenderTarget*) {}
bool patch_fog_shader(LPCSTR, LPCSTR, u32, xr_string&) { return false; }
bool patch_fog_users(LPCSTR, xr_string&) { return false; }
bool patch_lmodel_shader(LPCSTR, LPCSTR, u32, xr_string&) { return false; }
void sun_volume(CRenderTarget*) {}
void sun_volume_bind(ShaderElement*) {}
void sun_volume_constants() {}
bool patch_sun_vol_shader(LPCSTR, LPCSTR, u32, xr_string&) { return false; }
bool ao(CRenderTarget*) { return false; }
bool gip(CRenderTarget*) { return false; }
bool rr_guides(CRenderTarget*) { return false; }
bool primary_hits(CRenderTarget*) { return false; }
void mat_mark() {}
void mat_edit(LPCSTR) {}
LPCSTR mat_mark_last() { return ""; }
bool materials(CRenderTarget*) { return false; }
bool material_active() { return false; }
Fvector4 material_constants() { Fvector4 c; c.set(0,0,0,0); return c; }
bool patch_material_shader(LPCSTR,LPCSTR,u32,xr_string&) { return false; }
LPCSTR shader_patch_stamp() { return ""; }
bool rr_get_guides(ID3DResource*& a, ID3DResource*& b, ID3DResource*& c) { a = b = c = nullptr; return false; }
bool gip_active() { return false; }
bool hud_gi(CRenderTarget*) { return false; }
bool hud_gi_active() { return false; }
bool rain_exposure(CRenderTarget*) { return false; }
bool rain_active() { return false; }
bool patch_rain_shader(LPCSTR, LPCSTR, u32, xr_string&) { return false; }
bool patch_particle_shader(LPCSTR, LPCSTR, u32, xr_string&) { return false; }
void part_lights(CRenderTarget*) {}
bool part_lights_active() { return false; }
void particle_frame_constants(Fvector4& v0, Fvector4& v1, Fvector4& v2, Fvector4& v3, Fvector4& v4, Fvector4& v5, Fvector4& v6)
{
	v0.set(0, 0, 0, 0); v1.set(0, 0, 0, 0); v2.set(0, 1, 0, 0); v3.set(0, 0, 0, 0);
	v4.set(0, 0, 0, 0); v5.set(0, 0, 0, 0); v6.set(0, 0, 0, 0);
}
void water_reset() {}
bool water_begin(CRenderTarget*) { return false; }
bool water_trace(CRenderTarget*) { return false; }
Fvector4 water_constants() { Fvector4 c; c.set(0.f, 1.f, 2.f, 0.f); return c; }
bool patch_water_shader(LPCSTR, LPCSTR, u32, xr_string&) { return false; }
bool patch_light_shader(LPCSTR, LPCSTR, u32, xr_string&) { return false; }
void light_shadows(xr_vector<light*>&, const xr_vector<light*>&, const xr_vector<light*>&) {}
bool light_trace(light*) { return false; }
bool light_skip_smap(light*) { return false; }
bool fog_light_replaced(light*) { return false; }
bool light_mask(light*) { return false; }
bool patch_combine_shader(LPCSTR, LPCSTR, u32, xr_string&) { return false; }
void level_loaded() {}
void level_unload() {}
void rebuild() {}
void reload_shaders() {}
void stats() {}
void mat_dump() {}
void mat_reload() {}
void release() {}
}

#endif
