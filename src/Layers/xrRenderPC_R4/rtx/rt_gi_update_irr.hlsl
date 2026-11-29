// DDGI Pass 2a (cs_6_6): update 8x8 irradiance octahedral map + 1px border per updated probe.

#include "rt_common.hlsli"

cbuffer GIConstants : register(b0)
{
	uint g_batch_count;
	uint g_rays_per_probe;
	uint g_frame_idx;
	uint g_mask;
	uint g_tasks_srv;
	uint g_rays_srv;
	float g_hysteresis;
	float g_max_ray_dist;
	uint g_irr_uav;
	uint g_dist_uav;
	uint g_state_uav;
	uint g_pad;
};

groupshared float4 sh_rays[128];
groupshared float3 sh_dirs[128];
groupshared float3 sh_tile[10][10];

[numthreads(10, 10, 1)]
void main(uint3 gid : SV_GroupID, uint3 ltid : SV_GroupThreadID)
{
	const uint slot = gid.x;
	if (slot >= g_batch_count)
		return;

	const uint local_idx = ltid.y * 10u + ltid.x;
	const uint rcount = min(g_rays_per_probe, 128u);
	if (local_idx < rcount)
	{
		StructuredBuffer<float4> rays = ResourceDescriptorHeap[g_rays_srv];
		sh_rays[local_idx] = rays[slot * g_rays_per_probe + local_idx];
		sh_dirs[local_idx] = rt_probe_ray_dir(local_idx, g_rays_per_probe, g_frame_idx);
	}
	else if (local_idx == 99u)
	{
		// Threadgroup has 100 threads: if rcount > 100, last threads load the extra rays
	}
	if (rcount > 100u && local_idx + 100u < rcount)
	{
		StructuredBuffer<float4> rays = ResourceDescriptorHeap[g_rays_srv];
		sh_rays[local_idx + 100u] = rays[slot * g_rays_per_probe + local_idx + 100u];
		sh_dirs[local_idx + 100u] = rt_probe_ray_dir(local_idx + 100u, g_rays_per_probe, g_frame_idx);
	}

	StructuredBuffer<GIProbeTask> tasks = ResourceDescriptorHeap[g_tasks_srv];
	const GIProbeTask task = tasks[slot];
	const uint pid = task.packed & 0xFFFFu;
	const bool is_reset = (task.packed & 0x10000u) != 0u;
	const int2 origin = int2(int((pid & 63u) * 10u), int((pid >> 6) * 10u));

	GroupMemoryBarrierWithGroupSync();

	RWTexture2D<float4> irr_uav = ResourceDescriptorHeap[g_irr_uav];
	const bool inner = (ltid.x >= 1u && ltid.x <= 8u && ltid.y >= 1u && ltid.y <= 8u);
	if (inner)
	{
		const float2 e = ((float2(ltid.xy - 1u) + 0.5f) / 8.0f) * 2.0f - 1.0f;
		const float3 N = rt_oct_decode(e);

		float3 sum_rad = 0.0f;
		float sum_w = 0.0f;
		for (uint r = kGIFixedRays; r < rcount; ++r) // fixed rays are for relocation/classification only
		{
			const float4 ray = sh_rays[r];
			if (ray.w < 0.0f)
				continue; // ignore backface hits when integrating irradiance
			const float w = max(0.0f, dot(N, sh_dirs[r]));
			sum_rad += ray.rgb * w;
			sum_w += w;
		}
		const float3 cur_lin = (sum_w > 1e-5f) ? (sum_rad / sum_w) : 0.0f;
		const float3 cur_enc = float3(
			cur_lin.r > 0.0f ? pow(cur_lin.r, 1.0f / kGIIrrGamma) : 0.0f,
			cur_lin.g > 0.0f ? pow(cur_lin.g, 1.0f / kGIIrrGamma) : 0.0f,
			cur_lin.b > 0.0f ? pow(cur_lin.b, 1.0f / kGIIrrGamma) : 0.0f);

		float3 out_enc = cur_enc;
		float upd = 1.0f;
		if (!is_reset)
		{
			const float4 prev = irr_uav[origin + int2(ltid.xy)];
			const float3 prev_enc = prev.rgb;
			// RTX: a probe that has just appeared (scrolled-in plane) holds one noisy 64-ray estimate without
			// multi-bounce light; with the scene hysteresis it stayed visibly darker for seconds (the cell-sized dark
			// squares at the camera). The first updates are a running mean instead (hysteresis n/(n+1)), as the
			// "newly awake" state of Majercik et al. 2021 converges new probes quickly. alpha counts updates.
			const float n = clamp(prev.a, 1.0f, 64.0f);
			upd = n + 1.0f;
			const float h = min(g_hysteresis, n / (n + 1.0f));
			// RTX: no per-probe "big delta" shortcut: the noise of 64 random rays at a sunlit patch is a big delta too and
			// made probes near windows boil. Real lighting jumps (weather, time) lower g_hysteresis globally (CPU side).
			out_enc = lerp(cur_enc, prev_enc, h);
		}
		sh_tile[ltid.y][ltid.x] = out_enc;
		irr_uav[origin + int2(ltid.xy)] = float4(out_enc, min(upd, 64.0f));
	}

	GroupMemoryBarrierWithGroupSync();

	if (!inner)
	{
		uint sx = ltid.x;
		uint sy = ltid.y;
		if ((sx == 0u || sx == 9u) && (sy == 0u || sy == 9u))
		{
			sx = (sx == 0u) ? 8u : 1u;
			sy = (sy == 0u) ? 8u : 1u;
		}
		else if (sx == 0u || sx == 9u)
		{
			sx = (sx == 0u) ? 1u : 8u;
			sy = 9u - sy;
		}
		else
		{
			sx = 9u - sx;
			sy = (sy == 0u) ? 1u : 8u;
		}
		irr_uav[origin + int2(ltid.xy)] = float4(sh_tile[sy][sx], 1.0f);
	}
}
