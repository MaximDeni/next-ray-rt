// RTX: ray traced fog in place of the SSS fog (cs_6_6). One thread per column of the camera-aligned grid 
// (320x180, 64 exponential slices 0.5..200 m) marches front to back.
// Amount: the weather's. The opacity of each slice is the increment of the SSS formula (vanilla distance fog + height
// fog, screenspace_fog.h) between its ends, so the visibility distance does not change.
// Light: the fog's own, not the weather's flat fog_color. Each slice scatters toward the camera
//   - the sun (linear, as the RT shading uses it) where the visibility grid sees it, with a Henyey-Greenstein
//     forward lobe (glow around the sun, houses and trees cut it),
//   - the light around the point from the DDGI probes (sky they see, its occlusion under crowns and roofs, the bounce
//     off lit walls), or the sky irradiance where the probes are off,
// tinted by the hue of the weather's fog colour (rt_fog_tint). Output (linear): rgb = light scattered toward the camera
// up to the slice's far end (premultiplied), a = transmittance. The resolve decodes the caller's HDR,
// composes scene*T+S in linear space and encodes it for the existing tonemap.

#include "rt_common.hlsli"
#include "NRD.hlsli"
#include "rt_fog_transport.hlsli"

RWTexture2D<float4> g_out : register(u0);

cbuffer Constants : register(b0)
{
	row_major float4x4 g_inv_view_proj;
	float3 g_cam_pos;
	float g_max_dist;
	uint g_width;
	uint g_height;
	uint g_frame;
	uint g_mask;
	float3 g_cam_dir;
	uint g_haze_uav;      // $user$rtx_haze UAV (heap index): the sun shafts' integrals, 0xFFFFFFFF none
	float4 g_fog_params;  // vanilla: x -near/(far-near), w 1/(far-near)
	float3 g_fog_color;   // weather fog colour (as the raster blends it)
	uint g_vis_srv;       // $user$rtx_vol atlas (sun visibility)
	float3 g_ssfx_fog;    // RTX: x rt_fog_density (no SSS height fog any more), yz unused
	float g_sun_mul;      // rt_fog_sun: strength of the sunlight in the fog
	uint g_local_srv; uint g_local_nrd_srv; uint g_far_uav;
	float g_tint;         // rt_fog_tint: how much of the weather fog colour's hue tints the fog (0..1)
	float g_bright;       // rt_fog_bright: overall brightness of the fog's light
};

static const uint kVolX = 320u;
static const uint kVolY = 180u;
static const uint kVolZ = 64u;
static const uint kVolTiles = 8u;
static const float kVolNear = 0.5f;
static const float kVolFar = 200.0f;

float vol_slice_dist(float s)
{
	return kVolNear * exp2(s / float(kVolZ) * log2(kVolFar / kVolNear));
}


// RTX: sun visibility stays at 160x90; sample it in normalized tile coordinates.
float sun_vis(Texture2D<float> tex, uint z, int2 cell)
{
	float2 uv = (clamp(float2(cell) + 0.5f, 1.f, float2(kVolX,kVolY)-1.f)) / float2(kVolX,kVolY);
	return tex.SampleLevel(g_smp_linear, (float2(z % 8u,z / 8u) + uv) / 8.f, 0);
}

// RTX: the sky the medium is lit by, as Atmospherics colours its fog (combine_1.ps get_fog_color, frog_blur):
// the visible sky texture in this direction, its skybox projection (cube-normalized, y remapped), mip 8, sky_color
// without sky2's 1.525 gain. A fully fogged distance then dissolves into the sky behind it.
float3 fog_sky_color(float3 dir) { return rt_sky_visible(dir, 8.0f, 1.0f / 1.525f); } // RTX: Atmospherics fog colour

// RTX: the medium is lit by the whole sky, not by the patch right behind the object: in dense fog a tree half
// hidden by fog took the colour of the bright horizon behind it and read as see-through (psi storm). Mean of the visible
// sky over the upper hemisphere (zenith, two rings), one colour for the frame, like GAMMA's flat fog_color.
float3 fog_sky_mean()
{
	float3 sum = fog_sky_color(float3(0.0f, 1.0f, 0.0f));
	[unroll] for (uint i = 0u; i < 8u; ++i)
	{
		float s, c;
		sincos(float(i) * 0.785398f, s, c);
		sum += fog_sky_color(normalize(float3(c, 0.05f, s))) + fog_sky_color(normalize(float3(c, 0.6f, s)));
	}
	return sum / 17.0f;
}

