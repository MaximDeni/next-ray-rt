// DDGI Pass 2b (cs_6_6): update 16x16 Chebyshev distance moments + 1px border, relocation and classification.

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
groupshared float2 sh_tile[18][18];

[numthreads(18, 18, 1)]
void main(uint3 gid : SV_GroupID, uint3 ltid : SV_GroupThreadID)
{
	const uint slot = gid.x;
	if (slot >= g_batch_count)
		return;

	const uint local_idx = ltid.y * 18u + ltid.x;
	const uint rcount = min(g_rays_per_probe, 128u);
	if (local_idx < rcount)
	{
		StructuredBuffer<float4> rays = ResourceDescriptorHeap[g_rays_srv];
		sh_rays[local_idx] = rays[slot * g_rays_per_probe + local_idx];
		sh_dirs[local_idx] = rt_probe_ray_dir(local_idx, g_rays_per_probe, g_frame_idx);
	}

	StructuredBuffer<GIProbeTask> tasks = ResourceDescriptorHeap[g_tasks_srv];
	const GIProbeTask task = tasks[slot];
	const uint pid = task.packed & 0xFFFFu;
	const bool is_reset = (task.packed & 0x10000u) != 0u;
	const int2 origin = int2(int((pid & 63u) * 18u), int((pid >> 6) * 18u));
	const float clamp_dist = task.spacing * 2.5f;

	GroupMemoryBarrierWithGroupSync();

	RWTexture2D<float2> dist_uav = ResourceDescriptorHeap[g_dist_uav];
	const bool inner = (ltid.x >= 1u && ltid.x <= 16u && ltid.y >= 1u && ltid.y <= 16u);
	if (inner)
	{
		const float2 e = ((float2(ltid.xy - 1u) + 0.5f) / 16.0f) * 2.0f - 1.0f;
		const float3 N = rt_oct_decode(e);

		float2 sum_m = 0.0f;
		float sum_w = 0.0f;
		for (uint r = kGIFixedRays; r < rcount; ++r) // fixed rays are for relocation/classification only
		{
			const float raw_d = sh_rays[r].w;
			// Backface distance (< 0) marks an immediate obstacle so Chebyshev blocks leaking through walls
			const float d = (raw_d < 0.0f) ? 0.0f : min(raw_d, clamp_dist);
			const float cos_w = max(0.0f, dot(N, sh_dirs[r]));
			const float w = (cos_w > 0.0f) ? pow(cos_w, 10.0f) : 0.0f;
			sum_m += float2(d, d * d) * w;
			sum_w += w;
		}
		const float2 cur_m = (sum_w > 1e-6f) ? (sum_m / sum_w) : float2(clamp_dist, clamp_dist * clamp_dist);
		float2 out_m = cur_m;
		if (!is_reset)
		{
			const float2 prev_m = dist_uav[origin + int2(ltid.xy)].xy;
			// RTX: running mean for new probes, update count from the irradiance atlas alpha (written by the irr
			// pass of this same batch without a barrier, so it may already be n+1: harmless for the mean)
			RWTexture2D<float4> irr_cnt = ResourceDescriptorHeap[g_irr_uav];
			const float n = clamp(irr_cnt[int2(int((pid & 63u) * 10u) + 1, int((pid >> 6) * 10u) + 1)].a, 1.0f, 64.0f);
			out_m = lerp(cur_m, prev_m, min(g_hysteresis, n / (n + 1.0f)));
		}
		sh_tile[ltid.y][ltid.x] = out_m;
		dist_uav[origin + int2(ltid.xy)] = out_m;
	}

	// Probe relocation & classification (computed once by thread 0), following NVIDIA RTXGI (ProbeRelocationCS /
	// ProbeClassificationCS): only the kGIFixedRays never-rotated rays are used, so for a static scene the result is
	// deterministic and the probe settles instead of jumping with every random ray set (dancing dark cells).
	// state.xyz: relocation offset; state.w: kGIBackfaceLimit - backface ratio of the fixed rays (<= 0: probe off).
	if (local_idx == 0u)
	{
		RWTexture2D<float4> state_uav = ResourceDescriptorHeap[g_state_uav];
		const int2 st_coord = int2(int(pid & 63u), int(pid >> 6));
		float4 st = is_reset ? float4(0.0f, 0.0f, 0.0f, kGIBackfaceLimit) : state_uav[st_coord];

		const uint nfix = min(rcount, kGIFixedRays);
		uint back_cnt = 0u;
		float back_d = 1e27f;
		float3 back_dir = 0.0f;
		float front_min = 1e27f;
		float3 front_min_dir = 0.0f;
		float front_max = -1.0f;
		float3 front_max_dir = 0.0f;
		for (uint r = 0u; r < nfix; ++r)
		{
			const float d = sh_rays[r].w;
			const float3 rdir = sh_dirs[r];
			if (d < 0.0f)
			{
				back_cnt++;
				const float bd = -d * 5.0f; // the trace stores -t * 0.2 for back faces
				if (bd < back_d) { back_d = bd; back_dir = rdir; }
			}
			else
			{
				if (d < front_min) { front_min = d; front_min_dir = rdir; }
				if (d > front_max) { front_max = d; front_max_dir = rdir; }
			}
		}
		const float ratio = float(back_cnt) / float(max(nfix, 1u));
		// light smoothing only for slowly moving geometry (wind); the fixed rays themselves are stable
		const float prev_ratio = kGIBackfaceLimit - st.w;
		const float sm_ratio = is_reset ? ratio : lerp(ratio, prev_ratio, 0.5f);
		st.w = kGIBackfaceLimit - sm_ratio;

		const float min_front = 0.3f * task.spacing;
		float3 full = st.xyz;
		bool have = false;
		if (back_cnt > 0u && ratio > kGIBackfaceLimit)
		{
			full = st.xyz + back_dir * (back_d + min_front * 0.5f); // step through the wall seen from behind
			have = true;
		}
		else if (front_min < min_front)
		{
			if (dot(front_min_dir, front_max_dir) <= 0.0f)
			{
				full = st.xyz + front_max_dir * min(front_max, 1.0f);
				have = true;
			}
		}
		else if (front_min > min_front)
		{
			const float off_len = length(st.xyz);
			if (off_len > 1e-4f)
			{
				const float move_back = min(front_min - min_front, off_len);
				full = st.xyz - (st.xyz / off_len) * move_back; // drift back to the grid point when it is free
				have = true;
			}
		}
		if (have)
		{
			const float3 n = full / task.spacing;
			if (dot(n, n) < 0.2025f) // accept within 45 % of a cell, otherwise keep the old offset
				st.xyz = full;
		}
		state_uav[st_coord] = st;
	}

	GroupMemoryBarrierWithGroupSync();

	if (!inner)
	{
		uint sx = ltid.x;
		uint sy = ltid.y;
		if ((sx == 0u || sx == 17u) && (sy == 0u || sy == 17u))
		{
			sx = (sx == 0u) ? 16u : 1u;
			sy = (sy == 0u) ? 16u : 1u;
		}
		else if (sx == 0u || sx == 17u)
		{
			sx = (sx == 0u) ? 1u : 16u;
			sy = 17u - sy;
		}
		else
		{
			sx = 17u - sx;
			sy = (sy == 0u) ? 1u : 16u;
		}
		dist_uav[origin + int2(ltid.xy)] = sh_tile[sy][sx];
	}
}
