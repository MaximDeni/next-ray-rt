// RTX soft sun shadows: penumbra-aware bilateral spatial filter.
// Reads temporally accumulated history (shadow, blocker_dist, history_len, view_depth) and G-buffer normals/depth,
// scales filter kernel radius from blocker_dist * tan(sun_half_angle), and writes final mask to g_out ($user$rtx_sun).

Texture2D<float4> g_position : register(t1);
RWTexture2D<float> g_out : register(u0);

cbuffer Constants : register(b0)
{
	uint g_width;
	uint g_height;
	uint g_hist_srv;
	float g_tan_half;
	float g_proj_y;
	float g_max_dist;
	uint g_frame;
	uint g_raw; // RTX: 1 under DLSS Ray Reconstruction: no spatial filter
};

float3 unpack_normal(float2 n)
{
	float2 theta;
	sincos(n.x * 3.14159f, theta.x, theta.y);
	float2 phi = float2(sqrt(max(0.0, 1.0 - n.y * n.y)), n.y);
	return float3(theta.y * phi.x, theta.x * phi.x, phi.y);
}

static const uint kTaps = 16;

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= g_width || id.y >= g_height)
		return;

	const float4 gb = g_position[id.xy];
	const float depth = gb.z;
	if (!(depth > 0.01) || depth > g_max_dist)
	{
		g_out[id.xy] = 1.0;
		return;
	}

	Texture2D<float4> hist_tex = ResourceDescriptorHeap[g_hist_srv];
	const float4 hc = hist_tex[id.xy];
	const float center_s = hc.x;
	float blocker = hc.y;
	const float hlen = hc.z;
	if (g_raw != 0u)
	{
		g_out[id.xy] = center_s;
		return;
	}

	const int2 dim = int2(g_width, g_height);
	if (blocker <= 0.0)
	{
		// Check immediate neighbors at +/-2 px so outer penumbra fringes still get a valid blocker radius
		const int2 offs[4] = { int2(2, 0), int2(-2, 0), int2(0, 2), int2(0, -2) };
		[unroll] for (int k = 0; k < 4; k++)
		{
			const int2 np = clamp(int2(id.xy) + offs[k], int2(0, 0), dim - 1);
			const float4 nh = hist_tex[np];
			if (nh.y > 0.0 && abs(nh.w - depth) <= max(0.15, depth * 0.05))
				blocker = max(blocker, nh.y);
		}
	}

	if (blocker <= 0.0 && hlen >= 3.0 && center_s > 0.995)
	{
		g_out[id.xy] = center_s;
		return;
	}

	const float px_per_m = (float(g_height) * g_proj_y) / (2.0 * max(depth, 0.25));
	float radius_px = blocker > 0.0 ? clamp(blocker * g_tan_half * px_per_m, 0.0, 18.0) : 0.0;
	if (hlen < 4.0 && radius_px > 0.3)
		radius_px = max(radius_px, 2.5);

	// Contact shadows (tree trunk base, tiny gaps) stay razor sharp
	if (radius_px < 0.35)
	{
		g_out[id.xy] = center_s;
		return;
	}

	const float3 n_c = unpack_normal(gb.xy);
	const float z_sigma = max(0.08, depth * 0.04 / max(abs(n_c.z), 0.15));

	// Golden-angle Vogel disk with fixed per-pixel spatial phase (avoids temporal shimmer after temporal pass)
	const uint pix_hash = (id.x * 1973u + id.y * 9277u) & 255u;
	const float base_angle = float(pix_hash) * (6.2831853 / 256.0);

	float sum = center_s * 1.25;
	float w_sum = 1.25;
	[unroll] for (uint i = 0; i < kTaps; i++)
	{
		const float r_norm = sqrt((float(i) + 0.5) / float(kTaps));
		const float angle = float(i) * 2.39996323 + base_angle;
		float2 sc;
		sincos(angle, sc.y, sc.x);
		const int2 sp = clamp(int2(round(float2(id.xy) + sc * (r_norm * radius_px))), int2(0, 0), dim - 1);

		const float4 s_gb = g_position[sp];
		const float s_z = s_gb.z;
		if (!(s_z > 0.01) || s_z > g_max_dist)
			continue;

		const float dz = abs(s_z - depth) / z_sigma;
		if (dz > 3.5)
			continue;

		const float3 n_s = unpack_normal(s_gb.xy);
		const float nd = saturate(dot(n_c, n_s));
		const float w_n = pow(nd, 12.0);
		if (w_n < 0.01)
			continue;

		const float w_d = exp(-dz * dz);
		const float w_g = exp(-1.8 * r_norm * r_norm);
		const float w = w_g * w_d * w_n;

		sum += hist_tex[sp].x * w;
		w_sum += w;
	}

	const float filtered = sum / w_sum;
	const float blend = smoothstep(0.35, 1.0, radius_px);
	g_out[id.xy] = saturate(lerp(center_s, filtered, blend));
}
