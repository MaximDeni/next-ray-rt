// DDGI Pass 1 (cs_6_6): trace spherical Fibonacci rays per updated probe, evaluate rt_shade_hit
// (with previous-frame multi-bounce indirect GI), and flag back-faces for relocation/classification.

#include "rt_common.hlsli"

RaytracingAccelerationStructure g_scene : register(t0);

cbuffer GIConstants : register(b0)
{
	uint g_batch_count;
	uint g_rays_per_probe;
	uint g_frame_idx;
	uint g_mask;
	uint g_tasks_srv;
	uint g_rays_uav;
	float g_hysteresis;
	float g_max_ray_dist;
	uint g_irr_uav;
	uint g_dist_uav;
	uint g_state_uav;
	uint g_pad;
};

[numthreads(64, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	const uint tid = id.x;
	const uint total = g_batch_count * g_rays_per_probe;
	if (tid >= total)
		return;

	const uint slot = tid / g_rays_per_probe;
	const uint ray_idx = tid % g_rays_per_probe;

	StructuredBuffer<GIProbeTask> tasks = ResourceDescriptorHeap[g_tasks_srv];
	const GIProbeTask task = tasks[slot];
	const uint pid = task.packed & 0xFFFFu;
	const bool is_reset = (task.packed & 0x10000u) != 0u;

	float3 offset = 0.0f;
	if (!is_reset && g_gi_state_srv != 0xFFFFFFFFu)
	{
		Texture2D<float4> state_tex = ResourceDescriptorHeap[g_gi_state_srv];
		offset = state_tex.Load(int3(int(pid & 63u), int(pid >> 6), 0)).xyz;
	}

	const float3 origin = task.base_world_pos + offset;
	const float3 dir = rt_probe_ray_dir(ray_idx, g_rays_per_probe, g_frame_idx);

	RayDesc ray;
	ray.Origin = origin;
	ray.Direction = dir;
	ray.TMin = 0.01f;
	ray.TMax = g_max_ray_dist;

	// RTX: foliage (alpha-tested two-sided: bushes, crowns, grass) is semi-transparent for probe rays. Opaque leaves
	// turned probes inside bushes and crowns black (all rays end on shaded leaves a few cm away), and their sharp
	// visibility cut gave cell-sized dark squares on the ground below. Stochastic transparency darkens the probe by the
	// foliage density instead and spreads its depth moments, so the Chebyshev test fades softly. The fixed rays
	// (relocation/classification) ignore foliage: a probe in a bush is not "inside a wall".
	const bool fixed_ray = ray_idx < kGIFixedRays;
	uint rng = (pid * 9781u + ray_idx * 6271u + g_frame_idx * 26699u) | 1u;
	RayQuery<RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> q;
	q.TraceRayInline(g_scene, RAY_FLAG_NONE, g_mask, ray);
	while (q.Proceed())
	{
		const uint c_inst = q.CandidateInstanceID();
		const uint c_geom = q.CandidateGeometryIndex();
		if (!rt_alpha_pass(c_inst, c_geom, q.CandidatePrimitiveIndex(), q.CandidateTriangleBarycentrics()))
			continue;
		GeomInfo cg;
		if (rt_lookup_geom(c_inst, c_geom, cg) && rt_is_foliage(cg.flags)) // RTX: semantic foliage, not every two-sided tree instance
		{
			if (fixed_ray)
				continue;
			rng = rng * 747796405u + 2891336453u;
			const uint h = ((rng >> ((rng >> 28u) + 4u)) ^ rng) * 277803737u;
			if (float((h >> 8) & 0xFFFFu) * (1.0f / 65536.0f) >= kGIFoliageOpacity)
				continue;
		}
		q.CommitNonOpaqueTriangleHit();
	}

	float3 radiance = 0.0f;
	float dist = g_max_ray_dist;

	if (q.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
	{
		const float t = q.CommittedRayT();
		HitSurface surf;
		const bool has_mat = rt_hit_surface(q.CommittedInstanceID(), q.CommittedGeometryIndex(), q.CommittedPrimitiveIndex(),
		                                    q.CommittedTriangleBarycentrics(), q.CommittedObjectToWorld3x4(), dir, surf);
		rt_gi_material(surf);
		const bool front = q.CommittedTriangleFrontFace();
		if (!front && (surf.flags & kGeomTwoSided) == 0u)
		{
			// Inside solid / behind single-sided wall: report negative distance to push relocation & classify OFF
			radiance = 0.0f;
			dist = -t * 0.2f;
		}
		else
		{
			dist = t;
			if (has_mat && ray_idx >= kGIFixedRays) // fixed rays only measure distances (relocation/classification)
			{
				const float3 hit_pos = origin + dir * t;
				// RTX: new (reset) probes take the bounce from the volume as well: their neighbours are valid, and
				// without it the first estimate lacked all multi-bounce light and the new plane came out dark.
				// Multi-bounce indirect light (without the display intensity, or the bounce loop would gain energy) from previous frame's probe volume; sky handled via probe miss rays
				const float3 prev_indirect = (rt_gi_irradiance(hit_pos, surf.normal, -dir) * (0.85f / max(g_gi_intensity, 1e-3f)));
				radiance = rt_shade_hit(surf, hit_pos, prev_indirect, g_scene, g_mask, false);
				// RTX: lamps and fires light the hit as well, so their light bounces through the probes
				rng = rng * 747796405u + 2891336453u;
				radiance += surf.albedo * rt_local_lights(surf, hit_pos, g_scene, g_mask, float((rng >> 8) & 0xFFFFu) * (1.0f / 65536.0f));
			}
		}
	}
	else
	{
		// RTX: rt_gi_probe_sky 1 = the same visible sky as the per-pixel GI (rt_gip_common rt_gi_sky_miss)
		radiance = ((g_probe_sky_vis != 0u) ? rt_sky_visible(dir, 5.0f, 1.0f) : rt_sky_probe_radiance(dir)) * rt_sky_cie_weight(dir);
		dist = g_max_ray_dist;
	}

	RWStructuredBuffer<float4> out_rays = ResourceDescriptorHeap[g_rays_uav];
	out_rays[tid] = float4(min(radiance, 64.0f), dist);
}
