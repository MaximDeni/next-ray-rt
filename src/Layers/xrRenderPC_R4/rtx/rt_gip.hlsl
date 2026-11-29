// RTX: indirect diffuse per pixel (cs_6_6, -enable-16bit-types): cosine rays from the pixel's surface; at the hit
// the radiance leaving it comes from the SHaRC cache. A miss sees the sky. Output: rgb = the mean incoming radiance (the
// quantity the probes store), a = mean hit distance (NRD REBLUR's hitT), a < 0 for a pixel without GI (sky, HUD).
// RTX, as NVIDIA advises: the direct light at the hit (sun with its shadow ray, one stochastic lamp) is evaluated
// here, the cache gives only what arrived there indirectly (rt_sharc_update). A hit closer than a cache voxel uses the
// cache all the same: only the indirect part can leak there, and the second traced bounce used before cost two more rays.
// Moving objects are not in the cache: their own direct light plus the flat ambient. No jitter inside a voxel any more:
// the denoiser does the averaging.

#define SHARC_UPDATE 0
#define SHARC_QUERY 1
#include "rt_gip_common.hlsli"

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= g_width || id.y >= g_height)
		return;
	RWTexture2D<float4> out_tex = ResourceDescriptorHeap[g_out_uav];
	const uint2 px = min(id.xy * g_scale, uint2(g_full_w - 1u, g_full_h - 1u));

	HitSurface surf;
	float3 pos, view_dir;
	float depth;
	bool flora;
	if (!gip_primary(px, true, surf, pos, view_dir, depth, flora))
	{
		out_tex[id.xy] = float4(0.0f, 0.0f, 0.0f, -1.0f);
		return;
	}

	SharcParameters params = gip_sharc_params();
	uint rng = gip_hash(id.x * 73856093u ^ id.y * 19349663u ^ g_frame * 83492791u);
	const uint rays = clamp(g_aux0, 1u, 4u);
	// RTX: grass stays out of these rays unless rt_gi_pixel_grass (g_aux1): its any-hit was most of their cost and
	// RTAO darkens grass already
	const uint mask = (g_aux1 & 1u) != 0u ? g_mask : (g_mask & ~8u);
	float3 sum = 0.0f;
	float hit_sum = 0.0f;
	for (uint r = 0u; r < rays; ++r)
	{
		const float3 dir = gip_cosine_dir(surf.normal, gip_rand(rng), gip_rand(rng));
		float t;
		bool front;
		HitSurface hs;
		if (!gip_trace(pos, dir, 300.0f, mask, RAY_FLAG_NONE, t, hs, front))
		{
			sum += rt_sky_probe_radiance(dir);
			hit_sum += 300.0f;
			continue;
		}
		hit_sum += t;
		if (!front && (hs.flags & kGeomTwoSided) == 0u)
			continue; // the back of a one-sided wall: no light from it
		const float3 hp = pos + dir * t + hs.normal * 0.01f;
		float3 l = gip_direct(hs, hp, mask & ~8u, rng);
		float3 ind = 0.0f;
		bool ok = false;
		if ((hs.flags & kGeomDyn) == 0u)
		{
			SharcHitData hit;
			hit.positionWorld = hp;
			hit.normalWorld = hs.normal;
			hit.emissive = 0.0f;
			ok = SharcGetCachedRadiance(params, hit, ind, false);
		}
		l += ok ? ind : gip_fallback_indirect(hs);
		sum += l;
	}
	out_tex[id.xy] = float4(max(sum / float(rays), 0.0f), hit_sum / float(rays));
}
