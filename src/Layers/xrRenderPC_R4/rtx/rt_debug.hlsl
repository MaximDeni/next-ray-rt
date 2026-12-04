// RTX debug pass (cs_6_6, inline ray tracing): a ray from the camera through each pixel of rt_Color into the level's
// TLAS. r4_rtx.cpp blends the result over the frame.
//   mode 1: hits tinted by distance over the frame        mode 2: the same, misses tinted green
//   mode 3: the ray traced view alone                      mode 4: the same looking backwards
//   mode 5: ray depth against the G-buffer's (rt_Position.z, view space)
//   mode 6: surface albedo (sRGB, magenta = missing material)
//   mode 7: surface world geometric normal (magenta = missing geometry info)
//   mode 8: ray hit shading (direct sun + sky irradiance) / sky radiance on miss, tonemapped
//   mode 9: indirect diffuse GI only (DDGI irradiance * G-buffer albedo), tonemapped
//   mode 10: DDGI cascade-0 probes in 3D space (color = probe irradiance, magenta = disabled)
//   mode 11: RTAO mask alone ($user$rtx_ao)

#include "rt_common.hlsli"

RaytracingAccelerationStructure g_scene : register(t0);
Texture2D<float4> g_position : register(t1); // rt_Position: .xy packed normal, .z view space depth
RWTexture2D<float4> g_out : register(u0);

cbuffer Constants : register(b0)
{
	row_major float4x4 g_inv_view_proj; // clip space -> world (X-Ray's row vectors: p * M)
	float3 g_cam_pos;
	float g_max_dist;
	uint g_width;
	uint g_height;
	uint g_mode;
	uint g_mask; // instance inclusion: 1 static, 2 trees, 4 dynamic, 8 grass
	float3 g_cam_dir;
	uint g_grass_info_start;
	// Extra view rotation for mode 9 (normal unpack from rt_Position)
	row_major float3x4 g_view;
};

float3 hash_color(uint n)
{
	n = (n ^ 61u) ^ (n >> 16);
	n *= 9u;
	n ^= n >> 4;
	n *= 0x27d4eb2du;
	n ^= n >> 15;
	return 0.35 + 0.65 * float3(n & 255u, (n >> 8) & 255u, (n >> 16) & 255u) / 255.0;
}

