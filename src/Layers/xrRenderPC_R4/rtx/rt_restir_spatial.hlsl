// RTX: ReSTIR DI spatial reuse (Guide Balanced: 2 samples @ 24 px, 8 disocclusion boost, Pairwise MIS, optional RT bias).
#include "rt_restir_common.hlsli"

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= g_width || id.y >= g_height)
		return;
	const uint pix_idx = id.y * g_width + id.x;
	RWStructuredBuffer<ReSTIRReservoir> res_out = ResourceDescriptorHeap[g_res_uav];
	StructuredBuffer<ReSTIRReservoir> res_in = ResourceDescriptorHeap[g_res_srv];

	RestirSurf rs;
	if (!restir_load_surface(id.xy, rs))
	{
		res_out[pix_idx] = restir_empty();
		return;
	}

	ReSTIRReservoir center = res_in[pix_idx];
	if (g_gi_lights_srv == 0xFFFFFFFFu || g_lights_total_count == 0u || g_spec_srv == 0xFFFFFFFFu)
	{
		res_out[pix_idx] = center;
		return;
	}
	StructuredBuffer<GILight> lights = ResourceDescriptorHeap[g_gi_lights_srv];
	Texture2D<uint2> surf_in = ResourceDescriptorHeap[g_spec_srv];
	const RestirSurfHist cur_sh = restir_unpack_surf(surf_in[id.xy]);

	const uint iter = (g_flags >> 16u) & 15u;
	const bool rt_bias = (g_flags & (1u << 21u)) != 0u;
	uint rng = rt_pcg(id.x * 73856093u ^ id.y * 19349663u ^ (g_frame * 29u + iter * 997u) * 83492791u);

	// Guide §2 Balanced: radius 24 px, 2 stable samples / 8 disocclusion boost samples
	const float radius = 24.0f;
	const int2 dim = int2(g_width, g_height);
	const uint req_samples = cur_sh.temporal_ok ? 2u : 8u;
	rng = rt_pcg(rng);
	const float base_ang = 2.0f * RT_PI * (float(rng & 0xFFFFFFu) * (1.0f / 16777216.0f));
	const float ang_step = (2.0f * RT_PI) / float(req_samples);

	ReSTIRReservoir nrs[8];
	float3 n_pos[8];
	float3 n_N[8];
	uint K = 0u;

	for (uint s = 0u; s < 8u; ++s)
	{
		if (s >= req_samples)
			break;
		rng = rt_pcg(rng);
		const float jit = float(rng & 0xFFFFFFu) * (1.0f / 16777216.0f);
		rng = rt_pcg(rng);
		const float u2 = float(rng & 0xFFFFFFu) * (1.0f / 16777216.0f);
		const float ang = base_ang + (float(s) + jit * 0.85f) * ang_step;
		const float rad = max(1.0f, radius * sqrt(u2));
		float sa, ca;
		sincos(ang, sa, ca);
		const int2 np = clamp(int2(id.xy) + int2(round(float2(ca, sa) * rad)), int2(0, 0), dim - 1);
		if (all(np == int2(id.xy)))
			continue;

		const RestirSurfHist nh = restir_unpack_surf(surf_in[np]);
		if (!restir_surf_compatible(rs, nh, rs.depth))
			continue;

		nrs[K] = res_in[uint(np.y) * g_width + uint(np.x)];
		n_pos[K] = restir_world_pos(uint2(np), nh.depth);
		n_N[K] = nh.N;
		++K;
	}

	if (K == 0u)
	{
		center.M = min(center.M, 16.0f);
		res_out[pix_idx] = center;
		return;
	}

	const float c_M = clamp(center.M, 1.0f, 16.0f);
	const float inv_K = 1.0f / float(K);
	const bool center_valid = (center.light_idx != 0xFFFFFFFFu && center.light_idx < g_lights_total_count &&
	                           center.p_hat > 0.0f && center.w_sum > 0.0f && isfinite(center.w_sum));
	GILight cL = (GILight)0;
	if (center_valid)
		cL = lights[g_gi_lights_base + center.light_idx];

	ReSTIRReservoir comb = restir_empty();
	float m_c = 0.0f;
	float M_sum = c_M;

	for (uint j = 0u; j < K; ++j)
	{
		const ReSTIRReservoir nr = nrs[j];
		const float n_M = clamp(nr.M, 1.0f, 16.0f);
		M_sum += n_M;

		if (center_valid)
		{
			float p_j_of_c = restir_eval_p_hat_ex(rs, n_pos[j], n_N[j], cL, center.sample_pos, center.packed_rad, 0.0f);
			if (rt_bias && p_j_of_c > 0.0f)
			{
				RestirSurf nsurf = rs;
				nsurf.pos = n_pos[j];
				nsurf.N = n_N[j];
				nsurf.V = normalize(g_cam_pos - n_pos[j]);
				if (restir_trace_vis(nsurf, cL, center.sample_pos, rng) <= 0.5f)
					p_j_of_c = 0.0f;
			}
			m_c += inv_K * ((c_M * center.p_hat) / max(c_M * center.p_hat + float(K) * n_M * p_j_of_c, 1e-6f));
		}

		if (nr.light_idx != 0xFFFFFFFFu && nr.light_idx < g_lights_total_count && nr.M > 0.0f && nr.w_sum > 0.0f && nr.p_hat > 0.0f && isfinite(nr.w_sum))
		{
			const GILight nL = lights[g_gi_lights_base + nr.light_idx];
			float p_c_of_j = restir_eval_p_hat(rs, nL, nr.sample_pos, nr.packed_rad, 0.0f);
			if (rt_bias && p_c_of_j > 0.0f && restir_trace_vis(rs, nL, nr.sample_pos, rng) <= 0.5f)
				p_c_of_j = 0.0f;
			if (p_c_of_j > 0.0f)
			{
				const float m_j = inv_K * ((n_M * nr.p_hat) / max(n_M * nr.p_hat + (c_M * inv_K) * p_c_of_j, 1e-6f));
				const float w_j = m_j * p_c_of_j * nr.w_sum;
				if (w_j > 0.0f)
					restir_update(comb, nr.light_idx, nr.sample_pos, nr.packed_rad, p_c_of_j, w_j, rng);
			}
		}
	}

	if (center_valid && m_c > 0.0f)
		restir_update(comb, center.light_idx, center.sample_pos, center.packed_rad, center.p_hat, m_c * center.p_hat * center.w_sum, rng);

	comb.M = min(M_sum, 16.0f);
	if (comb.light_idx != 0xFFFFFFFFu && comb.p_hat > 0.0f && isfinite(comb.w_sum) && comb.w_sum > 0.0f)
		comb.w_sum = comb.w_sum / comb.p_hat;
	else
	{
		comb.light_idx = 0xFFFFFFFFu;
		comb.w_sum = 0.0f;
		comb.p_hat = 0.0f;
	}
	res_out[pix_idx] = comb;
}
