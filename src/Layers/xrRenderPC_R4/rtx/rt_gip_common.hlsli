// RTX: shared part of the SHaRC radiance cache passes (rt_sharc_update / rt_sharc_resolve / rt_gip):
// root constants, the SHaRC parameters from heap indices, the primary surface of a pixel and the direct light at a hit.
// SHaRC itself is NVIDIA's SDK (engine/sdk/SHARC, deployed next to these files), not part of this repository.

#ifndef RT_GIP_COMMON_HLSLI
#define RT_GIP_COMMON_HLSLI

#include "rt_common.hlsli"

RaytracingAccelerationStructure g_scene : register(t0);
Texture2D<float4> g_position : register(t1);

cbuffer GipConstants : register(b0)
{
	row_major float4x4 g_inv_view_proj; // 0..15
	float3 g_cam_pos;                   // 16..18
	float g_max_dist;                   // 19
	uint g_width;                       // 20: dispatch grid of this pass
	uint g_height;                      // 21
	uint g_frame;                       // 22
	uint g_mask;                        // 23
	float3 g_cam_dir;                   // 24..26
	uint g_full_w;                      // 27
	uint g_full_h;                      // 28
	uint g_scale;                       // 29: pixel grid step (gip: 1 or 2, update: 5)
	uint g_out_uav;                     // 30
	uint g_hash_idx;                    // 31
	uint g_accum_idx;                   // 32
	uint g_resolved_idx;                // 33
	uint g_capacity;                    // 34
	float g_sharc_scale;                // 35
	float g_gi_sky;                     // 36 RTX: rt_gi_sky, sky share of the final gather (rt_gip only)
	uint g_bounces;                     // 37
	float g_terrain_high_dist;          // 38
	float g_gi_bounce;                  // 39 RTX: rt_gi_bounce, bounce share of the final gather (rt_gip only)
	float3 g_cam_prev;                  // 40..42
	uint g_accum_frames;                // 43
	uint g_stale_frames;                // 44
	uint g_aux0;                        // 45
	uint g_aux1;                        // 46
	uint g_aux2;                        // 47
};

// RTX: what a GI ray that leaves the scene sees: the visible sky blurred to mip 5 (RTXPT step 2's env mip),
// g_aux2 bit 1 (rt_gi_shade 32) falls back to the old ambient cubemap for comparison
float3 rt_gi_sky_miss(float3 dir)
{
	return ((g_aux2 & 2u) != 0u ? rt_sky_probe_radiance(dir) : rt_sky_visible(dir, 5.0f, 1.0f)) * rt_sky_cie_weight(dir);
}

// RTX, after NVIDIA's advice (SHARC issue #7): the cache keeps only the light that arrived from further along the
// path (indirect). A vertex's own direct light reaches the earlier vertices only (SHARC_SEPARATE_EMISSIVE), and every
// query adds the direct light it evaluates at its hit itself, so lamps, the sun and moving objects answer at once.
#define SHARC_SEPARATE_EMISSIVE 1
#define SHARC_ENABLE_FADE_ACCELERATION 1
#define SHARC_SAMPLE_NUM_THRESHOLD 2 // a voxel with 1-2 samples is noise: treated as a cache miss
#include "SharcCommon.h"

SharcParameters gip_sharc_params()
{
	SharcParameters p;
	p.hashGridParameters.cameraPosition = g_cam_pos;
	p.hashGridParameters.logarithmBase = SHARC_GRID_LOGARITHM_BASE;
	p.hashGridParameters.sceneScale = g_sharc_scale;
	p.hashGridParameters.levelBias = SHARC_GRID_LEVEL_BIAS;
	p.hashGridData.capacity = g_capacity;
	p.hashGridData.hashEntriesBuffer = ResourceDescriptorHeap[g_hash_idx];
	p.radianceScale = 1000.0f;
	p.accumulationBuffer = ResourceDescriptorHeap[g_accum_idx];
	p.resolvedBuffer = ResourceDescriptorHeap[g_resolved_idx];
	return p;
}

uint gip_hash(uint x)
{
	x ^= x >> 16; x *= 0x7feb352du;
	x ^= x >> 15; x *= 0x846ca68bu;
	x ^= x >> 16;
	return x;
}

float gip_rand(inout uint s)
{
	s = gip_hash(s + 0x9e3779b9u);
	return float(s >> 8) * (1.0f / 16777216.0f);
}

float3 gip_cosine_dir(float3 n, float u1, float u2)
{
	const float sgn = n.z >= 0.0f ? 1.0f : -1.0f;
	const float a = -1.0f / (sgn + n.z);
	const float bx = n.x * n.y * a;
	const float3 t = float3(1.0f + sgn * n.x * n.x * a, sgn * bx, -sgn * n.x);
	const float3 b = float3(bx, sgn + n.y * n.y * a, -n.y);
	const float phi = u1 * 6.2831853f;
	const float r = sqrt(u2);
	return normalize(t * (cos(phi) * r) + b * (sin(phi) * r) + n * sqrt(max(1.0f - u2, 0.0f)));
}

