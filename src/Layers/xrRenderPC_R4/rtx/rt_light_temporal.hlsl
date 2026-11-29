// RTX soft local light shadows: temporal reprojection + 5x5 depth-aware neighborhood variance clamping, for one light over
// its screen rectangle. Raw input (shadow, penumbra radius; -2: the pixel is outside the light, -1: no blocker) is the shared
// raw texture; history is the light's slot of the history grid (slot s at ((s & 1) * width, (s >> 1) * height)), RGBA16F:
// (shadow, penumbra radius, len + 16 * frame stamp, view depth). A pixel whose history carries another frame's stamp than the
// frame before (stale data of a ping-pong buffer, or outside the light then) starts anew. A light that moves (the
// flashlight turns with the camera) has a short history cap g_max_len, so that its shadows don't trail behind it.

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
	float g_max_len;
	uint g_rect_min;
	uint g_rect_max;
	uint g_slot;
	uint g_pad;
};

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	const uint2 pix = uint2(g_rect_min & 0xFFFFu, g_rect_min >> 16) + id.xy;
	if (pix.x > (g_rect_max & 0xFFFFu) || pix.y > (g_rect_max >> 16) || pix.x >= g_width || pix.y >= g_height)
		return;
	const int2 soff = int2((g_slot & 1u) * g_width, (g_slot >> 1) * g_height);
	const uint2 op = pix + uint2(soff);
	const float stamp = float(g_frame & 15u);
	const float prev_stamp = float((g_frame + 15u) & 15u);

	const float depth = g_position[pix].z;
	Texture2D<float2> raw_tex = ResourceDescriptorHeap[g_raw_srv];
	const float2 cur = raw_tex[pix];
	if (!(depth > 0.01) || depth > g_max_dist || cur.y < -1.5)
	{
		g_out[op] = float4(1.0, -2.0, 1.0 + 16.0 * stamp, depth);
		return;
	}
	const float cur_s = cur.x;
	const float cur_b = cur.y;

	// 5x5 depth-aware moments of the noisy 1-spp shadow + local penumbra estimate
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
			const int2 p = clamp(int2(pix) + int2(dx, dy), int2(0, 0), dim - 1);
			const float pz = g_position[p].z;
			if (!(pz > 0.01) || pz > g_max_dist || abs(pz - depth) > z_thresh)
				continue;
			const float2 n = raw_tex[p];
			if (n.y < -1.5)
				continue; // outside the light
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
	const float4 fresh = float4(cur_s, init_b, 1.0 + 16.0 * stamp, depth);

	if (g_reset != 0)
	{
		g_out[op] = fresh;
		return;
	}

	const float2 uv = (float2(pix) + 0.5) / float2(g_width, g_height);
	const float3 world = g_cam_pos + (g_ray_tl + uv.x * g_ray_dx + uv.y * g_ray_dy) * depth;
	const float expected_prev_z = dot(world - g_prev_cam_pos, g_prev_cam_dir);

	float2 uv_prev = float2(-1.0, -1.0);
	bool is_hud = false;
	if (g_has_mv != 0)
	{
		Texture2D<float4> mv_tex = ResourceDescriptorHeap[g_mv_srv];
		const float4 mv = mv_tex[pix];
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
		g_out[op] = fresh;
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
			const float4 h = prev_tex[tp + soff];
			const float h_stamp = floor(h.z / 16.0);
			const float h_len = h.z - h_stamp * 16.0;
			if (h_len < 0.5 || h_stamp != prev_stamp || h.y < -1.5 || abs(h.w - ref_z) > rp_z_tol)
				continue;
			const float wx = ox == 0 ? (1.0 - f.x) : f.x;
			const float wy = oy == 0 ? (1.0 - f.y) : f.y;
			const float w = wx * wy;
			hist_acc += float4(h.x, h.y, h_len, h.w) * w;
			hw_sum += w;
		}
	}

	if (hw_sum <= 0.05)
	{
		g_out[op] = fresh;
		return;
	}

	const float4 prev = hist_acc / hw_sum;

	// Neighborhood variance clamping: suppresses ghosting of moving shadows (NPCs, grass, foliage, the light itself)
	const float clamp_pad = 0.03;
	const float lo = saturate(mu - 2.0 * sigma - clamp_pad);
	const float hi = saturate(mu + 2.0 * sigma + clamp_pad);
	const float prev_clamped = clamp(prev.x, lo, hi);

	float len = min(prev.z + 1.0, g_max_len);
	if (abs(prev.x - prev_clamped) > 0.15)
		len = min(len, 3.0);
	const float alpha = 1.0 / len;
	const float out_s = lerp(prev_clamped, cur_s, alpha);

	float out_b = init_b;
	if (init_b > 0.0 && prev.y > 0.0)
		out_b = lerp(prev.y, init_b, max(alpha, 0.2));
	else if (init_b <= 0.0 && out_s < 0.995)
		out_b = prev.y;

	g_out[op] = float4(out_s, out_b, len + 16.0 * stamp, depth);
}
