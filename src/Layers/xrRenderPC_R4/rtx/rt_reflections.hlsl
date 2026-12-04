// RTX glossy reflections (cs_6_6, inline ray tracing): runs independently of SSS before combine_1.
// Reads G-buffer depth/normal/material + smoothness sliders, traces specular or full GGX rays
// through the TLAS, and writes raw pre-tonemap linear HDR radiance + hitT (>0 valid, 0 skipped,
// -1 above rt_refl_max_roughness). Final F0/Fresnel/energy/cubemap fallback runs in hmodel.h.

#include "rt_common.hlsli"

RaytracingAccelerationStructure g_scene : register(t0);
Texture2D<float4> g_position : register(t1);
RWTexture2D<float4> g_out : register(u0); // R16G16B16A16F: linear HDR pre-tonemap, .a = hitT / status

cbuffer Constants : register(b0)
{
	row_major float4x4 g_inv_view_proj; // clip -> world (X-Ray row vectors: p * M)
	float3 g_cam_pos;
	float g_max_dist;
	uint g_width;   // dispatch width (full or half)
	uint g_height;  // dispatch height (full or half)
	uint g_frame;
	uint g_mask;
	float3 g_cam_dir;
	uint g_full_w;
	uint g_full_h;
	uint g_scale;   // 1 = full res, 2 = half res
	uint g_albedo_srv;
	uint g_mv_srv;
	row_major float3x4 g_view; // mView rotation; fourth column packs HUD clip scale XY and stat_uav
	float g_max_roughness;
	float g_world_smooth;
	float g_wpn_smooth;
	uint g_skip_flags; // bit 0: skip world rays, bit 1: skip HUD weapon rays
};

float3 unpack_normal(float2 n)
{
	float2 theta;
	sincos(n.x * 3.14159265f, theta.x, theta.y);
	float2 phi = float2(sqrt(max(0.0f, 1.0f - n.y * n.y)), n.y);
	return float3(theta.y * phi.x, theta.x * phi.x, phi.y);
}

uint bayer8(uint2 p)
{
	uint x = p.x & 7u, y = p.y & 7u, z = 0u;
	[unroll] for (uint b = 0u; b < 3u; ++b)
	{
		uint xb = (x >> b) & 1u;
		uint yb = (y >> b) & 1u;
		z = (z << 2u) | ((xb ^ yb) << 1u) | yb;
	}
	return z;
}

float2 r2_seq(uint n)
{
	return frac(float2(0.5f, 0.5f) + float(n) * float2(0.7548776662466927f, 0.5698402909980532f));
}

void build_onb(float3 n, out float3 t, out float3 b)
{
	float s = (n.z >= 0.0f) ? 1.0f : -1.0f;
	float a = -1.0f / (s + n.z);
	float bx = n.x * n.y * a;
	t = float3(1.0f + s * n.x * n.x * a, s * bx, -s * n.x);
	b = float3(bx, s + n.y * n.y * a, -n.y);
}

// GGX VNDF microfacet importance sampling (Heitz 2018 / Dupuy-Benyoub 2023) around normal N.
// Eliminates below-horizon backfacing rays and suppresses tail fireflies by clamping u.y to 0.82.
float3 sample_ggx_refl(float3 v_dir, float3 n_gb, float rough, uint2 pix, uint frame_idx)
{
	const float r_lobe = rough * lerp(1.0f, 0.62f, smoothstep(0.18f, 0.75f, rough));
	const float alpha = max(r_lobe * r_lobe, 1e-5f);
	const uint idx = (bayer8(pix) + (frame_idx * 17u)) & 255u;
	float2 u = frac(r2_seq(idx) + float2(float(frame_idx & 63u) * 0.61803398875f, float((frame_idx >> 2) & 63u) * 0.38196601125f));
	if (rt_rr_white())
		u = rt_white2(pix, frame_idx, 0x7Fu);
	u.y *= 0.82f;

	float3 t, b;
	build_onb(n_gb, t, b);
	const float3 wo = float3(dot(-v_dir, t), dot(-v_dir, b), max(dot(-v_dir, n_gb), 1e-3f));
	const float3 v_hemi = normalize(float3(alpha * wo.x, alpha * wo.y, wo.z));
	const float phi = 2.0f * RT_PI * u.x;
	const float z = mad((1.0f - u.y), (1.0f + v_hemi.z), -v_hemi.z);
	const float sin_theta = sqrt(clamp(1.0f - z * z, 0.0f, 1.0f));
	const float3 h_hemi = float3(sin_theta * cos(phi), sin_theta * sin(phi), z) + v_hemi;
	const float3 h_local = normalize(float3(alpha * h_hemi.x, alpha * h_hemi.y, max(0.0f, h_hemi.z)));
	const float3 h_dir = normalize(t * h_local.x + b * h_local.y + n_gb * h_local.z);
	return reflect(v_dir, h_dir);
}

