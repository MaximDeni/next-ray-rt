// RTX: per-pixel GI without a denoiser, for DLSS Ray Reconstruction (it denoises the lit image itself): rt_gip's raw
// gather -> $user$rtx_gip (rgb mean incoming radiance, a = 1 where valid), cs_6_6, at the render resolution. The trace
// runs at the render resolution under rt_rr_full 1 (independent samples per pixel, DLSS-RR Integration Guide 3.5); at
// half trace resolution each pixel takes the one of its 2x2 trace samples nearest in depth, as rt_gip_nrd_out does.

#include "rt_common.hlsli"

Texture2D<float4> g_position : register(t1);

cbuffer Constants : register(b0)
{
	uint g_w;         // 0: render resolution
	uint g_h;         // 1
	uint g_frame;     // 2: frame index (stochastic upsampling)
	uint g_raw_srv;   // 3: rt_gip output (a < 0 without GI)
	uint g_out_uav;   // 4
	float g_max_dist; // 5
	uint g_scale;     // 6: trace pixel step
	uint g_rw;        // 7: trace resolution
	uint g_rh;        // 8
};

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= g_w || id.y >= g_h)
		return;
	RWTexture2D<float4> out_tex = ResourceDescriptorHeap[g_out_uav];
	Texture2D<float4> raw_tex = ResourceDescriptorHeap[g_raw_srv];
	const float depth = g_position[id.xy].z;
	if (!(depth > 0.01f) || depth > g_max_dist)
	{
		out_tex[id.xy] = 0.0f;
		return;
	}
	const uint scale = max(g_scale, 1u);
	// RTX: at half trace resolution a fixed pick (the nearest sample in depth) copied one noisy sample onto a 2x2
	// block: correlated noise DLSS RR cannot tell from detail (boiling in motion, on far detail and moving objects). Each
	// pixel now draws one of the depth-compatible trace samples around it at random every frame (weight by depth
	// closeness): the same number of rays, the noise of neighbours no longer identical.
	int2 cand[4];
	float cw[4];
	uint nc = 0u;
	float wsum = 0.0f;
	int2 nearest = int2(-1, -1); // fallback when no sample is depth-compatible (edges): the nearest in depth
	float nearest_dz = 1e30f;
	const int2 base = int2(id.xy / scale);
	const int n = scale > 1u ? 1 : 0;
	const float tol = max(0.10f, depth * 0.05f);
	for (int dy = 0; dy <= n; ++dy)
		for (int dx = 0; dx <= n; ++dx)
		{
			const int2 lp = clamp(base + int2(dx, dy) - int2((id.x % scale) == 0u ? dx : 0, (id.y % scale) == 0u ? dy : 0),
			                      int2(0, 0), int2(int(g_rw) - 1, int(g_rh) - 1));
			if (raw_tex[lp].a < 0.0f)
				continue;
			const uint2 fp = min(uint2(lp) * scale, uint2(g_w - 1u, g_h - 1u));
			const float dz = abs(g_position[fp].z - depth) / tol;
			if (dz < nearest_dz)
			{
				nearest_dz = dz;
				nearest = lp;
			}
			const float w = exp(-dz * dz);
			if (w < 1e-3f)
				continue;
			cand[nc] = lp;
			cw[nc] = w;
			wsum += w;
			nc++;
		}
	int2 best = nearest;
	if (nc > 0u)
	{
		const float u = rt_white2(id.xy, g_frame, 0x6Du).x * wsum;
		float acc = 0.0f;
		best = cand[nc - 1u];
		for (uint k = 0u; k < nc; ++k)
		{
			acc += cw[k];
			if (u < acc)
			{
				best = cand[k];
				break;
			}
		}
	}
	if (best.x < 0)
	{
		out_tex[id.xy] = 0.0f;
		return;
	}
	out_tex[id.xy] = float4(max(raw_tex[best].rgb, 0.0f), 1.0f);
}
