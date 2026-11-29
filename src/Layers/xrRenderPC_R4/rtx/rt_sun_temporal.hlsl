// RTX soft sun shadows: temporal reprojection + 5x5 depth-aware neighborhood variance clamping.
// Outputs RGBA16F history: (shadow, blocker_dist, history_len, view_depth).

Texture2D<float4> g_position : register(t1);
RWTexture2D<float4> g_out : register(u0);

cbuffer Constants : register(b0)
{
	row_major float4x4 g_prev_view_proj; // world -> prev clip (X-Ray row vectors: p * M)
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
	float g_pad0;
	float4 g_pad1;
};

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= g_width || id.y >= g_height)
		return;

	const float depth = g_position[id.xy].z;
	if (!(depth > 0.01) || depth > g_max_dist)
	{
		g_out[id.xy] = float4(1.0, -1.0, 0.0, depth);
		return;
	}

	Texture2D<float2> raw_tex = ResourceDescriptorHeap[g_raw_srv];
	const float2 cur = raw_tex[id.xy];
	const float cur_s = cur.x;
	const float cur_b = cur.y;

	// 5x5 depth-aware moments of the noisy 1-spp shadow + local blocker distance estimate
	float w_sum = 0.0;
	float m1 = 0.0;
	float m2 = 0.0;
	float b_sum = 0.0;
	float b_w = 0.0;
	const float z_thresh = max(0.15, depth * 0.06);
	const int2 dim = int2(g_width, g_height);
	[unroll] for (int dy = -2; dy <= 2; dy++)
	{
		[unroll] for (int dx = -2; dx <= 2; dx++)
		{
			const int2 p = clamp(int2(id.xy) + int2(dx, dy), int2(0, 0), dim - 1);
			const float pz = g_position[p].z;
			if (!(pz > 0.01) || pz > g_max_dist || abs(pz - depth) > z_thresh)
				continue;
			const float2 n = raw_tex[p];
			const float wg = (dx == 0 && dy == 0) ? 1.5 : 1.0 / (1.0 + 0.25 * float(dx * dx + dy * dy));
			w_sum += wg;
			m1 += wg * n.x;
			m2 += wg * n.x * n.x;
			if (n.y > 0.0)
			{
				b_sum += wg * n.y;
				b_w += wg;
			}
		}
	}

	const float mu = w_sum > 0.0 ? m1 / w_sum : cur_s;
	const float var = w_sum > 0.0 ? max(0.0, m2 / w_sum - mu * mu) : 0.0;
	const float sigma = sqrt(var);
	const float local_b = b_w > 0.0 ? b_sum / b_w : -1.0;
	const float init_b = cur_b > 0.0 ? cur_b : local_b;

	if (g_reset != 0)
	{
		g_out[id.xy] = float4(cur_s, init_b, 1.0, depth);
		return;
	}

	const float2 uv = (float2(id.xy) + 0.5) / float2(g_width, g_height);
	const float3 world = g_cam_pos + (g_ray_tl + uv.x * g_ray_dx + uv.y * g_ray_dy) * depth;
	const float expected_prev_z = dot(world - g_prev_cam_pos, g_prev_cam_dir);

	float2 uv_prev = float2(-1.0, -1.0);
	bool is_hud = false;
	if (g_has_mv != 0)
	{
		Texture2D<float4> mv_tex = ResourceDescriptorHeap[g_mv_srv];
		const float4 mv = mv_tex[id.xy];
		uv_prev = uv - mv.xy;
		is_hud = mv.z > 0.5;
	}
	else
	{
		const float4 pc = mul(float4(world, 1.0), g_prev_view_proj);
		if (pc.w > 0.001)
			uv_prev = pc.xy / pc.w * float2(0.5, -0.5) + 0.5;
	}

	if (any(uv_prev < 0.0) || any(uv_prev >= 1.0))
	{
		g_out[id.xy] = float4(cur_s, init_b, 1.0, depth);
		return;
	}

	// 2x2 bilateral bilinear lookup from previous history to prevent foreground/background bleeding
	Texture2D<float4> prev_tex = ResourceDescriptorHeap[g_prev_hist_srv];
	const float2 fc = uv_prev * float2(g_width, g_height) - 0.5;
	const int2 p0 = int2(floor(fc));
	const float2 f = frac(fc);
	const float ref_z = is_hud ? depth : expected_prev_z;
	const float rp_z_tol = max(0.18, max(ref_z, 0.1) * 0.06);

	float4 hist_acc = 0.0;
	float hw_sum = 0.0;
	[unroll] for (int oy = 0; oy <= 1; oy++)
	{
		[unroll] for (int ox = 0; ox <= 1; ox++)
		{
			const int2 tp = p0 + int2(ox, oy);
			if (any(tp < 0) || any(tp >= dim))
				continue;
			const float4 h = prev_tex[tp];
			if (h.z < 0.5 || abs(h.w - ref_z) > rp_z_tol)
				continue;
			const float wx = ox == 0 ? (1.0 - f.x) : f.x;
			const float wy = oy == 0 ? (1.0 - f.y) : f.y;
			const float w = wx * wy;
			hist_acc += h * w;
			hw_sum += w;
		}
	}

	if (hw_sum <= 0.05)
	{
		g_out[id.xy] = float4(cur_s, init_b, 1.0, depth);
		return;
	}

	const float4 prev = hist_acc / hw_sum;

	// Neighborhood variance clamping: suppresses moving-shadow ghosting (NPCs, grass, foliage) while allowing
	// stationary penumbrae (high local sigma) to accumulate smoothly over ~14 frames.
	const float clamp_pad = 0.03;
	const float lo = saturate(mu - 2.0 * sigma - clamp_pad);
	const float hi = saturate(mu + 2.0 * sigma + clamp_pad);
	const float prev_clamped = clamp(prev.x, lo, hi);

	float len = min(prev.z + 1.0, 14.0);
	if (abs(prev.x - prev_clamped) > 0.15)
		len = min(len, 4.0);
	const float alpha = 1.0 / len;
	const float out_s = lerp(prev_clamped, cur_s, alpha);

	float out_b = init_b;
	if (init_b > 0.0 && prev.y > 0.0)
		out_b = lerp(prev.y, init_b, max(alpha, 0.2));
	else if (init_b <= 0.0 && out_s < 0.995)
		out_b = prev.y;

	g_out[id.xy] = float4(out_s, out_b, len, depth);
}
