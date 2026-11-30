// RTX: guide buffers of DLSS Ray Reconstruction from the raster G-buffer, cs_6_6, render resolution (DLSS-RR Integration
// Guide 3.4): diffuse albedo (linear), specular albedo (average reflectance for the view, env BRDF approximation),
// world normal + linear roughness (packed: InRoughnessMode packed). Material decode as the RT reflections read GAMMA's
// G-buffer (rt_eval_refl_surf, rt_char_params of Atmospherics). Sky: albedo 0.5, specular 0, normal 0, roughness 0.

#include "rt_common.hlsli"

Texture2D<float4> g_position : register(t1);

cbuffer Constants : register(b0)
{
	uint g_w;            // 0
	uint g_h;            // 1
	uint g_albedo_srv;   // 2: G-buffer albedo (rgb sRGB, a gloss)
	uint g_mv_srv;       // 3: SSS motion vectors (z > 0.5 HUD), 0xFFFFFFFF none
	uint g_diff_uav;     // 4
	uint g_spec_uav;     // 5
	uint g_nrm_uav;      // 6
	float g_max_dist;    // 7
	float g_world_smooth;// 8
	float g_wpn_smooth;  // 9
	float g_pad0;        // 10
	float g_pad1;        // 11
	float4 g_v2w0;       // 12..15: view -> world rotation rows (X-Ray row vectors: n_w = n_v * M)
	float4 g_v2w1;       // 16..19
	float4 g_v2w2;       // 20..23
};

// Karis, "Physically Based Shading on Mobile": split-sum env BRDF fit
float2 rr_env_brdf(float NoV, float rough)
{
	const float4 c0 = float4(-1.0f, -0.0275f, -0.572f, 0.022f);
	const float4 c1 = float4(1.0f, 0.0425f, 1.04f, -0.04f);
	const float4 r = rough * c0 + c1;
	const float a004 = min(r.x * r.x, exp2(-9.28f * NoV)) * r.x + r.y;
	return float2(-1.04f, 1.04f) * a004 + r.zw;
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= g_w || id.y >= g_h)
		return;
	RWTexture2D<float4> diff_out = ResourceDescriptorHeap[g_diff_uav];
	RWTexture2D<float4> spec_out = ResourceDescriptorHeap[g_spec_uav];
	RWTexture2D<float4> nrm_out = ResourceDescriptorHeap[g_nrm_uav];

	const float4 gb = g_position[id.xy];
	const float depth = gb.z;
	if (!(depth > 0.01f) || depth > g_max_dist)
	{
		diff_out[id.xy] = float4(0.5f, 0.5f, 0.5f, 1.0f);
		spec_out[id.xy] = 0.0f;
		nrm_out[id.xy] = 0.0f;
		return;
	}

	Texture2D<float4> albedo_tex = ResourceDescriptorHeap[g_albedo_srv];
	const float4 ag = albedo_tex[id.xy];
	const float3 albedo = rt_srgb_to_linear(saturate(ag.rgb));
	const float gloss = saturate(ag.a);
	bool mv_hud = false;
	if (g_mv_srv != 0xFFFFFFFFu)
	{
		Texture2D<float4> mv_tex = ResourceDescriptorHeap[g_mv_srv];
		mv_hud = mv_tex[id.xy].z > 0.5f;
	}

	const float3 nv = rt_unpack_gbuf_normal(gb.xy);
	const float3 nw = normalize(nv.x * g_v2w0.xyz + nv.y * g_v2w1.xyz + nv.z * g_v2w2.xyz);
	// N.V: the view space camera looks down +z; the perspective's angle is left out (a guide, not shading)
	const float NoV = max(saturate(-nv.z), 0.05f);

	const RTReflSurf s = rt_eval_refl_surf(gloss, gb.w, mv_hud, g_world_smooth, g_wpn_smooth);
	const float mtl = rt_unpack_mtl(gb.w);
	const bool m_terrain = abs(mtl - 1.333333f) <= 0.020f;
	const bool m_flora = (!m_terrain) && (abs(mtl - 1.161290f) <= 0.020f);
	float rough = s.skip ? 0.6f : s.rough;
	float3 f0 = m_flora ? 0.035f.xxx : 0.04f.xxx;
	float metal = 0.0f;
	if (!m_flora && !m_terrain && !s.is_hud)
	{
		const float g_pbr = rt_gloss_curve_split(gloss, 2.2f, 0.40f);
		const float rough_pow = 0.5f / max(0.05f, 1.0f - saturate(g_wetness));
		float r_unused, f0_base;
		rt_char_params(g_pbr, mtl, rough_pow, r_unused, f0_base, metal);
		f0 = lerp(f0_base.xxx, albedo, saturate(metal));
	}
	const float2 ab = rr_env_brdf(NoV, rough);
	diff_out[id.xy] = float4(albedo * (1.0f - saturate(metal)), 1.0f);
	spec_out[id.xy] = float4(saturate(f0 * ab.x + ab.y), 1.0f);
	nrm_out[id.xy] = float4(nw, rough);
}
