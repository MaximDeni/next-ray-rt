// RTX ambient occlusion cross-bilateral spatial filter & normal/depth-aware upsample (cs_6_6).
// Outputs final AO mask (R8_UNORM) into $user$rtx_ao at full render resolution.

#include "rt_common.hlsli"

Texture2D<float4> g_position : register(t1);
RWTexture2D<float> g_out : register(u0);

cbuffer Constants : register(b0)
{
	uint g_full_w;
	uint g_full_h;
	uint g_ao_w;
	uint g_ao_h;
	uint g_hist_srv;
	uint g_scale; // 1 = full res, 2 = half res
	uint g_mv_srv;
	float g_max_dist;
	float g_ao_intensity;
	float g_fade_start;
	float g_fade_end;
	uint g_raw; // RTX: 1 under DLSS Ray Reconstruction: no spatial filter
	uint g_frame; // RTX: frame index (stochastic upsampling under RR)
};

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= g_full_w || id.y >= g_full_h)
		return;

	const float4 gb = g_position[id.xy];
	const float depth = gb.z;
	if (!(depth > 0.01f) || depth > g_max_dist || depth >= g_fade_end)
	{
		g_out[id.xy] = 1.0f;
		return;
	}

	const float mtl = rt_unpack_mtl(gb.w);
	const bool m_terrain = abs(mtl - 1.333333f) <= 0.020f;
	const bool m_flora = (!m_terrain) && (abs(mtl - 1.161290f) <= 0.020f);
	bool is_hud = (!m_terrain) && (!m_flora) && (mtl > 1.180f);
	if (g_mv_srv != 0xFFFFFFFFu)
	{
		Texture2D<float4> mv_tex = ResourceDescriptorHeap[g_mv_srv];
		if (mv_tex[id.xy].z > 0.5f)
			is_hud = true;
	}
	if (is_hud)
	{
		g_out[id.xy] = 1.0f;
		return;
	}

	Texture2D<float4> hist_tex = ResourceDescriptorHeap[g_hist_srv];
	const int2 ao_dim = int2(g_ao_w, g_ao_h);
	const int2 full_dim = int2(g_full_w, g_full_h);
	const float3 center_n = rt_unpack_gbuf_normal(gb.xy);
	const float z_sigma = max(0.06f, depth * 0.04f / max(abs(center_n.z), 0.15f));

	float center_ao = 1.0f;
	float center_len = 1.0f;
	if (g_scale == 1u)
	{
		const float4 hc = hist_tex[clamp(int2(id.xy), int2(0, 0), ao_dim - 1)];
		center_ao = hc.x;
		center_len = max(hc.y, 1.0f);
	}
	else
	{
		const float2 rf = (float2(id.xy) + 0.5f) / float(g_scale) - 0.5f;
		const int2 r0 = int2(floor(rf));
		const float2 f = frac(rf);
		const float bw[4] = {
			(1.0f - f.x) * (1.0f - f.y), f.x * (1.0f - f.y),
			(1.0f - f.x) * f.y,          f.x * f.y
		};
		float up_sum = 0.0f;
		float up_len = 0.0f;
		float up_w = 0.0f;
		[unroll] for (int oy = 0; oy < 2; ++oy)
		{
			[unroll] for (int ox = 0; ox < 2; ++ox)
			{
				const int2 rp = clamp(r0 + int2(ox, oy), int2(0, 0), ao_dim - 1);
				const float4 hs = hist_tex[rp];
				if (hs.y < 0.5f)
					continue;
				const int2 fp = clamp(rp * int(g_scale), int2(0, 0), full_dim - 1);
				const float4 fgb = g_position[fp];
				if (!(fgb.z > 0.01f))
					continue;
				const float dz = abs(fgb.z - depth) / z_sigma;
				if (dz > 3.5f)
					continue;
				const float3 fn = rt_unpack_gbuf_normal(fgb.xy);
				const float nw = pow(saturate(dot(center_n, fn)), 8.0f);
				const float zw = exp(-dz * dz);
				const float w = max(bw[oy * 2 + ox], 0.05f) * nw * zw;
				if (w > 1e-4f)
				{
					up_sum += hs.x * w;
					up_len += hs.y * w;
					up_w += w;
				}
			}
		}
		if (up_w > 1e-4f)
		{
			center_ao = up_sum / up_w;
			center_len = up_len / up_w;
		}
		else
		{
			const float4 hc = hist_tex[clamp(int2(id.xy / g_scale), int2(0, 0), ao_dim - 1)];
			center_ao = hc.x;
			center_len = max(hc.y, 1.0f);
		}
		// RTX: under RR the bilinear average spread one sample's noise over 2x2 pixels (correlated, boiling); draw
		// one of the four samples at random by the same weights instead
		if (g_raw != 0u && up_w > 1e-4f)
		{
			const float u = rt_white2(id.xy, g_frame, 0xA7u).x * up_w;
			float acc = 0.0f;
			[unroll] for (int oy = 0; oy < 2; ++oy)
			{
				[unroll] for (int ox = 0; ox < 2; ++ox)
				{
					const int2 rp = clamp(r0 + int2(ox, oy), int2(0, 0), ao_dim - 1);
					const float4 hs = hist_tex[rp];
					if (hs.y < 0.5f)
						continue;
					const int2 fp = clamp(rp * int(g_scale), int2(0, 0), full_dim - 1);
					const float4 fgb = g_position[fp];
					if (!(fgb.z > 0.01f))
						continue;
					const float dz = abs(fgb.z - depth) / z_sigma;
					if (dz > 3.5f)
						continue;
					const float3 fn = rt_unpack_gbuf_normal(fgb.xy);
					const float w = max(bw[oy * 2 + ox], 0.05f) * pow(saturate(dot(center_n, fn)), 8.0f) * exp(-dz * dz);
					if (w <= 1e-4f)
						continue;
					acc += w;
					if (u < acc && acc - w <= u)
						center_ao = hs.x;
				}
			}
		}
	}

	// 5x5 cross-bilateral filter (wider step on low history length after disocclusion)
	const int step = (center_len < 3.0f) ? 2 : 1;
	const int2 base_ao = clamp(int2(id.xy / g_scale), int2(0, 0), ao_dim - 1);
	float ao_sum = center_ao * 1.25f;
	float w_sum = 1.25f;

	[unroll] for (int dy = -2; dy <= 2; ++dy)
	{
		[unroll] for (int dx = -2; dx <= 2; ++dx)
		{
			if (dx == 0 && dy == 0)
				continue;
			const int2 rp = clamp(base_ao + int2(dx, dy) * step, int2(0, 0), ao_dim - 1);
			const float4 hs = hist_tex[rp];
			if (hs.y < 0.5f)
				continue;
			const int2 fp = clamp(rp * int(g_scale), int2(0, 0), full_dim - 1);
			const float4 fgb = g_position[fp];
			if (!(fgb.z > 0.01f) || fgb.z > g_max_dist)
				continue;
			const float dz = abs(fgb.z - depth) / z_sigma;
			if (dz > 3.5f)
				continue;
			const float3 fn = rt_unpack_gbuf_normal(fgb.xy);
			const float nw = pow(saturate(dot(center_n, fn)), 12.0f);
			if (nw < 0.01f)
				continue;
			const float zw = exp(-dz * dz);
			const float gw = exp(-0.22f * float(dx * dx + dy * dy));
			const float w = gw * zw * nw;
			ao_sum += hs.x * w;
			w_sum += w;
		}
	}

	float ao = (g_raw == 0u && w_sum > 1e-4f) ? (ao_sum / w_sum) : center_ao;
	ao = pow(max(ao, 1e-4f), max(g_ao_intensity, 0.0f));
	const float fade = smoothstep(g_fade_start, g_fade_end, depth);
	g_out[id.xy] = saturate(lerp(ao, 1.0f, fade));
}
