// RTX: ReSTIR DI initial candidate RIS + permutation/RT-validated temporal reuse + boiling filter.
#include "rt_restir_common.hlsli"

groupshared float gs_boil_sum[64];
groupshared uint gs_boil_cnt[64];

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID, uint gidx : SV_GroupIndex)
{
	const bool in_bounds = (id.x < g_width && id.y < g_height);
	const uint pix_idx = in_bounds ? (id.y * g_width + id.x) : 0u;
	RWStructuredBuffer<ReSTIRReservoir> res_out = ResourceDescriptorHeap[g_res_uav];
	RWTexture2D<uint2> surf_out = ResourceDescriptorHeap[g_diff_srv];

	RestirSurf rs = (RestirSurf)0;
	bool valid_surf = false;
	if (in_bounds)
		valid_surf = restir_load_surface(id.xy, rs);

	uint rng = rt_pcg(id.x * 73856093u ^ id.y * 19349663u ^ g_frame * 83492791u);

	// Locate compatible previous-frame reservoir with 2x2 permutation sampling (Wyman et al. 2021)
	bool temporal_ok = false;
	ReSTIRReservoir prev = restir_empty();
	RestirSurfHist prev_hs = (RestirSurfHist)0;
	if (valid_surf && (g_flags & 1u) == 0u && g_res_prev_srv != 0xFFFFFFFFu && g_spec_srv != 0xFFFFFFFFu && g_gi_lights_srv != 0xFFFFFFFFu)
	{
		const float2 uv = (float2(id.xy) + 0.5f) / float2(g_width, g_height);
		float2 uv_prev = float2(-1.0f, -1.0f);
		if (g_mv_srv != 0xFFFFFFFFu)
		{
			Texture2D<float4> mv_tex = ResourceDescriptorHeap[g_mv_srv];
			uv_prev = uv - mv_tex[id.xy].xy;
		}
		else
		{
			const float4 pc = mul(float4(rs.pos, 1.0f), g_prev_vp);
			if (pc.w > 0.001f)
				uv_prev = pc.xy / pc.w * float2(0.5f, -0.5f) + 0.5f;
		}
		if (all(uv_prev >= 0.0f) && all(uv_prev < 1.0f))
		{
			float expected_prev_z = rs.depth;
			if (!rs.m_hud)
			{
				const float4 pc = mul(float4(rs.pos, 1.0f), g_prev_vp);
				if (pc.w > 0.01f)
					expected_prev_z = pc.w;
			}

			Texture2D<uint2> surf_prev_tex = ResourceDescriptorHeap[g_spec_srv];
			const int2 dim = int2(g_width, g_height);
			const float2 fc = uv_prev * float2(g_width, g_height) - 0.5f;
			const int2 p_near = clamp(int2(round(fc)), int2(0, 0), dim - 1);
			static const int2 kPerm[4] = { int2(1, 0), int2(0, 1), int2(1, 1), int2(0, 0) };
			const int2 p_perm = clamp(p_near ^ kPerm[g_frame & 3u], int2(0, 0), dim - 1);

			int2 best_p = p_near;
			const RestirSurfHist hp = restir_unpack_surf(surf_prev_tex[p_perm]);
			if (restir_surf_compatible(rs, hp, expected_prev_z))
			{
				temporal_ok = true;
				best_p = p_perm;
				prev_hs = hp;
			}
			else
			{
				const RestirSurfHist h0 = restir_unpack_surf(surf_prev_tex[p_near]);
				if (restir_surf_compatible(rs, h0, expected_prev_z))
				{
					temporal_ok = true;
					prev_hs = h0;
				}
				else
				{
					const int2 p0 = int2(floor(fc));
					float best_dz = 1e9f;
					[unroll] for (int oy = 0; oy <= 1; ++oy)
					{
						[unroll] for (int ox = 0; ox <= 1; ++ox)
						{
							const int2 tp = p0 + int2(ox, oy);
							if (any(tp < 0) || any(tp >= dim))
								continue;
							const RestirSurfHist ht = restir_unpack_surf(surf_prev_tex[tp]);
							if (restir_surf_compatible(rs, ht, expected_prev_z))
							{
								const float dz = abs(ht.depth - expected_prev_z);
								if (dz < best_dz)
								{
									best_dz = dz;
									best_p = tp;
									prev_hs = ht;
									temporal_ok = true;
								}
							}
						}
					}
				}
			}

			if (temporal_ok)
			{
				StructuredBuffer<ReSTIRReservoir> prev_buf = ResourceDescriptorHeap[g_res_prev_srv];
				prev = prev_buf[uint(best_p.y) * g_width + uint(best_p.x)];
			}
		}
	}

	if (in_bounds)
		surf_out[id.xy] = valid_surf ? restir_pack_surf(rs, temporal_ok) : uint2(0u, 0u);

	ReSTIRReservoir cur = restir_empty();
	if (valid_surf)
	{
		uint off = 0u, cnt = 0u;
		if (rt_light_grid_cell(rs.pos, off, cnt) && g_gi_lights_srv != 0xFFFFFFFFu)
		{
			StructuredBuffer<GILight> lights = ResourceDescriptorHeap[g_gi_lights_srv];
			StructuredBuffer<uint> indices = ResourceDescriptorHeap[g_light_grid_indices_srv];
			const uint base_cands = max((g_flags >> 8u) & 255u, 4u);
			const uint max_cands = temporal_ok ? base_cands : (base_cands + 8u); // Adaptive disocclusion boost
			const uint M = min(cnt, max_cands);
			const bool subsample = cnt > max_cands;
			const float src_inv_pdf = float(cnt);

			for (uint i = 0u; i < M; ++i)
			{
				uint pick = i;
				if (subsample)
				{
					rng = rt_pcg(rng);
					pick = rng % cnt;
				}
				const uint li = indices[off + pick];
				const GILight L = lights[g_gi_lights_base + li];
				if ((L.flags & (kLightFlagHud | kLightFlagHasProj)) != 0u || L.player != 0u)
				{
					cur.M += 1.0f;
					continue;
				}

				float3 spos = L.pos;
				uint packed_rad = 0u;
				float3 light_lin = 0.0f;
				if ((L.flags & kLightFlagArea) != 0u)
				{
					float3 to_l; float dl;
					if (!rt_sample_area_emitter(L.aux_idx, rs.pos, L.range, rng, spos, to_l, dl, light_lin))
					{
						cur.M += 1.0f;
						continue;
					}
					const float3 d = spos - rs.pos;
					const float dist2 = max(dot(d, d), 0.04f);
					const float r2 = dist2 * L.range_rsq;
					float win = saturate(1.0f - r2 * r2);
					win *= win;
					packed_rad = rt_pack_rgbe(light_lin * (dist2 / max(win, 1e-5f)));
				}
				else
				{
					spos = restir_disc_sample(L.pos, rs.pos, L.radius, rng);
				}

				const float p_hat = restir_eval_p_hat(rs, L, spos, packed_rad, light_lin);
				restir_update(cur, li, spos, packed_rad, p_hat, p_hat * src_inv_pdf, rng);
			}
		}

		if (cur.light_idx != 0xFFFFFFFFu && cur.p_hat > 0.0f && isfinite(cur.w_sum))
		{
			cur.w_sum = cur.w_sum / max(cur.p_hat * max(cur.M, 1.0f), 1e-6f);
			StructuredBuffer<GILight> lights = ResourceDescriptorHeap[g_gi_lights_srv];
			const GILight L = lights[g_gi_lights_base + cur.light_idx];
			if (restir_trace_vis(rs, L, cur.sample_pos, rng) <= 0.5f)
			{
				cur.light_idx = 0xFFFFFFFFu;
				cur.w_sum = 0.0f;
				cur.p_hat = 0.0f;
			}
		}
		else
		{
			cur.light_idx = 0xFFFFFFFFu;
			cur.w_sum = 0.0f;
			cur.p_hat = 0.0f;
		}

		// Temporal reuse with Ray-Traced bias correction & 2-sample balance-heuristic MIS
		if (temporal_ok && prev.light_idx != 0xFFFFFFFFu && prev.M > 0.0f && prev.w_sum > 0.0f && prev.p_hat > 0.0f && isfinite(prev.w_sum))
		{
			uint mapped_idx = prev.light_idx;
			if (g_out_z_uav != 0xFFFFFFFFu)
			{
				if (prev.light_idx < 1024u)
				{
					StructuredBuffer<uint> remap = ResourceDescriptorHeap[g_out_z_uav];
					mapped_idx = remap[g_aux + prev.light_idx];
				}
				else
				{
					mapped_idx = 0xFFFFFFFFu;
				}
			}
			if (mapped_idx < g_lights_total_count)
			{
				StructuredBuffer<GILight> lights = ResourceDescriptorHeap[g_gi_lights_srv];
				const GILight pL = lights[g_gi_lights_base + mapped_idx];
				if ((pL.flags & (kLightFlagHud | kLightFlagHasProj)) == 0u && pL.player == 0u)
				{
					float p_hat_cur = restir_eval_p_hat(rs, pL, prev.sample_pos, prev.packed_rad, 0.0f);
					if (p_hat_cur > 0.0f && restir_trace_vis(rs, pL, prev.sample_pos, rng) <= 0.5f)
						p_hat_cur = 0.0f;

					if (p_hat_cur > 0.0f)
					{
						const float c_M = max(cur.M, 1.0f);
						const float p_M = clamp(prev.M, 1.0f, 16.0f);

						float w_c = 0.0f;
						if (cur.light_idx != 0xFFFFFFFFu && cur.p_hat > 0.0f && cur.w_sum > 0.0f)
						{
							const GILight cL = lights[g_gi_lights_base + cur.light_idx];
							const float p_p_of_c = restir_eval_p_hat_ex(rs, rs.pos, prev_hs.N, cL, cur.sample_pos, cur.packed_rad, 0.0f);
							const float m_c = (c_M * cur.p_hat) / max(c_M * cur.p_hat + p_M * p_p_of_c, 1e-6f);
							w_c = m_c * cur.p_hat * cur.w_sum;
						}
						const float m_p = (p_M * prev.p_hat) / max(c_M * p_hat_cur + p_M * prev.p_hat, 1e-6f);
						const float w_p = m_p * p_hat_cur * prev.w_sum;

						ReSTIRReservoir comb = restir_empty();
						if (w_c > 0.0f)
							restir_update(comb, cur.light_idx, cur.sample_pos, cur.packed_rad, cur.p_hat, w_c, rng);
						if (w_p > 0.0f)
							restir_update(comb, mapped_idx, prev.sample_pos, prev.packed_rad, p_hat_cur, w_p, rng);

						comb.M = min(c_M + p_M, 16.0f);
						if (comb.light_idx != 0xFFFFFFFFu && comb.p_hat > 0.0f && isfinite(comb.w_sum))
							comb.w_sum = comb.w_sum / comb.p_hat;
						else
						{
							comb.light_idx = 0xFFFFFFFFu;
							comb.w_sum = 0.0f;
							comb.p_hat = 0.0f;
						}
						cur = comb;
					}
				}
			}
		}
	}

	// Boiling filter across the 8x8 tile: tame isolated high-weight outliers before spatial reuse
	const float cur_lum = (valid_surf && cur.light_idx != 0xFFFFFFFFu && cur.p_hat > 0.0f && cur.w_sum > 0.0f && isfinite(cur.w_sum))
	                    ? (cur.p_hat * cur.w_sum) : 0.0f;
	gs_boil_sum[gidx] = cur_lum;
	gs_boil_cnt[gidx] = (cur_lum > 0.0f) ? 1u : 0u;
	GroupMemoryBarrierWithGroupSync();
	[unroll] for (uint stride = 32u; stride > 0u; stride >>= 1u)
	{
		if (gidx < stride)
		{
			gs_boil_sum[gidx] += gs_boil_sum[gidx + stride];
			gs_boil_cnt[gidx] += gs_boil_cnt[gidx + stride];
		}
		GroupMemoryBarrierWithGroupSync();
	}
	if (valid_surf && gs_boil_cnt[0] >= 8u && cur_lum > 0.0f)
	{
		const float avg_lum = gs_boil_sum[0] / float(gs_boil_cnt[0]);
		const float max_lum = max(avg_lum * 8.0f, 1e-4f);
		if (cur_lum > max_lum)
			cur.w_sum *= (max_lum / cur_lum);
	}

	if (in_bounds)
		res_out[pix_idx] = cur;
}