// RTX: a grass triangle is transparent for secondary rays with probability 0.5, but the coin is the same every
// frame (hash of the triangle). A new coin per frame put noise into every frame that the filters had to remove.
bool gip_grass_skip(uint inst, uint geom, uint prim)
{
	return (gip_hash(inst * 0x9e3779b1u ^ geom * 0x85ebca77u ^ prim * 0xc2b2ae3du) & 1u) != 0u;
}

// Closest hit with alpha test, grass half transparent (stable per triangle). ray_flags: RAY_FLAG_NONE or e.g.
// RAY_FLAG_FORCE_OPAQUE. A hit on a moving object (NPC, physics) is flagged kGeomDyn also without a material.
bool gip_trace(float3 origin, float3 dir, float tmax, uint mask, uint ray_flags, out float t, out HitSurface surf, out bool front)
{
	RayDesc ray;
	ray.Origin = origin;
	ray.Direction = dir;
	ray.TMin = 0.01f;
	ray.TMax = tmax;
	RayQuery<RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> q;
	q.TraceRayInline(g_scene, ray_flags, mask, ray);
	while (q.Proceed())
	{
		const uint c_inst = q.CandidateInstanceID();
		const uint c_geom = q.CandidateGeometryIndex();
		const uint c_prim = q.CandidatePrimitiveIndex();
		if (!rt_alpha_pass(c_inst, c_geom, c_prim, q.CandidateTriangleBarycentrics()))
			continue;
		GeomInfo cg;
		if (rt_lookup_geom(c_inst, c_geom, cg) && (cg.flags & kGeomGrass) != 0u && gip_grass_skip(c_inst, c_geom, c_prim))
			continue;
		q.CommitNonOpaqueTriangleHit();
	}
	t = 0.0f;
	front = true;
	surf = (HitSurface)0;
	if (q.CommittedStatus() != COMMITTED_TRIANGLE_HIT)
		return false;
	t = q.CommittedRayT();
	front = q.CommittedTriangleFrontFace();
	const uint inst = q.CommittedInstanceID();
	if (!rt_hit_surface(inst, q.CommittedGeometryIndex(), q.CommittedPrimitiveIndex(),
	                    q.CommittedTriangleBarycentrics(), q.CommittedObjectToWorld3x4(), dir, surf))
	{
		surf.albedo = 0.18f; // no material: neutral grey instead of black
		surf.normal = -dir;
	}
	rt_gi_material(surf);
	if (inst == 0xFFFFFEu)
		surf.flags |= kGeomDyn;
	return true;
}

// Radiance leaving a hit toward the ray from direct light only: sun (with its shadow ray) and local lights
// mask: grass is left out of these shadow rays by the cache passes
float3 gip_direct(HitSurface surf, float3 pos, uint mask, inout uint rng)
{
	float3 l = rt_shade_hit(surf, pos, 0.0f, g_scene, mask, false);
	l += surf.albedo * rt_local_lights(surf, pos, g_scene, mask, gip_rand(rng));
	return l;
}

// Light a cache lookup cannot give: a moving object (kept out of the cache) or a cache miss. The weather's flat ambient,
// not the sky: a sky fallback lit closed rooms.
float3 gip_fallback_indirect(HitSurface s)
{
	return s.albedo * g_amb_color_lin;
}

// The camera ray through a pixel. g_inv_view_proj carries the upscaler's jitter, so the ray goes
// where the G-buffer sample was taken.
float3 gip_camera_dir(uint2 full_xy)
{
	const float2 ndc = (float2(full_xy) + 0.5f) / float2(g_full_w, g_full_h) * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f);
	const float4 far_point = mul(float4(ndc, 1.0f, 1.0f), g_inv_view_proj);
	return normalize(far_point.xyz / far_point.w - g_cam_pos);
}

// View-space G-buffer normal to world space, with the camera basis taken from the projection (x right, y up, z forward)
float3 gip_view_to_world(float3 nv)
{
	const float4 pr = mul(float4(1.0f, 0.0f, 1.0f, 1.0f), g_inv_view_proj);
	const float4 pu = mul(float4(0.0f, 1.0f, 1.0f, 1.0f), g_inv_view_proj);
	const float4 pc = mul(float4(0.0f, 0.0f, 1.0f, 1.0f), g_inv_view_proj);
	const float3 c = pc.xyz / pc.w;
	const float3 right = normalize(pr.xyz / pr.w - c);
	const float3 up = normalize(pu.xyz / pu.w - c);
	return normalize(right * nv.x + up * nv.y + g_cam_dir * nv.z);
}

// The point and normal the G-buffer gives for a pixel (no ray): grass, leaves, and pixels whose primary ray found
// another surface. The albedo is then a neutral value (it only weights the first bounce of cache update paths).
void gip_gbuf_surface(float4 gb, float3 dir, float cos_view, bool flora, out HitSurface surf, out float3 pos)
{
	surf = (HitSurface)0;
	float3 n = gip_view_to_world(rt_unpack_gbuf_normal(gb.xy));
	if (dot(n, -dir) < 0.0f)
		n = -n; // a blade or decal seen from its back
	const float t = gb.z / cos_view;
	const float pull = 0.03f + t * 0.002f;
	pos = g_cam_pos + dir * (t - pull) + n * pull;
	surf.albedo = flora ? float3(0.16f, 0.2f, 0.1f) : float3(0.18f, 0.18f, 0.18f);
	surf.normal = n;
	surf.flags = flora ? (kGeomTwoSided | kGeomGrass) : 0u;
	surf.valid = true;
}

