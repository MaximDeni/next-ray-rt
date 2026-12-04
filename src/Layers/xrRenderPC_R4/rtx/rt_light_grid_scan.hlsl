// RTX: 2-level exclusive prefix sum over 16384 light grid cells (64 groups x 256 threads).
cbuffer Constants : register(b0)
{
	uint g_pass;           // 0: local scan, 1: scan group sums (64), 2: add group sums
	uint g_counts_uav;
	uint g_offsets_uav;
	uint g_group_sums_uav;
	uint g_indices_uav;
	uint g_max_indices;
};

groupshared uint gs_data[256];

void blelloch_exclusive_256(uint tid, uint n)
{
	uint offset = 1u;
	for (uint d = n >> 1u; d > 0u; d >>= 1u)
	{
		GroupMemoryBarrierWithGroupSync();
		if (tid < d)
		{
			const uint ai = offset * (2u * tid + 1u) - 1u;
			const uint bi = offset * (2u * tid + 2u) - 1u;
			gs_data[bi] += gs_data[ai];
		}
		offset <<= 1u;
	}
	GroupMemoryBarrierWithGroupSync();
	if (tid == 0u)
		gs_data[n - 1u] = 0u;
	for (uint d2 = 1u; d2 < n; d2 <<= 1u)
	{
		offset >>= 1u;
		GroupMemoryBarrierWithGroupSync();
		if (tid < d2)
		{
			const uint ai = offset * (2u * tid + 1u) - 1u;
			const uint bi = offset * (2u * tid + 2u) - 1u;
			const uint t = gs_data[ai];
			gs_data[ai] = gs_data[bi];
			gs_data[bi] += t;
		}
	}
	GroupMemoryBarrierWithGroupSync();
}

[numthreads(256, 1, 1)]
void main(uint3 id : SV_DispatchThreadID, uint3 gid : SV_GroupID, uint3 gtid : SV_GroupThreadID)
{
	if (g_pass == 0u)
	{
		RWStructuredBuffer<uint> counts = ResourceDescriptorHeap[g_counts_uav];
		RWStructuredBuffer<uint> offsets = ResourceDescriptorHeap[g_offsets_uav];
		RWStructuredBuffer<uint> group_sums = ResourceDescriptorHeap[g_group_sums_uav];

		const uint v = (id.x < 16384u) ? counts[id.x] : 0u;
		gs_data[gtid.x] = v;
		GroupMemoryBarrierWithGroupSync();

		blelloch_exclusive_256(gtid.x, 256u);

		if (gtid.x == 255u)
			group_sums[gid.x] = gs_data[255u] + v;
		if (id.x < 16384u)
			offsets[id.x] = gs_data[gtid.x];
	}
	else if (g_pass == 1u)
	{
		RWStructuredBuffer<uint> group_sums = ResourceDescriptorHeap[g_group_sums_uav];
		gs_data[gtid.x] = (gtid.x < 64u) ? group_sums[gtid.x] : 0u;
		GroupMemoryBarrierWithGroupSync();

		blelloch_exclusive_256(gtid.x, 64u);

		if (gtid.x < 64u)
			group_sums[gtid.x] = gs_data[gtid.x];
	}
	else
	{
		RWStructuredBuffer<uint> offsets = ResourceDescriptorHeap[g_offsets_uav];
		RWStructuredBuffer<uint> group_sums = ResourceDescriptorHeap[g_group_sums_uav];
		if (id.x < 16384u)
			offsets[id.x] += group_sums[gid.x];
	}
}
