// RTX: fill light index lists per world grid cell using precomputed exclusive prefix offsets.
#include "rt_common.hlsli"

cbuffer Constants : register(b0)
{
	uint g_pass;
	uint g_counts_uav;
	uint g_offsets_uav;
	uint g_group_sums_uav;
	uint g_indices_uav;
	uint g_max_indices;
	uint g_lights_srv;
	uint g_lights_base;
	uint g_lights_total;
	uint3 g_grid_pad;
	float3 g_grid_origin;
	float g_grid_cell;
};

struct GridLight
{
	float3 pos;
	float range;
	float3 dir;
	float cos_full;
};

groupshared GridLight gs_lights[256];

bool cell_overlaps(GridLight gl, float3 bmin, float3 bmax, float3 bcenter, float cell_r)
{
	const float3 d = gl.pos - clamp(gl.pos, bmin, bmax);
	if (dot(d, d) > gl.range * gl.range)
		return false;
	if (gl.cos_full > -1.5f)
	{
		const float3 to_c = bcenter - gl.pos;
		const float dist2 = dot(to_c, to_c);
		if (dist2 > cell_r * cell_r)
		{
			const float dist = sqrt(dist2);
			const float sin_b = min(cell_r / dist, 1.0f);
			const float cos_b = sqrt(max(0.0f, 1.0f - sin_b * sin_b));
			const float cos_a = gl.cos_full;
			if (cos_a + cos_b > 0.0f)
			{
				const float sin_a = sqrt(max(0.0f, 1.0f - cos_a * cos_a));
				const float min_cos = cos_a * cos_b - sin_a * sin_b;
				if (dot(to_c / dist, gl.dir) < min_cos)
					return false;
			}
		}
	}
	return true;
}

[numthreads(256, 1, 1)]
void main(uint3 id : SV_DispatchThreadID, uint3 gtid : SV_GroupThreadID)
{
	const uint cell = id.x;
	const uint ix = cell & 31u;
	const uint iz = (cell >> 5u) & 31u;
	const uint iy = cell >> 10u;

	const float3 bmin = g_grid_origin + float3(ix, iy, iz) * g_grid_cell;
	const float3 bmax = bmin + g_grid_cell;
	const float3 bcenter = (bmin + bmax) * 0.5f;
	const float cell_r = g_grid_cell * 0.8660254f;

	RWStructuredBuffer<uint> offsets = ResourceDescriptorHeap[g_offsets_uav];
	RWStructuredBuffer<uint> counts = ResourceDescriptorHeap[g_counts_uav];
	RWStructuredBuffer<uint> indices = ResourceDescriptorHeap[g_indices_uav];
	StructuredBuffer<GILight> lights = ResourceDescriptorHeap[g_lights_srv];

	const uint start = (cell < 16384u) ? offsets[cell] : 0u;
	const uint cap = (start < g_max_indices) ? (g_max_indices - start) : 0u;
	const uint total = g_lights_total;
	uint written = 0u;

	for (uint base = 0u; base < total; base += 256u)
	{
		const uint batch = min(256u, total - base);
		if (gtid.x < batch)
		{
			const GILight L = lights[g_lights_base + base + gtid.x];
			GridLight gl;
			gl.pos = L.pos;
			gl.range = L.range;
			gl.dir = L.dir;
			gl.cos_full = L.cos_full;
			gs_lights[gtid.x] = gl;
		}
		GroupMemoryBarrierWithGroupSync();

		if (cell < 16384u)
		{
			for (uint i = 0u; i < batch; ++i)
			{
				if (cell_overlaps(gs_lights[i], bmin, bmax, bcenter, cell_r))
				{
					if (written < cap)
					{
						indices[start + written] = base + i;
						++written;
					}
				}
			}
		}
		GroupMemoryBarrierWithGroupSync();
	}

	if (cell < 16384u)
		counts[cell] = written;
}