// The surface seen by a pixel: the primary ray's RT hit near the G-buffer depth (the G-buffer of GAMMA is shifted by
// parallax and terrain Depth Offset), with its material and geometric normal.
// gbuf: grass and leaves always take the G-buffer point and normal, and any other pixel does when its ray misses
// the G-buffer depth. RT grass and crowns never stand exactly where the raster drew them (wind profile, LOD, distance
// shrink); the ray then hit another blade, the pixel was dropped and its history restarted from one ray every few
// frames: the boiling of grass. The cache update (gbuf false) keeps the traced surfaces only.
bool gip_primary(uint2 full_xy, bool gbuf, out HitSurface surf, out float3 pos, out float3 view_dir, out float depth, out bool flora)
{
	surf = (HitSurface)0;
	pos = 0.0f;
	view_dir = 0.0f;
	flora = false;
	const float4 gb = g_position[full_xy];
	depth = gb.z;
	if (!(depth > 0.01f) || depth > g_max_dist)
		return false;
	const float mtl = rt_unpack_mtl(gb.w);
	const bool m_terrain = abs(mtl - 1.333333f) <= 0.020f;
	const bool m_flora = (!m_terrain) && (abs(mtl - 1.161290f) <= 0.020f);
	if (!m_terrain && !m_flora && mtl > 1.180f)
		return false; // HUD
	flora = m_flora;
	const float3 dir = gip_camera_dir(full_xy);
	const float cos_view = max(dot(dir, g_cam_dir), 1e-4f);
	view_dir = -dir;

	// g_aux2 bit 0 (rt_gi_pixel_gbuf, gip pass only): every pixel takes the G-buffer point, no primary ray
	if (gbuf && (m_flora || (g_aux2 & 1u) != 0u))
	{
		gip_gbuf_surface(gb, dir, cos_view, m_flora, surf, pos);
		return true;
	}

	// RTX: the gather (gbuf true, non-flora) reads the frame's shared primary hit (the same ray; it uses only the
	// normal). The cache update traces its own: it needs the hit's albedo and dynamic flag, and grass for flora pixels
	const bool use_shared = gbuf && !m_flora;
	float t = 0.0f;
	float3 ng_shared = -dir;
	bool geom_shared = false;
	bool ok = false;
	if (use_shared)
	{
		bool two_unused;
		ok = rt_primary_hit(g_scene, g_mask & ~8u, full_xy, g_cam_pos, dir, (depth / cos_view) * 1.1f + 0.5f, t, ng_shared, geom_shared, two_unused);
	}
	RayQuery<RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> p;
	if (!use_shared)
	{
		RayDesc primary;
		primary.Origin = g_cam_pos;
		primary.Direction = dir;
		primary.TMin = 0.05f;
		primary.TMax = (depth / cos_view) * 1.1f + 0.5f;
		p.TraceRayInline(g_scene, RAY_FLAG_NONE, m_flora ? g_mask : (g_mask & ~8u), primary);
		while (p.Proceed())
			if (rt_alpha_pass(p.CandidateInstanceID(), p.CandidateGeometryIndex(), p.CandidatePrimitiveIndex(), p.CandidateTriangleBarycentrics()))
				p.CommitNonOpaqueTriangleHit();
		ok = p.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
		t = ok ? p.CommittedRayT() : 0.0f;
	}
	if (ok)
	{
		const float hit_z = t * cos_view;
		const bool high_terrain = m_terrain && (depth < g_terrain_high_dist);
		const float tol = max(0.10f, depth * 0.05f) + (high_terrain ? 0.25f : 0.0f);
		ok = abs(depth - hit_z) <= tol;
	}
	if (!ok)
	{
		if (!gbuf)
			return false;
		gip_gbuf_surface(gb, dir, cos_view, m_flora, surf, pos);
		return true;
	}
	if (use_shared)
	{
		// only the normal of the surface is used by the gather (rt_gip.hlsl); albedo as rt_hit_surface's fallback
		surf.albedo = 0.18f;
		surf.normal = geom_shared ? ng_shared : -dir;
		surf.valid = true;
	}
	else
	{
		const uint inst = p.CommittedInstanceID();
		if (!rt_hit_surface(inst, p.CommittedGeometryIndex(), p.CommittedPrimitiveIndex(),
		                    p.CommittedTriangleBarycentrics(), p.CommittedObjectToWorld3x4(), dir, surf))
		{
			surf.albedo = 0.18f;
			surf.normal = -dir;
		}
		if (inst == 0xFFFFFEu)
			surf.flags |= kGeomDyn;
	}
	if (!use_shared) rt_gi_material(surf);
	const float pull = 0.01f + t * 0.0005f;
	pos = g_cam_pos + dir * (t - pull) + surf.normal * pull;
	return true;
}

#endif
