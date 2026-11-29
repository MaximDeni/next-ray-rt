// RTX: spatial filter and depth/normal-aware upsample of the per-pixel indirect diffuse (cs_6_6) into
// $user$rtx_gip (full render resolution, RGBA16F: rgb = mean incoming radiance, a = 1 where valid).

#include "rt_common.hlsli"

Texture2D<float4> g_position : register(t1);

cbuffer Constants : register(b0)
{
	uint g_full_w;
	uint g_full_h;
	uint g_w;
	uint g_h;
	uint g_hist_srv;
	uint g_scale;
	uint g_out_uav;
	float g_max_dist;
};

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= g_full_w || id.y >= g_full_h)
		return;
	RWTexture2D<float4> out_tex = ResourceDescriptorHeap[g_out_uav];
	const float4 gb = g_position[id.xy];
	const float depth = gb.z;
	if (!(depth > 0.01f) || depth > g_max_dist)
	{
		out_tex[id.xy] = 0.0f;
		return;
	}
	Texture2D<float4> hist = ResourceDescriptorHeap[g_hist_srv];
	const int2 dim = int2(g_w, g_h);
	const int2 full_dim = int2(g_full_w, g_full_h);
	const float3 cn = rt_unpack_gbuf_normal(gb.xy);
	const float mtl = rt_unpack_mtl(gb.w);
	const bool m_flora = (abs(mtl - 1.333333f) > 0.020f) && (abs(mtl - 1.161290f) <= 0.020f);
	const float z_sigma = m_flora ? max(0.25f, depth * 0.08f) : max(0.06f, depth * 0.04f / max(abs(cn.z), 0.15f));
	const int2 base = clamp(int2(id.xy / g_scale), int2(0, 0), dim - 1);
	const float hlen = hist[base].a;
	// Gaussian on the true distance in full-res pixels (low-res sample p sits at full pixel p * scale), so the four
	// pixels of a 2x2 block get different weights instead of one shared value (the visible grid). Wider while the
	// history is short (disocclusion, swaying grass). Blade normals vary wildly: flora barely uses the normal weight.
	const float radius = float(g_scale) * (m_flora ? 3.5f : ((hlen < 8.0f) ? 2.8f : 1.8f)); // x1.4: twice the area, half the variance
	const float step_px = (m_flora || hlen < 8.0f) ? 2.0f : 1.0f; // sample spacing in low-res pixels
	const float inv_r2 = 1.0f / (radius * radius);
	const float n_pow = m_flora ? 1.0f : 8.0f;
	float3 sum = 0.0f;
	float wsum = 0.0f;
	float3 best = 0.0f;
	float best_dz = 1e30f;
	bool any_valid = false;
	[unroll] for (int dy = -2; dy <= 2; ++dy)
		[unroll] for (int dx = -2; dx <= 2; ++dx)
		{
			const int2 p = clamp(base + int2(dx, dy) * int(step_px), int2(0, 0), dim - 1);
			const float4 h = hist[p];
			if (h.a < 0.5f)
				continue;
			const int2 fp = clamp(p * int(g_scale), int2(0, 0), full_dim - 1);
			const float4 pg = g_position[fp];
			const float dz = abs(pg.z - depth) / z_sigma;
			any_valid = true;
			if (dz < best_dz) { best_dz = dz; best = h.rgb; }
			if (dz > 3.5f)
				continue;
			const float2 d = float2(fp) - float2(id.xy);
			const float nd = dot(cn, rt_unpack_gbuf_normal(pg.xy));
			const float nw = pow(saturate(m_flora ? nd * 0.5f + 0.5f : nd), n_pow);
			const float w = exp(-dot(d, d) * inv_r2) * exp(-dz * dz) * nw;
			sum += h.rgb * w;
			wsum += w;
		}
	// No low-res sample on this pixel's surface (a thin blade between samples): take the closest-depth neighbour
	// instead of dropping the pixel, which sent it to the DDGI probes and gave a checker of two light sources
	if (wsum > 1e-4f)
		out_tex[id.xy] = float4(sum / wsum, 1.0f);
	else
		out_tex[id.xy] = any_valid ? float4(best, 1.0f) : 0.0f;
}
