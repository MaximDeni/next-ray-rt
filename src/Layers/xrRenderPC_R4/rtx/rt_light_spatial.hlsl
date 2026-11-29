// RTX soft local light shadows: penumbra-aware bilateral spatial filter, for one light over its screen rectangle.
// Reads the temporally accumulated history of the light's slot (shadow, penumbra radius in metres, len + 16 * stamp, view
// depth) and the G-buffer's normals and depth, and writes the final mask ($user$rtx_light, 1 outside the light).

Texture2D<float4> g_position : register(t1);
RWTexture2D<float> g_out : register(u0);

cbuffer Constants : register(b0)
{
	uint g_width;
	uint g_height;
	uint g_hist_srv;
	uint g_slot;
	float g_proj_y;
	float g_max_dist;
	uint g_frame;
	uint g_pad0;
	uint g_rect_min;
	uint g_rect_max;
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
	const uint2 pix = uint2(g_rect_min & 0xFFFFu, g_rect_min >> 16) + id.xy;
	if (pix.x > (g_rect_max & 0xFFFFu) || pix.y > (g_rect_max >> 16) || pix.x >= g_width || pix.y >= g_height)
		return;
	const int2 soff = int2((g_slot & 1u) * g_width, (g_slot >> 1) * g_height);
	const uint2 op = pix + uint2(soff);

	const float4 gb = g_position[pix];
	const float depth = gb.z;
	Texture2D<float4> hist_tex = ResourceDescriptorHeap[g_hist_srv];
	const float4 hc = hist_tex[op];
	if (!(depth > 0.01) || depth > g_max_dist || hc.y < -1.5)
	{
		g_out[pix] = 1.0; // sky, or outside the light
		return;
	}
	const float center_s = hc.x;
	float blocker = hc.y; // the penumbra radius in metres
	const float hlen = hc.z - floor(hc.z / 16.0) * 16.0;

	const int2 dim = int2(g_width, g_height);
	if (blocker <= 0.0)
	{
		// Check immediate neighbors at +/-2 px so outer penumbra fringes still get a valid radius
		const int2 offs[4] = { int2(2, 0), int2(-2, 0), int2(0, 2), int2(0, -2) };
		[unroll] for (int k = 0; k < 4; k++)
		{
			const int2 np = clamp(int2(pix) + offs[k], int2(0, 0), dim - 1);
			const float4 nh = hist_tex[np + soff];
			if (nh.y > 0.0 && abs(nh.w - depth) <= max(0.15, depth * 0.05))
				blocker = max(blocker, nh.y);
		}
	}

	if (blocker <= 0.0 && hlen >= 3.0 && center_s > 0.995)
	{
		g_out[pix] = center_s;
		return;
	}

	const float px_per_m = (float(g_height) * g_proj_y) / (2.0 * max(depth, 0.25));
	float radius_px = blocker > 0.0 ? clamp(blocker * px_per_m, 0.0, 18.0) : 0.0;
	if (hlen < 4.0 && radius_px > 0.3)
		radius_px = max(radius_px, 2.5);

	// Contact shadows (tree trunk base, tiny gaps) stay razor sharp
	if (radius_px < 0.35)
	{
		g_out[pix] = center_s;
		return;
	}

	const float3 n_c = unpack_normal(gb.xy);
	const float z_sigma = max(0.08, depth * 0.04 / max(abs(n_c.z), 0.15));

	const uint pix_hash = (pix.x * 1973u + pix.y * 9277u) & 255u;
	const float base_angle = float(pix_hash) * (6.2831853 / 256.0);

	float sum = center_s * 1.25;
	float w_sum = 1.25;
	[unroll] for (uint i = 0; i < kTaps; i++)
	{
		const float r_norm = sqrt((float(i) + 0.5) / float(kTaps));
		const float angle = float(i) * 2.39996323 + base_angle;
		float2 sc;
		sincos(angle, sc.y, sc.x);
		const int2 sp = clamp(int2(round(float2(pix) + sc * (r_norm * radius_px))), int2(0, 0), dim - 1);

		const float4 s_gb = g_position[sp];
		const float s_z = s_gb.z;
		if (!(s_z > 0.01) || s_z > g_max_dist)
			continue;
		const float4 sh = hist_tex[sp + soff];
		if (sh.y < -1.5)
			continue; // outside the light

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

		sum += sh.x * w;
		w_sum += w;
	}

	const float filtered = sum / w_sum;
	const float blend = smoothstep(0.35, 1.0, radius_px);
	g_out[pix] = saturate(lerp(center_s, filtered, blend));
}
