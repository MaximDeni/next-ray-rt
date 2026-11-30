// RTX reflections spatial cross-bilateral filter & normal-aware half-res upsample (cs_6_6):
// Outputs linear HDR radiance (.rgb) and validity (.a = 0..1) into $user$rtx_refl (R16G16B16A16F),
// consumed directly by hmodel.h inside combine_1.ps.

#include "rt_common.hlsli"

Texture2D<float4> g_position : register(t1);
RWTexture2D<float4> g_out : register(u0); // $user$rtx_refl (R16G16B16A16F, full res)

cbuffer Constants : register(b0)
{
	uint g_full_w;
	uint g_full_h;
	uint g_refl_w;
	uint g_refl_h;
	uint g_hist_srv;
	uint g_albedo_srv;
	uint g_scale; // 1 = full res, 2 = half res
	uint g_mv_srv;
	float g_max_dist;
	float g_max_roughness;
	float g_world_smooth;
	float g_wpn_smooth;
	uint g_skip_flags;
};

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= g_full_w || id.y >= g_full_h)
		return;

	const float4 gb = g_position[id.xy];
	const float depth = gb.z;
	if (!(depth > 0.01f) || depth > g_max_dist)
	{
		g_out[id.xy] = float4(0.0f, 0.0f, 0.0f, 0.0f);
		return;
	}

	Texture2D<float4> albedo_tex = ResourceDescriptorHeap[g_albedo_srv];
	const float gloss = saturate(albedo_tex[id.xy].a);
	bool mv_hud = false;
	if (g_mv_srv != 0xFFFFFFFFu)
	{
		Texture2D<float4> mv_tex = ResourceDescriptorHeap[g_mv_srv];
		mv_hud = (mv_tex[id.xy].z > 0.5f);
	}

	const RTReflSurf surf_m = rt_eval_refl_surf(gloss, gb.w, mv_hud, g_world_smooth, g_wpn_smooth);
	const bool user_disabled = surf_m.is_hud ? ((g_skip_flags & 2u) != 0u) : ((g_skip_flags & 1u) != 0u);
	if (surf_m.skip || user_disabled || surf_m.rough > g_max_roughness)
	{
		g_out[id.xy] = float4(0.0f, 0.0f, 0.0f, 0.0f);
		return;
	}

	Texture2D<float4> hist_tex = ResourceDescriptorHeap[g_hist_srv];
	const int2 refl_dim = int2(g_refl_w, g_refl_h);
	const int2 full_dim = int2(g_full_w, g_full_h);
	const float3 center_n = rt_unpack_gbuf_normal(gb.xy);
	const float z_tol = max(0.15f, depth * 0.08f);

	// Sub-texel cross-bilateral 2x2 upsample in half-res eliminates blocky 2x2 ripple on drops/puddles
	float3 col_sum = 0.0f;
	float w_sum = 0.0f;
	if (g_scale == 1u)
	{
		const float4 hc = hist_tex[clamp(int2(id.xy), int2(0, 0), refl_dim - 1)];
		if ((g_skip_flags & 4u) != 0u) // RTX: DLSS Ray Reconstruction denoises: the raw sample
		{
			g_out[id.xy] = hc.a > 0.0f ? float4(max(hc.rgb, 0.0f), 1.0f) : 0.0f;
			return;
		}
		if (surf_m.rough <= 0.04f && hc.a > 0.0f)
		{
			g_out[id.xy] = float4(max(hc.rgb, 0.0f), 1.0f);
			return;
		}
		if (hc.a > 0.0f)
		{
			col_sum = hc.rgb * 1.5f;
			w_sum = 1.5f;
		}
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
		[unroll] for (int oy = 0; oy < 2; ++oy)
		{
			[unroll] for (int ox = 0; ox < 2; ++ox)
			{
				const int2 rp = clamp(r0 + int2(ox, oy), int2(0, 0), refl_dim - 1);
				const float4 hs = hist_tex[rp];
				if (hs.a <= 0.0f)
					continue;
				const int2 fp = clamp(rp * int(g_scale), int2(0, 0), full_dim - 1);
				const float4 fgb = g_position[fp];
				if (!(fgb.z > 0.01f) || abs(fgb.z - depth) > z_tol)
					continue;
				const float3 fn = rt_unpack_gbuf_normal(fgb.xy);
				const float nw = pow(saturate(dot(center_n, fn)), 4.0f);
				const float zw = saturate(1.0f - abs(fgb.z - depth) / z_tol);
				const float w = max(bw[oy * 2 + ox], 0.08f) * nw * zw;
				if (w > 1e-4f)
				{
					col_sum += hs.rgb * w;
					w_sum += w;
				}
			}
		}
	}

	if (surf_m.rough > 0.04f)
	{
		const int2 base_refl = clamp(int2(id.xy / g_scale), int2(0, 0), refl_dim - 1);
		const int step = int(clamp(round(surf_m.rough * (g_scale == 1u ? 5.0f : 3.0f)), 1.0f, g_scale == 1u ? 3.0f : 2.0f));
		const float rough_w = smoothstep(0.04f, 0.18f, surf_m.rough);
		const float n_exp = lerp(10.0f, 2.5f, saturate(surf_m.rough * 1.8f));
		[unroll] for (int dy = -2; dy <= 2; ++dy)
		{
			[unroll] for (int dx = -2; dx <= 2; ++dx)
			{
				if (dx == 0 && dy == 0)
					continue;
				const int2 rp = clamp(base_refl + int2(dx, dy) * step, int2(0, 0), refl_dim - 1);
				const float4 hs = hist_tex[rp];
				if (hs.a <= 0.0f)
					continue;
				const int2 fp = clamp(rp * int(g_scale), int2(0, 0), full_dim - 1);
				const float4 fgb = g_position[fp];
				if (!(fgb.z > 0.01f) || abs(fgb.z - depth) > z_tol)
					continue;
				const float3 fn = rt_unpack_gbuf_normal(fgb.xy);
				const float nw = pow(saturate(dot(center_n, fn)), n_exp);
				const float zw = saturate(1.0f - abs(fgb.z - depth) / z_tol);
				const float d2 = float(dx * dx + dy * dy);
				const float dw = exp(-0.18f * d2) * rough_w;
				const float w = nw * zw * dw;
				if (w > 1e-4f)
				{
					col_sum += hs.rgb * w;
					w_sum += w;
				}
			}
		}
	}

	if (w_sum <= 1e-5f)
	{
		g_out[id.xy] = float4(0.0f, 0.0f, 0.0f, 0.0f);
		return;
	}
	g_out[id.xy] = float4(max(col_sum / w_sum, 0.0f), 1.0f);
}
