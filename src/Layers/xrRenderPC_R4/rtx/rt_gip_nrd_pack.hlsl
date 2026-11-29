// RTX: inputs of NVIDIA NRD REBLUR_DIFFUSE for the per-pixel indirect diffuse (cs_6_6), at the trace resolution:
// IN_DIFF_RADIANCE_HITDIST (radiance + normalized hit distance), IN_VIEWZ, IN_NORMAL_ROUGHNESS (world normal, roughness 1,
// material 1 for grass and leaves = CommonSettings::strandMaterialID). A pixel without GI (sky, HUD) gets a viewZ beyond
// the denoising range, which NRD skips. IN_MV is a copy of the SSS motion vectors: REBLUR writes into IN_MV.

#include "rt_common.hlsli"
#include "NRD.hlsli"

Texture2D<float4> g_position : register(t1);

cbuffer Constants : register(b0)
{
	row_major float3x4 g_view; // 0..11: view-space -> world rotation rows (xyz)
	uint g_w;                  // 12
	uint g_h;                  // 13
	uint g_raw_srv;            // 14: rt_gip output (rgb radiance, a hit distance, a < 0 without GI)
	uint g_rad_uav;            // 15
	uint g_viewz_uav;          // 16
	uint g_norm_uav;           // 17
	float g_max_dist;          // 18
	float g_hit_a;             // 19: ReblurHitDistanceParameters
	float g_hit_b;             // 20
	float g_hit_c;             // 21
	uint g_mv_srv;             // 22: SSS motion vectors, 0xFFFFFFFF without
	uint g_mv_uav;             // 23: NRD's own copy (REBLUR writes IN_MV)
	uint g_scale;              // 24: trace pixel step (1 full, 2 half)
	uint g_full_w;             // 25
	uint g_full_h;             // 26
};

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= g_w || id.y >= g_h)
		return;
	Texture2D<float4> raw_tex = ResourceDescriptorHeap[g_raw_srv];
	RWTexture2D<float4> out_rad = ResourceDescriptorHeap[g_rad_uav];
	RWTexture2D<float> out_viewz = ResourceDescriptorHeap[g_viewz_uav];
	RWTexture2D<float4> out_norm = ResourceDescriptorHeap[g_norm_uav];
	RWTexture2D<float4> out_mv = ResourceDescriptorHeap[g_mv_uav];
	const uint2 full_xy = min(id.xy * g_scale, uint2(g_full_w - 1u, g_full_h - 1u)); // the pixel rt_gip traced from
	float4 mv = 0.0f;
	if (g_mv_srv != 0xFFFFFFFFu)
	{
		Texture2D<float4> mv_tex = ResourceDescriptorHeap[g_mv_srv];
		mv = float4(mv_tex[full_xy].xy, 0.0f, 0.0f);
	}
	out_mv[id.xy] = mv;

	const float4 gb = g_position[full_xy];
	const float depth = gb.z;
	const float4 raw = raw_tex[id.xy];
	if (!(depth > 0.01f) || depth > g_max_dist || raw.a < 0.0f)
	{
		out_viewz[id.xy] = NRD_FP16_MAX;
		out_norm[id.xy] = float4(0.5f, 0.5f, 0.5f, 1.0f);
		out_rad[id.xy] = 0.0f;
		return;
	}
	const float mtl = rt_unpack_mtl(gb.w);
	const bool m_terrain = abs(mtl - 1.333333f) <= 0.020f;
	const bool m_flora = (!m_terrain) && (abs(mtl - 1.161290f) <= 0.020f);
	float3 nv = rt_unpack_gbuf_normal(gb.xy);
	if (nv.z > 0.0f)
		nv = -nv; // face the camera (view space: +z forward), as the GI shading does for two-sided meshes
	const float3 n = normalize(mul((float3x3)g_view, nv));

	out_viewz[id.xy] = depth;
	out_norm[id.xy] = NRD_FrontEnd_PackNormalAndRoughness(n, 1.0f, m_flora ? 1.0f : 0.0f);
	const float nhd = REBLUR_FrontEnd_GetNormHitDist(raw.a, depth, float3(g_hit_a, g_hit_b, g_hit_c), 1.0f);
	out_rad[id.xy] = REBLUR_FrontEnd_PackRadianceAndNormHitDist(raw.rgb, nhd, true);
}
