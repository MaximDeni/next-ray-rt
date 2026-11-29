// RTX: SHaRC update (cs_6_6, -enable-16bit-types): one pixel per 5x5 block (random each frame) traces a short
// diffuse path from its primary surface and feeds the world-space radiance cache. SharcUpdateHit/Miss/SetThroughput
// propagate it back along the path.
// RTX: a vertex's own direct light (sun, lamps) goes in as "emissive": it reaches the earlier vertices but not its
// own voxel, which keeps only the indirect light (rt_gip adds the direct light of its hit itself). Moving objects are not
// written to the cache: a path that meets one ends there with the object's light as its last radiance. Grass is not in
// the update rays (swaying blades in world voxels); g_aux1 bit 0 makes the rays ignore alpha (leaves opaque, NVIDIA's
// advice for the update pass, rt_sharc_update_opaque).

#define SHARC_UPDATE 1
#define SHARC_QUERY 0
#include "rt_gip_common.hlsli"

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= g_width || id.y >= g_height)
		return;
	uint rng = gip_hash(id.x * 73856093u ^ id.y * 19349663u ^ g_frame * 83492791u);
	const uint2 px = min(id.xy * g_scale + uint2(gip_hash(rng) % g_scale, gip_hash(rng + 7u) % g_scale),
	                     uint2(g_full_w - 1u, g_full_h - 1u));

	HitSurface surf;
	float3 pos, view_dir;
	float depth;
	bool flora;
	if (!gip_primary(px, false, surf, pos, view_dir, depth, flora))
		return;
	if ((surf.flags & kGeomDyn) != 0u)
		return;

	SharcParameters params = gip_sharc_params();
	SharcState state;
	SharcInit(state);
	const uint ray_flags = (g_aux1 & 1u) != 0u ? RAY_FLAG_FORCE_OPAQUE : RAY_FLAG_NONE;
	const uint mask = g_mask & ~8u;

	const uint bounces = clamp(g_bounces, 1u, 6u);
	for (uint b = 0u; b <= bounces; ++b)
	{
		const float3 direct = gip_direct(surf, pos, mask, rng);
		SharcHitData hit;
		hit.positionWorld = pos;
		hit.normalWorld = surf.normal;
		hit.emissive = direct;
		if (!SharcUpdateHit(params, state, hit, 0.0f, gip_rand(rng)))
			return;
		if (b == bounces)
			return;
		// Lambertian bounce with cosine sampling: the segment throughput is the albedo
		SharcSetThroughput(state, surf.albedo);
		const float3 dir = gip_cosine_dir(surf.normal, gip_rand(rng), gip_rand(rng));
		float t;
		bool front;
		HitSurface next;
		if (!gip_trace(pos + surf.normal * 0.02f, dir, 300.0f, mask, ray_flags, t, next, front))
		{
			SharcUpdateMiss(params, state, rt_sky_probe_radiance(dir));
			return;
		}
		if (!front && (next.flags & kGeomTwoSided) == 0u)
			return; // inside geometry / behind a one-sided wall
		const float3 npos = pos + surf.normal * 0.02f + dir * t + next.normal * 0.01f;
		if ((next.flags & kGeomDyn) != 0u)
		{
			// the light of the moving object ends the path; the object itself stays out of the cache
			SharcUpdateMiss(params, state, gip_direct(next, npos, mask, rng) + gip_fallback_indirect(next));
			return;
		}
		pos = npos;
		surf = next;
	}
}
