// RTX: indirect RT light for HUD hands and weapon (cs_6_6): reconstructs HUD world ray via HUD projection,
// places sample point at camera + 8 cm along world normal (outside TLAS HUD self-shadow), queries DDGI and SHaRC
// hash cache without tracing new rays, and temporally smooths via motion vectors into $user$rtx_hud_gi.

#define SHARC_UPDATE 0
#define SHARC_QUERY 1
#include "rt_gip_common.hlsli"

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= g_width || id.y >= g_height)
		return;

	RWTexture2D<float4> out_hist = ResourceDescriptorHeap[g_out_uav];
	RWTexture2D<float4> out_tex = ResourceDescriptorHeap[g_aux1];

	const float4 gb = g_position[id.xy];
	const float depth = gb.z;
	bool is_hud = false;
	float2 mv_xy = 0.0f;
	if (depth > 0.01f && depth <= g_max_dist)
	{
		const float mtl = rt_unpack_mtl(gb.w);
		const bool m_terrain = abs(mtl - 1.333333f) <= 0.020f;
		const bool m_flora = (!m_terrain) && (abs(mtl - 1.161290f) <= 0.020f);
		bool mv_hud = false;
		if (g_scale != 0u)
		{
			Texture2D<float4> mv_tex = ResourceDescriptorHeap[g_bounces];
			const float4 mv = mv_tex[id.xy];
			mv_xy = mv.xy;
			mv_hud = mv.z > 0.5f;
		}
		is_hud = mv_hud || (!m_terrain && !m_flora && mtl > 1.180f);
	}

	if (!is_hud)
	{
		out_hist[id.xy] = 0.0f;
		out_tex[id.xy] = 0.0f;
		return;
	}

	// HUD depth/normal are in HUD projection (its own FOV/near): rescale NDC to world projection before unprojecting
	float2 ndc = (float2(id.xy) + 0.5f) / float2(g_width, g_height) * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f);
	const float2 hud_scale = float2(g_gi_sky, g_terrain_high_dist);
	if (all(hud_scale > 0.0f))
		ndc *= hud_scale;
	const float4 far_pt = mul(float4(ndc, 1.0f, 1.0f), g_inv_view_proj);
	const float3 cam_ray = normalize(far_pt.xyz / far_pt.w - g_cam_pos);
	const float3 nv = rt_unpack_gbuf_normal(gb.xy);
	const float3 nw = gip_view_to_world(nv);

	// Place sample point near camera shifted ~8 cm along normal (HUD is excluded from GI rays so no self-occlusion)
	const float3 pos_w = g_cam_pos + nw * 0.08f;

	float3 irr = (g_aux2 != 0u) ? rt_gi_irradiance(pos_w, nw, -cam_ray) : 0.0f;
	if (g_mask != 0u)
	{
		SharcParameters params = gip_sharc_params();
		SharcHitData hit;
		hit.positionWorld = pos_w;
		hit.normalWorld = nw;
		hit.emissive = 0.0f;
		float3 sharc_irr = 0.0f;
		if (SharcGetCachedRadiance(params, hit, sharc_irr, false))
		{
			const float3 s_scaled = max(sharc_irr, 0.0f) * g_gi_intensity;
			irr = (g_aux2 != 0u) ? lerp(irr, s_scaled, 0.5f) : s_scaled;
		}
	}

	float3 out_irr = max(irr, 0.0f);
	if (g_gi_bounce < 0.5f)
	{
		const float2 uv = (float2(id.xy) + 0.5f) / float2(g_width, g_height);
		const float2 prev_uv = uv - mv_xy;
		if (all(prev_uv >= 0.0f) && all(prev_uv < 1.0f))
		{
			Texture2D<float4> prev_tex = ResourceDescriptorHeap[g_aux0];
			const float4 prev = prev_tex.SampleLevel(g_smp_linear, prev_uv, 0);
			if (prev.a > 0.5f)
				out_irr = lerp(prev.rgb, out_irr, 0.15f);
		}
	}

	const float4 res = float4(out_irr, 1.0f);
	out_hist[id.xy] = res;
	out_tex[id.xy] = res;
}