groupshared uint gs_traced;
groupshared uint gs_total;

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID, uint3 gtid : SV_GroupThreadID)
{
	if (gtid.x == 0u && gtid.y == 0u)
	{
		gs_traced = 0u;
		gs_total = 0u;
	}
	GroupMemoryBarrierWithGroupSync();

	const uint stat_uav = asuint(g_view[2][3]);
	bool did_trace = false;

	if (id.x < g_width && id.y < g_height)
	{
		Texture2D<float4> albedo_tex = ResourceDescriptorHeap[g_albedo_srv];
		const bool has_mv = (g_mv_srv != 0xFFFFFFFFu);

		// In half-res mode, pick the cleanest non-flora candidate inside the 2x2 quad (prefer HUD/lowest rough)
		uint2 src_xy = min(id.xy * g_scale, uint2(g_full_w - 1u, g_full_h - 1u));
		if (g_scale > 1u)
		{
			float best_score = -1.0f;
			[unroll] for (uint oy = 0u; oy < 2u; ++oy)
			{
				[unroll] for (uint ox = 0u; ox < 2u; ++ox)
				{
					const uint2 pxy = min(id.xy * g_scale + uint2(ox, oy), uint2(g_full_w - 1u, g_full_h - 1u));
					const float4 pgb = g_position[pxy];
					const float pz = pgb.z;
					if (!(pz > 0.01f) || pz > g_max_dist)
						continue;
					bool phud = false;
					if (has_mv)
					{
						Texture2D<float4> mv_tex = ResourceDescriptorHeap[g_mv_srv];
						phud = (mv_tex[pxy].z > 0.5f);
					}
					const float pg = saturate(albedo_tex[pxy].a);
					const RTReflSurf ps = rt_screen_refl_surf(pxy, pg, pgb.w, phud, g_world_smooth, g_wpn_smooth);
					if (ps.skip)
						continue;
					const float score = (1.5f - ps.rough) + (ps.is_hud ? 0.5f : 0.0f);
					if (score > best_score)
					{
						best_score = score;
						src_xy = pxy;
					}
				}
			}
		}

		const float4 gb = g_position[src_xy];
		const float depth = gb.z;
		const float gloss = saturate(albedo_tex[src_xy].a);
		bool mv_hud = false;
		if (has_mv)
		{
			Texture2D<float4> mv_tex = ResourceDescriptorHeap[g_mv_srv];
			mv_hud = (mv_tex[src_xy].z > 0.5f);
		}

		RTReflSurf surf_m;
		surf_m.rough = 1.0f;
		surf_m.is_hud = mv_hud;
		surf_m.skip = true;
		if (depth > 0.01f && depth <= g_max_dist)
			surf_m = rt_screen_refl_surf(src_xy, gloss, gb.w, mv_hud, g_world_smooth, g_wpn_smooth);

		const bool is_hud = surf_m.is_hud;
		const bool user_disabled = is_hud ? ((g_skip_flags & 2u) != 0u) : ((g_skip_flags & 1u) != 0u);

		if (!(depth > 0.01f) || depth > g_max_dist || surf_m.skip || user_disabled)
		{
			g_out[id.xy] = float4(0.0f, 0.0f, 0.0f, 0.0f);
		}
		else if (surf_m.rough > g_max_roughness)
		{
			g_out[id.xy] = float4(0.0f, 0.0f, 0.0f, -1.0f);
		}
		else
		{
			did_trace = true;
			float2 ndc = (float2(src_xy) + 0.5f) / float2(g_full_w, g_full_h) * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f);
			// Convert HUD NDC to equivalent world-projection NDC before unprojecting.
			const float2 hud_clip_scale = float2(g_view[0][3], g_view[1][3]);
			if (is_hud && all(hud_clip_scale > 0.0f))
				ndc *= hud_clip_scale;
			const float4 far_point = mul(float4(ndc, 1.0f, 1.0f), g_inv_view_proj);
			const float3 cam_ray = normalize(far_point.xyz / far_point.w - g_cam_pos);
			const float cos_view = max(dot(cam_ray, g_cam_dir), 1e-4f);
			const float3 n_view = unpack_normal(gb.xy);
			const float3 n_gb = normalize(mul((float3x3)g_view, n_view));

			const float3 world_gb = g_cam_pos + cam_ray * (depth / cos_view);
			float3 origin = world_gb + n_gb * (0.02f + depth * 0.002f);
			float3 n_geom = n_gb;
			bool has_geom = false;
			bool two_sided = false;

			if (!is_hud)
			{
				RayDesc primary;
				primary.Origin = g_cam_pos;
				primary.Direction = cam_ray;
				primary.TMin = 0.05f;
				primary.TMax = depth / cos_view * 1.1f + 0.5f;
				RayQuery<RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> pq;
				pq.TraceRayInline(g_scene, RAY_FLAG_NONE, g_mask & ~8u, primary);
				while (pq.Proceed())
					if (rt_alpha_pass(pq.CandidateInstanceID(), pq.CandidateGeometryIndex(), pq.CandidatePrimitiveIndex(), pq.CandidateTriangleBarycentrics()))
						pq.CommitNonOpaqueTriangleHit();
				if (pq.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
				{
					const float t = pq.CommittedRayT();
					if (abs(t * cos_view - depth) <= max(0.15f, depth * 0.05f))
					{
						const float pull = 0.012f + t * 0.0005f;
						uint hit_flags = 0u;
						float3 ng;
						if (rt_hit_geom_normal(pq.CommittedInstanceID(), pq.CommittedGeometryIndex(), pq.CommittedPrimitiveIndex(),
						                       pq.CommittedObjectToWorld3x4(), cam_ray, ng, hit_flags))
						{
							n_geom = ng;
							has_geom = true;
							two_sided = (hit_flags & kGeomTwoSided) != 0u;
						}
						origin = g_cam_pos + cam_ray * (t - pull) + n_geom * pull;
					}
				}
			}

			float3 refl_spec = reflect(cam_ray, n_gb);
			if (surf_m.rough > 0.04f)
			{
				float3 jittered = sample_ggx_refl(cam_ray, n_gb, surf_m.rough, id.xy, g_frame);
				if (dot(jittered, n_geom) > 0.02f)
					refl_spec = jittered;
			}
			if (!is_hud && has_geom && !two_sided)
			{
				const float dgn = dot(refl_spec, n_geom);
				if (dgn <= 0.02f)
					refl_spec = normalize(refl_spec - n_geom * (dgn - 0.03f));
			}

			RayDesc refl_ray;
			refl_ray.Origin = origin;
			refl_ray.Direction = refl_spec;
			refl_ray.TMin = 0.02f;
			refl_ray.TMax = max(g_max_dist, 150.0f);

			RayQuery<RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> rq;
			rq.TraceRayInline(g_scene, RAY_FLAG_NONE, g_mask, refl_ray);
			while (rq.Proceed())
				if (rt_alpha_pass(rq.CandidateInstanceID(), rq.CandidateGeometryIndex(), rq.CandidatePrimitiveIndex(), rq.CandidateTriangleBarycentrics()))
					rq.CommitNonOpaqueTriangleHit();

			if (rq.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
			{
				const float hit_t = rq.CommittedRayT();
				const float3 hit_pos = origin + refl_spec * hit_t;
				HitSurface surf;
				const float cone = rt_refl_cone_width(g_inv_view_proj, g_cam_pos, ndc, float(g_full_h), depth / cos_view, hit_t, surf_m.rough);
				const bool has_mat = rt_hit_surface(rq.CommittedInstanceID(), rq.CommittedGeometryIndex(), rq.CommittedPrimitiveIndex(),
				                                    rq.CommittedTriangleBarycentrics(), rq.CommittedObjectToWorld3x4(), refl_spec, surf, cone);
				float3 hdr = 0.0f;
				if (has_mat)
					hdr = rt_shade_reflection_hit(surf, hit_pos, refl_spec, g_scene, g_mask);
				else
					hdr = float3(0.12f, 0.12f, 0.12f) * rt_sky_irradiance(n_gb, true) * 1.8f;

				if (g_mat_refl_debug == 5u) hdr = has_mat ? rt_hit_material(surf).rough.xxx : float3(1,0,1);
				if (any(isnan(hdr)) || any(isinf(hdr)))
					hdr = 0.0f;
				g_out[id.xy] = float4(max(hdr, 0.0f), max(hit_t, 0.02f));
			}
			else
			{
				const float3 sky_hdr = (g_is_underground != 0u) ? (g_amb_color_lin * 0.25f) : rt_sky_radiance(refl_spec);
				g_out[id.xy] = float4(max(sky_hdr, 0.0f), 5000.0f);
			}
		}

		InterlockedAdd(gs_total, 1u);
		if (did_trace)
			InterlockedAdd(gs_traced, 1u);
	}

	GroupMemoryBarrierWithGroupSync();
	if (gtid.x == 0u && gtid.y == 0u && stat_uav != 0u)
	{
		RWByteAddressBuffer stat_buf = ResourceDescriptorHeap[stat_uav];
		if (gs_traced > 0u)
			stat_buf.InterlockedAdd(0u, gs_traced);
		if (gs_total > 0u)
			stat_buf.InterlockedAdd(4u, gs_total);
	}
}
