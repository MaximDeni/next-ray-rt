// RTX: NRD REBLUR_DIFFUSE output -> $user$rtx_gip (rgb = mean incoming radiance, a = 1 where valid), cs_6_6, at the
// render resolution. At half trace resolution each pixel takes the one of its 2x2 trace samples nearest in depth
// ("nearest Z" upsampling, NRD's README): a blade of grass or an edge never takes the light of the surface behind it.

#include "rt_common.hlsli"
#include "NRD.hlsli"

Texture2D<float4> g_position : register(t1);

cbuffer Constants : register(b0)
{
	uint g_w;         // 0: render resolution
	uint g_h;         // 1
	uint g_nrd_srv;   // 2: OUT_DIFF_RADIANCE_HITDIST (trace resolution)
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
	Texture2D<float4> nrd_tex = ResourceDescriptorHeap[g_nrd_srv];
	Texture2D<float4> raw_tex = ResourceDescriptorHeap[g_raw_srv];
	const float depth = g_position[id.xy].z;
	if (!(depth > 0.01f) || depth > g_max_dist)
	{
		out_tex[id.xy] = 0.0f;
		return;
	}
	int2 best = int2(-1, -1);
	float best_dz = 1e30f;
	const int2 base = int2(id.xy / g_scale);
	const int n = g_scale > 1u ? 1 : 0;
	for (int dy = 0; dy <= n; ++dy)
		for (int dx = 0; dx <= n; ++dx)
		{
			// the trace samples around this pixel: its own cell and the next ones toward it
			const int2 lp = clamp(base + int2(dx, dy) - int2((id.x % g_scale) == 0u ? dx : 0, (id.y % g_scale) == 0u ? dy : 0),
			                      int2(0, 0), int2(g_rw - 1u, g_rh - 1u));
			if (raw_tex[lp].a < 0.0f)
				continue;
			const uint2 fp = min(uint2(lp) * g_scale, uint2(g_w - 1u, g_h - 1u));
			const float dz = abs(g_position[fp].z - depth);
			if (dz < best_dz)
			{
				best_dz = dz;
				best = lp;
			}
		}
	if (best.x < 0)
	{
		out_tex[id.xy] = 0.0f;
		return;
	}
	const float4 d = REBLUR_BackEnd_UnpackRadianceAndNormHitDist(nrd_tex[best]);
	out_tex[id.xy] = float4(max(d.rgb, 0.0f), 1.0f);
}