bool ray_sphere_hit(float3 ro, float3 rd, float3 center, float radius, out float t_hit)
{
	const float3 oc = ro - center;
	const float b = dot(oc, rd);
	const float c = dot(oc, oc) - radius * radius;
	const float disc = b * b - c;
	t_hit = -1.0f;
	if (disc < 0.0f)
		return false;
	const float t = -b - sqrt(disc);
	if (t < 0.05f)
		return false;
	t_hit = t;
	return true;
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= g_width || id.y >= g_height)
		return;
	if (g_mode >= 14u && g_mode <= 18u) {
		float4 v = float4(1,0,1,1);
		if (g_mat_debug_srv != 0xFFFFFFFFu) { Texture2D<float4> tex = ResourceDescriptorHeap[g_mat_debug_srv]; v = tex[id.xy]; }
		// RTX: 18 is the F8 editor's selection outline, blended over the frame by its alpha
		g_out[id.xy] = g_mode == 18u ? v : float4(v.rgb,1); return;
	}


	const float2 ndc = (float2(id.xy) + 0.5) / float2(g_width, g_height) * float2(2, -2) + float2(-1, 1);
	const float4 far_point = mul(float4(ndc, 1, 1), g_inv_view_proj);
	float3 dir = normalize(far_point.xyz / far_point.w - g_cam_pos);
	if (g_mode == 4)
		dir.xz = -dir.xz; // turned 180 degrees around the vertical: the view behind the camera, upright

	// Mode 13: how the RT passes classify a G-buffer pixel as HUD: red by the material alone (mtl > 1.18, what the
	// light and sun shadow passes used), green by the SSS motion vectors' HUD flag alone, yellow by both; grey: the
	// material value of a world pixel, black: sky
	if (g_mode == 13)
	{
		const float4 gb = g_position[id.xy];
		if (!(gb.z > 0.01f))
		{
			g_out[id.xy] = float4(0.0f, 0.0f, 0.0f, 1.0f);
			return;
		}
		const float mtl = rt_unpack_mtl(gb.w);
		const bool m_terrain = abs(mtl - 1.333333f) <= 0.020f;
		const bool m_flora = (!m_terrain) && (abs(mtl - 1.161290f) <= 0.020f);
		const bool hud_m = !m_terrain && !m_flora && mtl > 1.180f;
		const uint mv_srv = asuint(g_view[0].w);
		bool hud_v = false;
		if (mv_srv != 0xFFFFFFFFu)
		{
			Texture2D<float4> mv_tex = ResourceDescriptorHeap[mv_srv];
			hud_v = mv_tex[id.xy].z > 0.5f;
		}
		const float gm = 0.15f + 0.5f * saturate(mtl / 1.333333f);
		g_out[id.xy] = hud_m ? (hud_v ? float4(1, 1, 0, 1) : float4(1, 0, 0, 1)) : (hud_v ? float4(0, 1, 0, 1) : float4(gm, gm, gm, 1));
		return;
	}

	// Mode 11: RTAO mask alone ($user$rtx_ao)
	if (g_mode == 11)
	{
		if (g_ao_srv == 0xFFFFFFFFu)
		{
			g_out[id.xy] = float4(1.0f, 0.0f, 1.0f, 1.0f);
			return;
		}
		Texture2D<float> ao_tex = ResourceDescriptorHeap[g_ao_srv];
		const float2 uv = (float2(id.xy) + 0.5f) / float2(g_width, g_height);
		const float ao = ao_tex.SampleLevel(g_smp_linear, uv, 0);
		g_out[id.xy] = float4(ao, ao, ao, 1.0f);
		return;
	}

	// Mode 9: indirect diffuse GI from DDGI volume * G-buffer albedo (runs before combine_1 while rt_Color holds albedo)
	if (g_mode == 9)
	{
		const float4 gb = g_position[id.xy];
		const float depth = gb.z;
		if (!(depth > 0.01f) || depth > g_max_dist)
		{
			g_out[id.xy] = float4(0.0f, 0.0f, 0.0f, 1.0f);
			return;
		}
		const float cos_view = max(dot(dir, g_cam_dir), 1e-4f);
		float3 world_pos = g_cam_pos + dir * (depth / cos_view);
		{
			// RTX: the G-buffer position of GAMMA terrain is pushed into the ground (SSS 'Depth Offset'); use the
			// surface found by a primary ray instead, as the sun shadows do
			RayDesc r9;
			r9.Origin = g_cam_pos;
			r9.Direction = dir;
			r9.TMin = 0.05;
			r9.TMax = depth / cos_view + 1.0f;
			RayQuery<RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> q9;
			q9.TraceRayInline(g_scene, RAY_FLAG_NONE, g_mask & ~8u, r9);
			while (q9.Proceed())
				if (rt_alpha_pass(q9.CandidateInstanceID(), q9.CandidateGeometryIndex(), q9.CandidatePrimitiveIndex(), q9.CandidateTriangleBarycentrics()))
					q9.CommitNonOpaqueTriangleHit();
			if (q9.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
				world_pos = g_cam_pos + dir * q9.CommittedRayT();
		}
		float3 world_n = normalize(mul((float3x3)g_view, rt_unpack_gbuf_normal(gb.xy)));
		if (dot(world_n, -dir) < -0.05f)
			world_n = -world_n; // RTX: two-sided decals can face away from the camera in the G-buffer
		float3 albedo = 0.5f;
		if (g_gi_color_gbuf_srv != 0xFFFFFFFFu)
		{
			Texture2D<float4> gbuf_col = ResourceDescriptorHeap[g_gi_color_gbuf_srv];
			albedo = rt_srgb_to_linear(gbuf_col[id.xy].rgb);
		}
		const float3 irr = rt_gi_irradiance(world_pos, world_n, -dir);
		g_out[id.xy] = float4(rt_tonemap_srgb(albedo * irr, g_tonemap_scale), 1.0f);
		return;
	}

	// Mode 10: visualize DDGI cascade-0 probe spheres along camera rays (depth-occluded against G-buffer)
	if (g_mode == 10)
	{
		if (g_gi_enabled == 0u || g_gi_irr_srv == 0xFFFFFFFFu || g_gi_state_srv == 0xFFFFFFFFu)
		{
			g_out[id.xy] = 0.0f;
			return;
		}
		const float raster_z = g_position[id.xy].z;
		const bool raster_sky = !(raster_z > 0.01f) || raster_z > g_max_dist * 0.9f;
		const float max_t = raster_sky ? g_max_dist : (raster_z / max(dot(dir, g_cam_dir), 1e-4f));

		Texture2D<float4> irr_tex = ResourceDescriptorHeap[g_gi_irr_srv];
		Texture2D<float4> state_tex = ResourceDescriptorHeap[g_gi_state_srv];

		const float sp = g_gi_spacing0;
		const int3 min_cell = g_gi_origin0 - kGI0Dims / 2;
		const int3 max_cell = min_cell + kGI0Dims - 1;
		const float3 box_min = (float3(min_cell) - 0.5f) * sp;
		const float3 box_max = (float3(max_cell) + 0.5f) * sp;
		const float3 inv_d = 1.0f / select(abs(dir) > 1e-6f, dir, float3(1e-6f, 1e-6f, 1e-6f));
		const float3 t0 = (box_min - g_cam_pos) * inv_d;
		const float3 t1 = (box_max - g_cam_pos) * inv_d;
		const float t_enter = max(0.05f, max(min(t0.x, t1.x), max(min(t0.y, t1.y), min(t0.z, t1.z))));
		const float t_exit = min(max_t, min(max(t0.x, t1.x), min(max(t0.y, t1.y), max(t0.z, t1.z))));

		if (t_enter >= t_exit)
		{
			g_out[id.xy] = 0.0f;
			return;
		}

		// 3D DDA traversal through cascade 0 cells (offset <= 0.35 * spacing keeps each 0.12m sphere inside its cell)
		const float3 p_start = g_cam_pos + dir * (t_enter + 1e-3f);
		int3 cell = clamp(int3(floor(p_start / sp + 0.5f)), min_cell, max_cell);
		const int3 step = int3(dir.x >= 0.0f ? 1 : -1, dir.y >= 0.0f ? 1 : -1, dir.z >= 0.0f ? 1 : -1);
		const float3 t_delta = abs(sp * inv_d);
		const float3 next_bound = (float3(cell) + float3(step) * 0.5f) * sp;
		float3 t_max = (next_bound - g_cam_pos) * inv_d;

		for (int it = 0; it < 56; ++it)
		{
			if (any(cell < min_cell) || any(cell > max_cell))
				break;
			const uint pid = rt_gi_probe_id(cell, kGI0Dims, kGI0Base);
			const float4 st = state_tex.Load(int3(int(pid & 63u), int(pid >> 6), 0));
			const float3 p_center = float3(cell) * sp + st.xyz;
			float t_hit;
			if (ray_sphere_hit(g_cam_pos, dir, p_center, 0.12f, t_hit) && t_hit < max_t)
			{
				if (st.w <= 0.0f)
				{
					g_out[id.xy] = float4(1.0f, 0.0f, 1.0f, 1.0f);
					return;
				}
				const float3 sn = normalize((g_cam_pos + dir * t_hit) - p_center);
				const float3 enc = irr_tex.SampleLevel(g_smp_linear, rt_gi_atlas_uv(pid, sn, kGIIrrRes), 0).rgb;
				const float3 irr = pow(max(enc, 0.0f), kGIIrrGamma);
				g_out[id.xy] = float4(rt_tonemap_srgb(irr, g_tonemap_scale), 1.0f);
				return;
			}
			float t_step;
			if (t_max.x < t_max.y)
			{
				if (t_max.x < t_max.z) { t_step = t_max.x; cell.x += step.x; t_max.x += t_delta.x; }
				else { t_step = t_max.z; cell.z += step.z; t_max.z += t_delta.z; }
			}
			else
			{
				if (t_max.y < t_max.z) { t_step = t_max.y; cell.y += step.y; t_max.y += t_delta.y; }
				else { t_step = t_max.z; cell.z += step.z; t_max.z += t_delta.z; }
			}
			if (t_step > t_exit)
				break;
		}
		g_out[id.xy] = 0.0f;
		return;
	}

	RayDesc ray;
	ray.Origin = g_cam_pos;
	ray.Direction = dir;
	ray.TMin = 0.05;
	ray.TMax = g_max_dist;

	RayQuery<RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> q;
	q.TraceRayInline(g_scene, RAY_FLAG_NONE, g_mask, ray);
	while (q.Proceed())
		if (rt_alpha_pass(q.CandidateInstanceID(), q.CandidateGeometryIndex(), q.CandidatePrimitiveIndex(), q.CandidateTriangleBarycentrics()))
			q.CommitNonOpaqueTriangleHit();

	const bool hit = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
	if (g_mode == 5)
	{
		const float raster_z = g_position[id.xy].z;
		const bool raster_sky = !(raster_z > 0.01) || raster_z > g_max_dist * 0.9;
		const float ray_z = hit ? q.CommittedRayT() * dot(dir, g_cam_dir) : 0;
		float3 col;
		if (!hit && raster_sky)
			col = float3(0, 0, 0);
		else if (hit && raster_sky)
			col = float3(1, 0, 1);
		else if (!hit)
			col = float3(0, 0, 1);
		else
		{
			// GAMMA's terrain/parallax shaders move the G-buffer position by the texture's height (a few cm to
			// ~4%), so the tolerance covers that rather than depth precision
			const float tol = max(0.1, raster_z * 0.04);
			col = abs(ray_z - raster_z) <= tol ? float3(0, 1, 0) : (ray_z < raster_z ? float3(1, 0, 0) : float3(0, 0, 1));
		}
		g_out[id.xy] = float4(col, 1);
		return;
	}

	if (g_mode >= 6)
	{
		if (!hit)
		{
			if (g_mode == 8)
				g_out[id.xy] = float4(rt_tonemap_srgb(rt_sky_radiance(dir), g_tonemap_scale), 1.0);
			else
				g_out[id.xy] = float4(0.05, 0.06, 0.08, 1.0);
			return;
		}
		HitSurface surf;
		const bool has_mat = rt_hit_surface(q.CommittedInstanceID(), q.CommittedGeometryIndex(), q.CommittedPrimitiveIndex(),
		                                    q.CommittedTriangleBarycentrics(), q.CommittedObjectToWorld3x4(), dir, surf);
		if (g_mode == 6)
		{
			g_out[id.xy] = float4(has_mat ? rt_linear_to_srgb(surf.albedo) : float3(1, 0, 1), 1.0);
			return;
		}
		if (g_mode == 12)
		{
			// RTX: reflection-hit material along the camera ray: R roughness, G metalness, B bump gloss (0 = no bump,
			// the fallback gloss is used); magenta: no material
			if (!has_mat)
			{
				g_out[id.xy] = float4(1, 0, 1, 1);
				return;
			}
			const RTMaterial m = rt_hit_material(surf);
			g_out[id.xy] = float4(m.rough, m.metal, surf.gloss >= 0.0f ? 0.25f + 0.75f * surf.gloss : 0.0f, 1.0);
			return;
		}
		if (g_mode == 7)
		{
			g_out[id.xy] = float4((surf.flags != 0u || has_mat) ? (surf.normal * 0.5 + 0.5) : float3(1, 0, 1), 1.0);
			return;
		}
		// mode 8: ray hit shading with direct sun + sky irradiance (indirect = 0 for), tonemapped
		if (!has_mat)
		{
			g_out[id.xy] = float4(1, 0, 1, 1);
			return;
		}
		const float3 hit_pos = g_cam_pos + dir * q.CommittedRayT();
		const float3 hdr = rt_shade_hit(surf, hit_pos, float3(0, 0, 0), g_scene, g_mask, true);
		g_out[id.xy] = float4(rt_tonemap_srgb(hdr, g_tonemap_scale), 1.0);
		return;
	}

	const bool alone = g_mode >= 3;
	float4 c = alone ? float4(0.05, 0.06, 0.08, 1) : (g_mode == 2 ? float4(0, 1, 0, 0.15) : 0);
	if (hit)
	{
		const float t = q.CommittedRayT();
		float3 col = hash_color(q.CommittedGeometryIndex() * 7919u + q.CommittedInstanceIndex() * 104729u);
		GeomInfo gi;
		if (rt_lookup_geom(q.CommittedInstanceID(), q.CommittedGeometryIndex(), gi))
		{
			if ((gi.flags & kGeomDyn) != 0u)
				col = lerp(col, float3(0.25, 0.55, 0.95), 0.65);
			else if ((gi.flags & kGeomGrass) != 0u)
				col = lerp(col, float3(0.55, 0.78, 0.18), 0.6);
			else if ((gi.flags & kGeomTree) != 0u)
				col = lerp(col, float3(0.2, 0.8, 0.25), 0.6);
		}
		else if (q.CommittedInstanceID() == kInstanceDynNoMat)
		{
			col = lerp(col, float3(0.25, 0.55, 0.95), 0.65);
		}
		if (g_mode == 3 && !q.CommittedTriangleFrontFace())
			col = lerp(col, float3(1, 0, 0), 0.7); // back faces in red: the winding as DXR sees it
		col *= 1.0 / (1.0 + t * 0.015);
		const float2 b = q.CommittedTriangleBarycentrics();
		const float edge = min(min(b.x, b.y), 1 - b.x - b.y);
		if (edge < 0.02)
			col *= 0.55;
		c = float4(col, alone ? 1.0 : 0.5);
	}
	g_out[id.xy] = c;
}
