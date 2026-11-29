// RTX ambient occlusion temporal accumulation (cs_6_6): reprojects previous AO history using motion vectors
// (or previous VP fallback), validates 2x2 depth bilateral taps, and applies 5x5 neighborhood variance clamping
// to eliminate ghosting behind moving NPCs and wind-swaying branches/grass.

#include "rt_common.hlsli"

Texture2D<float4> g_position : register(t1);
RWTexture2D<float4> g_out : register(u0); // (ao, history_len, view_depth, is_flora)

cbuffer Constants : register(b0)
{
	row_major float4x4 g_prev_view_proj;
	float3 g_cam_pos;
	float g_max_dist;
	uint g_width;
	uint g_height;
	uint g_reset;
	uint g_has_mv;
	float3 g_ray_tl;
	uint g_raw_srv;
	float3 g_ray_dx;
	uint g_prev_hist_srv;
	float3 g_ray_dy;
	uint g_mv_srv;
	float3 g_prev_cam_pos;
	uint g_frame;
	float3 g_prev_cam_dir;
	uint g_full_w;
	uint g_full_h;
	uint g_scale;
	uint2 g_pad;
};

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= g_width || id.y >= g_height)
		return;

	const uint2 full_xy = min(id.xy * g_scale, uint2(g_full_w - 1u, g_full_h - 1u));
	const float4 gb = g_position[full_xy];
	const float depth = gb.z;
	if (!(depth > 0.01f) || depth > g_max_dist || depth >= 120.0f)
	{
		g_out[id.xy] = float4(1.0f, 0.0f, depth, 0.0f);
		return;
	}

	Texture2D<float> raw_tex = ResourceDescriptorHeap[g_raw_srv];
	const float cur_ao = raw_tex[id.xy];

	const float mtl = rt_unpack_mtl(gb.w);
	const bool m_terrain = abs(mtl - 1.333333f) <= 0.020f;
	const bool m_flora = (!m_terrain) && (abs(mtl - 1.161290f) <= 0.020f);
	const float3 n_c = rt_unpack_gbuf_normal(gb.xy);

	// 5x5 depth/normal-aware moments for variance clamping (prevents NPC/foliage trails on static receivers)
	float w_sum = 0.0f;
	float m1 = 0.0f;
	float m2 = 0.0f;
	const float z_thresh = max(0.15f, depth * 0.06f);
	const int2 dim = int2(g_width, g_height);
	const int2 full_dim = int2(g_full_w, g_full_h);
	[unroll] for (int dy = -2; dy <= 2; ++dy)
	{
		[unroll] for (int dx = -2; dx <= 2; ++dx)
		{
			const int2 p = clamp(int2(id.xy) + int2(dx, dy), int2(0, 0), dim - 1);
			const int2 fp = clamp(p * int(g_scale), int2(0, 0), full_dim - 1);
			const float4 pgb = g_position[fp];
			if (!(pgb.z > 0.01f) || pgb.z > g_max_dist || abs(pgb.z - depth) > z_thresh)
				continue;
			const float3 p_n = rt_unpack_gbuf_normal(pgb.xy);
			if (dot(n_c, p_n) < 0.4f)
				continue;
			const float s = raw_tex[p];
			const float wg = (dx == 0 && dy == 0) ? 1.5f : 1.0f / (1.0f + 0.25f * float(dx * dx + dy * dy));
			w_sum += wg;
			m1 += wg * s;
			m2 += wg * s * s;
		}
	}

	const float mu = w_sum > 0.0f ? (m1 / w_sum) : cur_ao;
	const float var = w_sum > 0.0f ? max(0.0f, m2 / w_sum - mu * mu) : 0.0f;
	const float sigma = sqrt(var);

	if (g_reset != 0u)
	{
		g_out[id.xy] = float4(cur_ao, 1.0f, depth, m_flora ? 1.0f : 0.0f);
		return;
	}

	const float2 uv = (float2(full_xy) + 0.5f) / float2(g_full_w, g_full_h);
	const float3 world = g_cam_pos + (g_ray_tl + uv.x * g_ray_dx + uv.y * g_ray_dy) * depth;
	const float expected_prev_z = dot(world - g_prev_cam_pos, g_prev_cam_dir);

	float2 uv_prev = float2(-1.0f, -1.0f);
	bool is_hud = false;
	if (g_has_mv != 0u)
	{
		Texture2D<float4> mv_tex = ResourceDescriptorHeap[g_mv_srv];
		const float4 mv = mv_tex[full_xy];
		uv_prev = uv - mv.xy;
		is_hud = mv.z > 0.5f;
	}
	else
	{
		const float4 pc = mul(float4(world, 1.0f), g_prev_view_proj);
		if (pc.w > 0.001f)
			uv_prev = pc.xy / pc.w * float2(0.5f, -0.5f) + 0.5f;
	}

	if (is_hud || any(uv_prev < 0.0f) || any(uv_prev >= 1.0f))
	{
		g_out[id.xy] = float4(cur_ao, 1.0f, depth, m_flora ? 1.0f : 0.0f);
		return;
	}

	Texture2D<float4> prev_tex = ResourceDescriptorHeap[g_prev_hist_srv];
	const float2 fc = uv_prev * float2(g_width, g_height) - 0.5f;
	const int2 p0 = int2(floor(fc));
	const float2 f = frac(fc);
	const float ref_z = expected_prev_z;
	const float rp_z_tol = max(0.18f, max(ref_z, 0.1f) * 0.06f);

	float4 hist_acc = 0.0f;
	float hw_sum = 0.0f;
	[unroll] for (int oy = 0; oy <= 1; ++oy)
	{
		[unroll] for (int ox = 0; ox <= 1; ++ox)
		{
			const int2 tp = p0 + int2(ox, oy);
			if (any(tp < 0) || any(tp >= dim))
				continue;
			const float4 h = prev_tex[tp];
			if (h.y < 0.5f || abs(h.z - ref_z) > rp_z_tol)
				continue;
			const float wx = (ox == 0) ? (1.0f - f.x) : f.x;
			const float wy = (oy == 0) ? (1.0f - f.y) : f.y;
			const float w = wx * wy;
			hist_acc += h * w;
			hw_sum += w;
		}
	}

	if (hw_sum <= 0.05f)
	{
		g_out[id.xy] = float4(cur_ao, 1.0f, depth, m_flora ? 1.0f : 0.0f);
		return;
	}

	const float4 prev = hist_acc / hw_sum;
	const float lo = saturate(mu - 1.75f * sigma - 0.02f);
	const float hi = saturate(mu + 1.75f * sigma + 0.02f);
	const float prev_clamped = clamp(prev.x, lo, hi);

	float len = min(prev.y + 1.0f, m_flora ? 8.0f : 10.0f); // RTX: flora 5 -> 8 against grass AO pumping
	if (abs(prev.x - prev_clamped) > 0.08f)
		len = min(len, 2.5f);

	const float out_ao = lerp(prev_clamped, cur_ao, 1.0f / len);
	g_out[id.xy] = float4(out_ao, len, depth, m_flora ? 1.0f : 0.0f);
}