// one colour for the frame, computed once per group (thread 0) instead of in each of the 57 600 columns
groupshared float3 gs_fog_sky;
groupshared float3 gs_sky_ambient;

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID, uint gi : SV_GroupIndex)
{
	if (gi == 0u)
	{
		gs_fog_sky = fog_sky_mean();
		gs_sky_ambient = 0.5f * (rt_sky_irradiance(float3(0, 1, 0)) + rt_sky_irradiance(float3(0, -1, 0)));
	}
	GroupMemoryBarrierWithGroupSync();
	if (id.x >= kVolX || id.y >= kVolY)
		return;

	const float2 uv = (float2(id.xy) + 0.5f) / float2(kVolX, kVolY);
	const float2 ndc = uv * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f);
	const float4 fp = mul(float4(ndc, 1.0f, 1.0f), g_inv_view_proj);
	const float3 dir = normalize(fp.xyz / fp.w - g_cam_pos);

	// RTX: use the same solid-angle normalization for the sun/moon and local incident lights.
	const float g = fog_fix(0u) ? fog_medium_g() : 0.5f;
	const float cos_t = dot(g_to_sun, dir);
	const float phase = fog_phase(cos_t,g);
	const float3 sun_in = g_sun_color_lin * (g_sun_mul * phase * (fog_fix(0u)?RT_PI:1.f));
	// the weather's fog colour gives the hue only
	const float3 fog_lin = rt_srgb_to_linear(g_fog_color);
	const float3 hue = fog_lin / max(dot(fog_lin, float3(0.2126f, 0.7152f, 0.0722f)), 1e-3f);
	const float3 tint = lerp(1.0f, min(hue, 4.0f), saturate(g_tint)) * g_bright;
	float3 amb = 0.0f;
	const float3 sky_ambient = gs_sky_ambient;
	// RTX: the medium's sky light is the visible sky in this direction (Atmospherics); the probes give only how much
	// of it reaches the point (occlusion under roofs and crowns), not its brightness: the ambient cubemap they are lit
	// by is far brighter than the visible sky, which painted fully fogged distance brighter than the sky behind it
	const float3 fog_sky = gs_fog_sky;
	const float sky_ambient_lum = max(dot(sky_ambient, float3(0.2126f, 0.7152f, 0.0722f)), 1e-5f);

	Texture2D<float> vis_tex = ResourceDescriptorHeap[g_vis_srv];
	const bool haze_on = g_haze_uav != 0xFFFFFFFFu;
	// Sun shafts of clear air (Atmospherics accum_volumetric_sun.ps), integrated here along the same column: its reach
	// (gate by the weather's fog distance), its extinction (SIGMA_T) and its shadow-edge weighting (vmin/vmax of the
	// neighbours, EDGE_FLOOR/SENS/HARDNESS). x = lit integral, y = edge-weighted integral, both with the step length
	// in them; the patched shader turns them into colour with Atmospherics' phase, colour and weather gain.
	const float fog_full = (1.0f - g_fog_params.x) / max(g_fog_params.w, 1e-5f);
	const float clearing = smoothstep(450.0f, 600.0f, fog_full);
	const float gate = clamp(min(fog_full * 0.9f, lerp(140.0f, 50.0f, clearing)), 60.0f, 140.0f);
	const float sigma = 0.036f;
	float h_scat = 0.0f, h_edge = 0.0f, h_trans = 1.0f, d0 = 0.0f;
	float3 scat = 0.0f;
	float trans = 1.0f;
	for (uint z = 0u; z < kVolZ; ++z)
	{
		const float d1 = vol_slice_dist(float(z + 1u));
		const float dm = vol_slice_dist(float(z) + 0.5f);
		// RTX: opacity of this slice from the medium's own density (rt_fog_math.hlsli)
		const float alpha = 1.0f - exp(-fog_tau_segment(d0, d1, g_cam_pos.y + dir.y * d0, g_cam_pos.y + dir.y * d1, g_fog_params.x, g_fog_params.w, g_ssfx_fog.x));

		const uint2 tile = uint2(z % kVolTiles, z / kVolTiles) * uint2(kVolX, kVolY);
		const float vis = sun_vis(vis_tex, z, int2(id.xy));
		// light around the point (an isotropic medium sees the mean over the sphere: half up, half down), every 4th slice
		if ((z & 3u) == 0u)
		{
			const float3 pm = g_cam_pos + dir * vol_slice_dist(float(z) + 2.0f);
			if (g_gi_enabled != 0u)
				amb = 0.5f * (rt_gi_irradiance(pm, float3(0, 1, 0), -dir) + rt_gi_irradiance(pm, float3(0, -1, 0), -dir));
			else
				amb = sky_ambient;
		}
		float3 ambient=amb;
		// The probe lookup clamps to boundary probes outside its cage. Do not extrude those moving values to infinity.
		if (fog_fix(5u))
		{
			float3 pm=g_cam_pos+dir*dm;
			float coverage=rt_gi_cascade_blend(pm,g_gi_cam,kGI1Dims,g_gi_spacing1);
			ambient=lerp(sky_ambient,amb,g_gi_enabled!=0u?coverage:0.f);
		}
		const float occl = saturate(dot(ambient, float3(0.2126f, 0.7152f, 0.0722f)) / sky_ambient_lum);
		float3 light = sun_in * vis * tint + fog_sky * occl * g_bright;
		if(fog_debug()>=3u && fog_debug()<=6u) light=0.f;

		// RTX: integrate local sources and their weak clear-air haze in the same medium.
		float4 local = 0.f;
		if (g_local_srv != 0xFFFFFFFFu)
		{
			Texture2D<float4> lt = ResourceDescriptorHeap[g_local_srv];
			local = lt.Load(int3(tile + id.xy, 0));
			if (g_local_nrd_srv != 0xFFFFFFFFu && fog_debug()==0u)
			{
				Texture2D<float4> filtered = ResourceDescriptorHeap[g_local_nrd_srv];
				local.rgb = max(REBLUR_BackEnd_UnpackRadianceAndNormHitDist(filtered.Load(int3(tile+id.xy,0))).rgb,0.f);
			}

		}
		const float ds_local = d1 - d0;
		// RTX: extinction is weather + fixed weak haze, independent of light count, colour and switches.
		// RTX: + rt_fog_haze (g_ssfx_fog.y, 1/m): clear-air aerial perspective the light weathers lacked
		const float tau = -log(max(1.f - alpha, 1e-4f)) + (kFogClearAirSigma + max(g_ssfx_fog.y, 0.0f)) * ds_local;
		if(fog_debug()>=4u && fog_debug()<=6u) local.rgb*=tau/max(ds_local,1e-6f);
		float3 q=light*tau*kFogScatteringAlbedo+local.rgb*ds_local;
		float4 integrated=fog_append(float4(scat,trans),tau/max(ds_local,1e-6f),q/max(ds_local,1e-6f),ds_local);
		scat=integrated.rgb;trans=integrated.a;
		g_out[tile + id.xy] = float4(scat, trans);
		if (z == kVolZ-1u)
		{
			// RTX: direct source function at the boundary, stable even when prefix deltas quantize to zero.
			RWTexture2D<float4> far_field = ResourceDescriptorHeap[g_far_uav];
			// RTX: beyond the grid the medium belongs to the sky (research G 3.2): a distant object fully hidden by fog
			// dissolves into the visible sky in that direction (the sky texture, not the ambient cubemap), not into the last slice's sun-scattered light (that painted the
			// far tree line brighter than the sky behind it at sunset)
			far_field[id.xy] = float4(fog_sky * g_bright, tau/ds_local);
		}


		if (haze_on)
		{
			const float ds = d1 - d0;
			const float w = 1.0f - smoothstep(gate * 0.6f, gate, dm);
			const int2 c = int2(id.xy);
			const float v1 = sun_vis(vis_tex, z, c + int2(2, 0));
			const float v2 = sun_vis(vis_tex, z, c - int2(2, 0));
			const float v3 = sun_vis(vis_tex, z, c + int2(0, 2));
			const float v4 = sun_vis(vis_tex, z, c - int2(0, 2));
			const float vmin = min(min(v1, v2), min(min(v3, v4), vis));
			const float vmax = max(max(v1, v2), max(max(v3, v4), vis));
			float e = saturate((vmax - vmin - 0.9f) * 1.15f);
			e *= lerp(1.0f, smoothstep(0.55f, 0.85f, vmax) * (1.0f - smoothstep(0.15f, 0.45f, vmin)), 0.8f);
			h_scat += vis * h_trans * w * ds;
			h_edge += vis * e * h_trans * w * ds;
			h_trans *= exp(-sigma * ds);
			RWTexture2D<float2> haze = ResourceDescriptorHeap[g_haze_uav];
			haze[tile + id.xy] = float2(h_scat, h_edge);
		}
		d0 = d1;
	}
}
