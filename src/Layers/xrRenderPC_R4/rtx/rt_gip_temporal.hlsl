// RTX: temporal accumulation of the per-pixel indirect diffuse (cs_6_6): reprojection by SSS motion vectors (or
// the previous view-projection), depth check against the previous frame's view depth, 5x5 colour box clamp.

#include "rt_common.hlsli"

Texture2D<float4> g_position : register(t1);

cbuffer Constants : register(b0)
{
	row_major float4x4 g_prev_view_proj; // 0..15
	float3 g_cam_pos;                    // 16
	float g_max_dist;                    // 19
	uint g_width;                        // 20
	uint g_height;                       // 21
	uint g_reset;                        // 22
	uint g_has_mv;                       // 23
	float3 g_ray_tl;                     // 24
	uint g_raw_srv;                      // 27
	float3 g_ray_dx;                     // 28
	uint g_prev_hist_srv;                // 31
	float3 g_ray_dy;                     // 32
	uint g_mv_srv;                       // 35
	float3 g_prev_cam_pos;               // 36
	uint g_prev_z_srv;                   // 39
	float3 g_prev_cam_dir;               // 40
	uint g_full_w;                       // 43
	uint g_full_h;                       // 44
	uint g_scale;                        // 45
	uint g_out_hist_uav;                 // 46
	uint g_out_z_uav;                    // 47
};

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= g_width || id.y >= g_height)
		return;
	RWTexture2D<float4> out_hist = ResourceDescriptorHeap[g_out_hist_uav];
	RWTexture2D<float> out_z = ResourceDescriptorHeap[g_out_z_uav];

	const uint2 full_xy = min(id.xy * g_scale, uint2(g_full_w - 1u, g_full_h - 1u));
	const float4 gb = g_position[full_xy];
	const float depth = gb.z;
	Texture2D<float4> raw_tex = ResourceDescriptorHeap[g_raw_srv];
	const float4 cur = raw_tex[id.xy];
	if (!(depth > 0.01f) || depth > g_max_dist || cur.a < 0.0f) // a: hit distance, < 0 without GI
	{
		out_hist[id.xy] = float4(0.0f, 0.0f, 0.0f, 0.0f);
		out_z[id.xy] = depth;
		return;
	}
	const float mtl = rt_unpack_mtl(gb.w);
	const bool m_terrain = abs(mtl - 1.333333f) <= 0.020f;
	const bool m_flora = (!m_terrain) && (abs(mtl - 1.161290f) <= 0.020f);

	// 5x5 neighbourhood moments of the raw signal (same surface only)
	const int2 dim = int2(g_width, g_height);
	const int2 full_dim = int2(g_full_w, g_full_h);
	const float z_thresh = max(0.15f, depth * 0.06f); // flora no longer wider (its primary point is the G-buffer's)
	float3 m1 = 0.0f, m2 = 0.0f;
	float w_sum = 0.0f;
	[unroll] for (int dy = -2; dy <= 2; ++dy)
		[unroll] for (int dx = -2; dx <= 2; ++dx)
		{
			const int2 p = clamp(int2(id.xy) + int2(dx, dy), int2(0, 0), dim - 1);
			const float4 s = raw_tex[p];
			if (s.a < 0.0f)
				continue;
			const float pz = g_position[clamp(p * int(g_scale), int2(0, 0), full_dim - 1)].z;
			if (abs(pz - depth) > z_thresh)
				continue;
			m1 += s.rgb;
			m2 += s.rgb * s.rgb;
			w_sum += 1.0f;
		}
	const float3 mu = w_sum > 0.0f ? m1 / w_sum : cur.rgb;
	const float3 sigma = w_sum > 0.0f ? sqrt(max(m2 / w_sum - mu * mu, 0.0f)) : 0.0f;

	// Firefly suppression: a single cosine ray now and then hits the sun-lit side of something bright; cap the raw
	// sample at mu + 3 sigma in luminance before it enters the history (it otherwise shows as boiling blotches)
	const float3 k_lum = float3(0.2126f, 0.7152f, 0.0722f);
	float3 cur_c = cur.rgb;
	{
		const float lc = dot(cur_c, k_lum);
		const float lmax = dot(mu + 3.0f * sigma, k_lum) + 1e-3f;
		if (lc > lmax)
			cur_c *= lmax / lc;
	}

	if (g_reset != 0u)
	{
		out_hist[id.xy] = float4(cur_c, 1.0f);
		out_z[id.xy] = depth;
		return;
	}

	const float2 uv = (float2(full_xy) + 0.5f) / float2(g_full_w, g_full_h);
	const float3 world = g_cam_pos + (g_ray_tl + uv.x * g_ray_dx + uv.y * g_ray_dy) * depth;
	const float expected_prev_z = dot(world - g_prev_cam_pos, g_prev_cam_dir);
	float2 uv_prev = float2(-1.0f, -1.0f);
	if (g_has_mv != 0u)
	{
		Texture2D<float4> mv_tex = ResourceDescriptorHeap[g_mv_srv];
		uv_prev = uv - mv_tex[full_xy].xy;
	}
	else
	{
		const float4 pc = mul(float4(world, 1.0f), g_prev_view_proj);
		if (pc.w > 0.001f)
			uv_prev = pc.xy / pc.w * float2(0.5f, -0.5f) + 0.5f;
	}

	float4 hist = 0.0f;
	float hw = 0.0f;
	if (all(uv_prev >= 0.0f) && all(uv_prev < 1.0f))
	{
		Texture2D<float4> prev_tex = ResourceDescriptorHeap[g_prev_hist_srv];
		Texture2D<float> prev_z = ResourceDescriptorHeap[g_prev_z_srv];
		const float2 fc = uv_prev * float2(g_width, g_height) - 0.5f;
		const int2 p0 = int2(floor(fc));
		const float2 f = frac(fc);
		// an earlier looser flora match assumed grass wind had no motion vectors; SSS writes them with the wind.
		const float tol = max(0.18f, max(expected_prev_z, 0.1f) * 0.06f); // the SSS motion vectors carry the wind of grass
		[unroll] for (int oy = 0; oy <= 1; ++oy)
			[unroll] for (int ox = 0; ox <= 1; ++ox)
			{
				const int2 tp = p0 + int2(ox, oy);
				if (any(tp < 0) || any(tp >= dim))
					continue;
				const float4 h = prev_tex[tp];
				if (h.a < 0.5f || abs(prev_z[tp] - expected_prev_z) > tol)
					continue;
				const float w = (ox == 0 ? 1.0f - f.x : f.x) * (oy == 0 ? 1.0f - f.y : f.y);
				hist += h * w;
				hw += w;
			}
	}
	if (hw <= 0.05f)
	{
		out_hist[id.xy] = float4(cur_c, 1.0f);
		out_z[id.xy] = depth;
		return;
	}
	hist /= hw;
	// The 5x5 mean of a 1-ray-per-pixel signal is itself noisy: a tight clamp (1.5 sigma) and cutting the history to
	// 4 frames whenever the clamp moved it by 15 % fired almost every frame and kept the result boiling. Clamp wide and
	// shorten the history only when it is clearly outside the neighbourhood (a real lighting change).
	const float3 lo = mu - 4.0f * sigma - 0.01f;
	const float3 hi = mu + 4.0f * sigma + 0.01f;
	const float3 clamped = clamp(hist.rgb, lo, hi);
	float len = min(hist.a + 1.0f, 96.0f);
	const float l_mu = max(dot(mu, k_lum), 0.02f);
	if (abs(dot(clamped - hist.rgb, k_lum)) > 0.5f * l_mu)
		len = min(len, 6.0f);
	out_hist[id.xy] = float4(lerp(clamped, cur_c, 1.0f / len), len);
	out_z[id.xy] = depth;
}
