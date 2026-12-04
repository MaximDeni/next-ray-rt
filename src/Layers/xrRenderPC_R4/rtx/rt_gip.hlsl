// RTX: indirect diffuse per pixel (cs_6_6, -enable-16bit-types): cosine rays from the pixel's surface; at the hit
// the radiance leaving it comes from the SHaRC cache. A miss sees the sky. Output: rgb = the mean incoming radiance (the
// quantity the probes store), a = mean hit distance (NRD REBLUR's hitT), a < 0 for a pixel without GI (sky, HUD).
// RTX, as NVIDIA advises: the direct light at the hit (sun with its shadow ray, one stochastic lamp) is evaluated
// here, the cache gives only what arrived there indirectly (rt_sharc_update). A hit closer than a cache voxel uses the
// cache all the same: only the indirect part can leak there, and the second traced bounce cost two more rays.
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
	const uint rays = clamp(g_aux0 & 255u, 1u, 4u);
	// RTX: rt_gi_bleed, saturation of the surfaces the GI rays hit (artistic, set by eye): GAMMA's textures are dark
	// and nearly grey, a blue box beside a torch-lit brown wall gave no visible tint; energy (luminance) is kept
	const float bleed = float((g_aux0 >> 8u) & 1023u) * 0.01f;
	// RTX: rt_gi_bleed_sky, the same saturation for the light the hit gets from the cache (sky and further bounces)
	const float bleed_sky = float((g_aux0 >> 18u) & 1023u) * 0.01f;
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
			// RTX: GAMMA's ambient cubemap was made bright to stand in for the bounce the raster lacks; with real
			// bounces on top it drowned the colour bleed. rt_gi_sky / rt_gi_bounce rebalance the final gather only.
			if ((g_aux1 & 4u) == 0u) sum += rt_gi_sky_miss(dir) * g_gi_sky; // bit 2 drops the sky (bounces only)
			hit_sum += 300.0f;
			continue;
		}
		hit_sum += t;
		if (!front && (hs.flags & kGeomTwoSided) == 0u)
			continue; // the back of a one-sided wall: no light from it
		if ((g_light_grid_active & 12u) == 12u && any(hs.emission > 0.0f) && rt_is_active_area_emitter(hs.hit_inst, hs.hit_geom))
			hs.emission = 0.0f; // ReSTIR DI already samples this emissive directly as an area light
		const float3 hp = pos + dir * t + hs.normal * 0.01f;
		{
			const float lum = dot(hs.albedo, float3(0.2126f, 0.7152f, 0.0722f));
			hs.albedo = max(lerp(lum.xxx, hs.albedo, bleed), 0.0f);
			const float lum2 = dot(hs.albedo, float3(0.2126f, 0.7152f, 0.0722f));
			hs.albedo *= lum / max(lum2, 1e-4f);
		}
		float3 l = gip_direct(hs, hp, mask & ~8u, rng);
		float3 ind = 0.0f;
		bool ok = false;
		// RTX, SHaRC Integration.md: a segment shorter than the cache voxel must not read the cache (the voxel
		// holds the receiver's own surroundings, the near colour bleed drowns in it); trace one more cosine bounce from
		// the hit instead. Only short hits pay for it (g_aux1 bit 1, rt_gi_shade 2)
		const float vsize = HashGridGetVoxelSize(HashGridGetLevel(hp, params.hashGridParameters), params.hashGridParameters);
		if ((g_aux1 & 2u) != 0u && t < vsize)
		{
			const float3 d2 = gip_cosine_dir(hs.normal, gip_rand(rng), gip_rand(rng));
			float t2;
			bool f2;
			HitSurface h2;
			float3 l2 = 0.0f;
			if (!gip_trace(hp, d2, 300.0f, mask, RAY_FLAG_NONE, t2, h2, f2))
				l2 = rt_gi_sky_miss(d2);
			else if (f2 || (h2.flags & kGeomTwoSided) != 0u)
			{
				const float3 hp2 = hp + d2 * t2 + h2.normal * 0.01f;
				l2 = gip_direct(h2, hp2, mask & ~8u, rng);
				float3 ind2 = 0.0f;
				bool ok2 = false;
				if ((h2.flags & kGeomDyn) == 0u)
				{
					SharcHitData hit2;
					hit2.positionWorld = hp2;
					hit2.normalWorld = h2.normal;
					hit2.emissive = 0.0f;
					ok2 = SharcGetCachedRadiance(params, hit2, ind2, false);
				}
				l2 += ok2 ? ind2 : gip_fallback_indirect(h2);
			}
			ind = hs.albedo * l2;
			ok = true;
		}
		else if ((hs.flags & kGeomDyn) == 0u)
		{
			SharcHitData hit;
			hit.positionWorld = hp;
			hit.normalWorld = hs.normal;
			hit.emissive = 0.0f;
			ok = SharcGetCachedRadiance(params, hit, ind, false);
			if (ok)
			{
				const float il = dot(ind, float3(0.2126f, 0.7152f, 0.0722f));
				float3 is = max(lerp(il.xxx, ind, bleed_sky), 0.0f);
				ind = is * (il / max(dot(is, float3(0.2126f, 0.7152f, 0.0722f)), 1e-6f));
			}
		}
		l += ok ? ind : gip_fallback_indirect(hs);
		if ((g_aux1 & 8u) == 0u) sum += l * g_gi_bounce; // bit 3 drops the bounces (sky only)
	}
	out_tex[id.xy] = float4(max(sum / float(rays), 0.0f), hit_sum / float(rays));
}
