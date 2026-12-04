// RTX: Lightweight bilateral temporal+spatial denoiser for ReSTIR DI when DLSS RR is inactive.
#include "rt_restir_common.hlsli"

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= g_width || id.y >= g_height)
		return;
	RWTexture2D<float4> out_diff = ResourceDescriptorHeap[g_diff_uav];
	RWTexture2D<float4> out_spec = ResourceDescriptorHeap[g_spec_uav];
	RWTexture2D<float> out_z = ResourceDescriptorHeap[g_out_z_uav];

	const float4 gb = g_position[id.xy];
	const float depth = gb.z;
	if (!(depth > 0.01f) || depth > g_max_dist)
	{
		out_diff[id.xy] = 0.0f;
		out_spec[id.xy] = 0.0f;
		out_z[id.xy] = depth;
		return;
	}
	const bool has_surf_hist = (g_res_srv != 0xFFFFFFFFu && g_res_prev_srv != 0xFFFFFFFFu);
	RestirSurfHist cur_sh = (RestirSurfHist)0;
	if (has_surf_hist)
	{
		Texture2D<uint2> surf_cur_tex = ResourceDescriptorHeap[g_res_srv];
		cur_sh = restir_unpack_surf(surf_cur_tex[id.xy]);
	}

	Texture2D<float4> raw_d = ResourceDescriptorHeap[g_diff_srv];
	Texture2D<float4> raw_s = ResourceDescriptorHeap[g_spec_srv];
	const float3 cur_d_c = raw_d[id.xy].rgb;
	const float3 cur_s_c = raw_s[id.xy].rgb;

	// 3x3 bilateral spatial filter + moments for variance-clamped temporal accumulation
	const float3 cn = rt_unpack_gbuf_normal(gb.xy);
	const float z_sigma = max(0.06f, depth * 0.04f);
	const int2 dim = int2(g_width, g_height);
	float3 sum_d = 0.0f, sum_s = 0.0f;
	float wsum_d = 0.0f, wsum_s = 0.0f;
	float3 m1_d = 0.0f, m2_d = 0.0f, m1_s = 0.0f, m2_s = 0.0f;
	float cnt_m = 0.0f;

	[unroll] for (int dy = -1; dy <= 1; ++dy)
		[unroll] for (int dx = -1; dx <= 1; ++dx)
		{
			const int2 p = clamp(int2(id.xy) + int2(dx, dy), int2(0, 0), dim - 1);
			const float4 pg = g_position[p];
			if (!(pg.z > 0.01f))
				continue;
			const float dz = abs(pg.z - depth) / z_sigma;
			if (dz > 3.0f)
				continue;
			const float nd = saturate(dot(cn, rt_unpack_gbuf_normal(pg.xy)));
			const float nw = pow(nd, 8.0f);
			const float wd = exp(-0.35f * float(dx * dx + dy * dy)) * exp(-dz * dz) * nw;
			const float3 sd = raw_d[p].rgb;
			const float3 ss = raw_s[p].rgb;
			sum_d += sd * wd; wsum_d += wd;
			// Keep specular tighter spatially to avoid blurring highlights
			const float ws = (dx == 0 && dy == 0) ? 1.0f : (wd * 0.35f);
			sum_s += ss * ws; wsum_s += ws;
			m1_d += sd; m2_d += sd * sd;
			m1_s += ss; m2_s += ss * ss;
			cnt_m += 1.0f;
		}

	const float3 fil_d = wsum_d > 1e-4f ? sum_d / wsum_d : cur_d_c;
	const float3 fil_s = wsum_s > 1e-4f ? sum_s / wsum_s : cur_s_c;
	const float3 mu_d = cnt_m > 0.0f ? m1_d / cnt_m : cur_d_c;
	const float3 sig_d = cnt_m > 0.0f ? sqrt(max(m2_d / cnt_m - mu_d * mu_d, 0.0f)) : 0.0f;
	const float3 mu_s = cnt_m > 0.0f ? m1_s / cnt_m : cur_s_c;
	const float3 sig_s = cnt_m > 0.0f ? sqrt(max(m2_s / cnt_m - mu_s * mu_s, 0.0f)) : 0.0f;

	if ((g_flags & (1u << 20u)) != 0u || g_hist_diff_srv == 0xFFFFFFFFu || g_prev_z_srv == 0xFFFFFFFFu)
	{
		out_diff[id.xy] = float4(fil_d, 1.0f);
		out_spec[id.xy] = float4(fil_s, 1.0f);
		out_z[id.xy] = depth;
		return;
	}

	const float2 uv = (float2(id.xy) + 0.5f) / float2(g_width, g_height);
	float2 uv_prev = float2(-1.0f, -1.0f);
	if (g_mv_srv != 0xFFFFFFFFu)
	{
		Texture2D<float4> mv_tex = ResourceDescriptorHeap[g_mv_srv];
		uv_prev = uv - mv_tex[id.xy].xy;
	}
	else
	{
		const float3 wp = restir_world_pos(id.xy, depth);
		const float4 pc = mul(float4(wp, 1.0f), g_prev_vp);
		if (pc.w > 0.001f)
			uv_prev = pc.xy / pc.w * float2(0.5f, -0.5f) + 0.5f;
	}

	float4 hd = 0.0f, hs = 0.0f;
	float hw = 0.0f;
	if (all(uv_prev >= 0.0f) && all(uv_prev < 1.0f))
	{
		Texture2D<float4> prev_d = ResourceDescriptorHeap[g_hist_diff_srv];
		Texture2D<float4> prev_s = ResourceDescriptorHeap[g_hist_spec_srv];
		Texture2D<float> prev_z = ResourceDescriptorHeap[g_prev_z_srv];
		const float2 fc = uv_prev * float2(g_width, g_height) - 0.5f;
		const int2 p0 = int2(floor(fc));
		const float2 f = frac(fc);
		float expected_prev_z = depth;
		if (!(has_surf_hist && cur_sh.m_hud))
		{
			const float3 wp = restir_world_pos(id.xy, depth);
			const float4 pc = mul(float4(wp, 1.0f), g_prev_vp);
			if (pc.w > 0.01f)
				expected_prev_z = pc.w;
		}
		const float tol = max(0.08f, expected_prev_z * 0.05f);
		[unroll] for (int oy = 0; oy <= 1; ++oy)
			[unroll] for (int ox = 0; ox <= 1; ++ox)
			{
				const int2 tp = p0 + int2(ox, oy);
				if (any(tp < 0) || any(tp >= dim))
					continue;
				const float4 d0 = prev_d[tp];
				if (d0.a < 0.5f || abs(prev_z[tp] - expected_prev_z) > tol)
					continue;
				if (has_surf_hist && cur_sh.valid)
				{
					Texture2D<uint2> surf_prev_tex = ResourceDescriptorHeap[g_res_prev_srv];
					const RestirSurfHist psh = restir_unpack_surf(surf_prev_tex[tp]);
					if (!psh.valid || psh.m_hud != cur_sh.m_hud || dot(cur_sh.N, psh.N) < 0.85f)
						continue;
				}
				const float w = (ox == 0 ? 1.0f - f.x : f.x) * (oy == 0 ? 1.0f - f.y : f.y);
				hd += d0 * w;
				hs += prev_s[tp] * w;
				hw += w;
			}
	}

	if (hw <= 0.05f)
	{
		out_diff[id.xy] = float4(fil_d, 1.0f);
		out_spec[id.xy] = float4(fil_s, 1.0f);
		out_z[id.xy] = depth;
		return;
	}
	hd /= hw;
	hs /= hw;
	const float3 cd = clamp(hd.rgb, max(mu_d - 2.5f * sig_d - 0.01f, 0.0f), mu_d + 2.5f * sig_d + 0.01f);
	const float3 cs = clamp(hs.rgb, max(mu_s - 2.0f * sig_s - 0.01f, 0.0f), mu_s + 2.0f * sig_s + 0.01f);
	const float len = min(hd.a + 1.0f, 12.0f);
	const float len_s = min(hs.a + 1.0f, 6.0f);
	out_diff[id.xy] = float4(lerp(cd, fil_d, 1.0f / len), len);
	out_spec[id.xy] = float4(lerp(cs, fil_s, 1.0f / len_s), len_s);
	out_z[id.xy] = depth;
}
