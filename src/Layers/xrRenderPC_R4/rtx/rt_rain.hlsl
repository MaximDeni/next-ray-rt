// RTX: 1/4-res ray-traced rain sky exposure replacing the raster orthographic rain shadow map (cs_6_6).
// 1 ray/px along wind-tilted sky vertical against static + trees + dynamic geometry (no grass, no HUD),
// with motion-vector temporal accumulation and smooth wetting/drying response.

#include "rt_gip_common.hlsli"

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= g_width || id.y >= g_height)
		return;

	RWTexture2D<float4> out_hist = ResourceDescriptorHeap[g_out_uav];
	RWTexture2D<float4> out_tex = ResourceDescriptorHeap[g_aux1];

	// Pick a valid non-sky, non-HUD sample from the 2x2 full-res block
	const uint2 base_px = id.xy * 2u;
	uint2 best_px = min(base_px, uint2(g_full_w - 1u, g_full_h - 1u));
	float4 best_gb = 0.0f;
	float2 best_mv = 0.0f;
	bool found = false;

	[unroll]
	for (uint sy = 0u; sy < 2u; ++sy)
	{
		[unroll]
		for (uint sx = 0u; sx < 2u; ++sx)
		{
			const uint2 px = min(base_px + uint2(sx, sy), uint2(g_full_w - 1u, g_full_h - 1u));
			const float4 gb = g_position[px];
			const float d = gb.z;
			if (d <= 0.01f || d > g_max_dist)
				continue;
			const float mtl = rt_unpack_mtl(gb.w);
			const bool m_terrain = abs(mtl - 1.333333f) <= 0.020f;
			const bool m_flora = (!m_terrain) && (abs(mtl - 1.161290f) <= 0.020f);
			bool is_hud = (!m_terrain && !m_flora && mtl > 1.180f);
			float2 mv_xy = 0.0f;
			if (g_scale != 0u)
			{
				Texture2D<float4> mv_tex = ResourceDescriptorHeap[g_bounces];
				const float4 mv = mv_tex[px];
				mv_xy = mv.xy;
				if (mv.z > 0.5f)
					is_hud = true;
			}
			if (is_hud)
				continue;
			if (!found)
			{
				best_px = px;
				best_gb = gb;
				best_mv = mv_xy;
				found = true;
			}
		}
	}

	if (!found)
	{
		out_hist[id.xy] = float4(1.0f, 0.0f, 0.0f, 0.0f);
		out_tex[id.xy] = float4(1.0f, 0.0f, 0.0f, 0.0f);
		return;
	}

	// Reconstruct world-space position & normal
	const float2 full_uv = (float2(best_px) + 0.5f) / float2(g_full_w, g_full_h);
	const float2 ndc = float2(full_uv.x * 2.0f - 1.0f, 1.0f - full_uv.y * 2.0f);
	const float4 far_pt = mul(float4(ndc, 1.0f, 1.0f), g_inv_view_proj);
	const float3 cam_ray = normalize(far_pt.xyz / far_pt.w - g_cam_pos);
	const float3 nv = rt_unpack_gbuf_normal(best_gb.xy);
	const float3 nw = gip_view_to_world(nv);
	const float3 wp = g_cam_pos + cam_ray * best_gb.z;
	const float cur_dist = best_gb.z;

	// Wind-tilted sky vertical + subtle sub-pixel temporal cone jitter for soft shelter edges
	const float3 wind_dir = normalize(float3(g_gi_sky, 1.0f, g_terrain_high_dist));
	uint rng = gip_hash(id.x * 1973u ^ id.y * 9277u ^ g_frame * 26699u);
	const float u1 = gip_rand(rng) * 2.0f - 1.0f;
	const float u2 = gip_rand(rng) * 2.0f - 1.0f;
	const float3 up_ref = abs(wind_dir.z) < 0.9f ? float3(0.0f, 0.0f, 1.0f) : float3(1.0f, 0.0f, 0.0f);
	const float3 tang = normalize(cross(up_ref, wind_dir));
	const float3 bitang = cross(wind_dir, tang);
	const float3 ray_dir = normalize(wind_dir + (tang * u1 + bitang * u2) * 0.025f);

	RayDesc ray;
	ray.Origin = wp + nw * 0.05f + ray_dir * 0.02f;
	ray.Direction = ray_dir;
	ray.TMin = 0.02f;
	ray.TMax = 350.0f;

	RayQuery<RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> q;
	q.TraceRayInline(g_scene, RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH, g_mask, ray);
	while (q.Proceed())
	{
		if (rt_alpha_pass(q.CandidateInstanceID(), q.CandidateGeometryIndex(),
		                  q.CandidatePrimitiveIndex(), q.CandidateTriangleBarycentrics()))
			q.CommitNonOpaqueTriangleHit();
	}
	const float exposed = (q.CommittedStatus() == COMMITTED_TRIANGLE_HIT) ? 0.0f : 1.0f;

	float res_exp = exposed;
	if (g_gi_bounce < 0.5f && g_scale != 0u)
	{
		const float2 prev_uv = full_uv - best_mv;
		if (all(prev_uv >= 0.0f) && all(prev_uv < 1.0f))
		{
			Texture2D<float4> prev_tex = ResourceDescriptorHeap[g_aux0];
			const float2 prev_fc = prev_uv * float2(g_width, g_height) - 0.5f;
			const int2 p0 = int2(floor(prev_fc));
			const float2 f = frac(prev_fc);
			float sum_e = 0.0f;
			float sum_w = 0.0f;
			[unroll]
			for (int oy = 0; oy < 2; ++oy)
			{
				[unroll]
				for (int ox = 0; ox < 2; ++ox)
				{
					const int2 sp = clamp(p0 + int2(ox, oy), int2(0, 0), int2(int(g_width) - 1, int(g_height) - 1));
					const float4 prev = prev_tex[sp];
					const float prev_d = prev.g;
					if (prev_d <= 0.01f)
						continue;
					if (abs(prev_d - cur_dist) > max(0.35f, cur_dist * 0.15f))
						continue;
					const float bw = (ox == 0 ? (1.0f - f.x) : f.x) * (oy == 0 ? (1.0f - f.y) : f.y);
					sum_e += prev.r * bw;
					sum_w += bw;
				}
			}
			if (sum_w > 0.05f)
			{
				const float prev_exp = sum_e / sum_w;
				const float dt = clamp(g_sharc_scale, 0.001f, 0.2f);
				const float tau = (exposed > prev_exp) ? 0.45f : 0.65f;
				const float alpha = max(1.0f - exp(-dt / tau), 0.04f);
				res_exp = lerp(prev_exp, exposed, alpha);
			}
		}
	}

	const float4 res = float4(res_exp, cur_dist, 0.0f, 1.0f);
	out_hist[id.xy] = res;
	out_tex[id.xy] = res;
}
