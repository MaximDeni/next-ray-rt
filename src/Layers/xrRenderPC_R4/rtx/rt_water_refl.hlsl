// RTX water reflections (cs_6_6, inline ray tracing),.
// Input: the water surface "G-buffer" written by the patched ssfx_water_ssr.ps (rtx_water.x = 1) into
// $user$rtx_water_gb: (world normal x, world normal z, view-space depth, 1) per water pixel, 0 elsewhere.
// Output: $user$rtx_water, linear HDR pre-tonemap radiance of the mirror reflection (flat surface normal, as SSS
// does: the waves only offset where ssfx_water.ps samples it) and .a = 1 where valid.
// Water surfaces are not in the TLAS (r4_rtx.cpp skips isWater visuals), so the ray starts on the surface itself.

#include "rt_common.hlsli"

RaytracingAccelerationStructure g_scene : register(t0);
RWTexture2D<float4> g_out : register(u0);

cbuffer Constants : register(b0)
{
	row_major float4x4 g_inv_view_proj; // clip -> world (X-Ray row vectors: p * M)
	float3 g_cam_pos;
	float g_max_dist;
	uint g_width;   // dispatch width (full or half)
	uint g_height;
	uint g_frame;
	uint g_mask;
	float3 g_cam_dir;
	uint g_full_w;
	uint g_full_h;
	uint g_scale;   // 1 = full res, 2 = half res
	uint g_gb_srv;  // heap index of $user$rtx_water_gb
	uint g_stat_uav; // [traced water pixels, total dispatched]
};

groupshared uint gs_traced;

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID, uint3 gtid : SV_GroupThreadID)
{
	if (gtid.x == 0u && gtid.y == 0u)
		gs_traced = 0u;
	GroupMemoryBarrierWithGroupSync();

	if (id.x < g_width && id.y < g_height)
	{
		Texture2D<float4> gb_tex = ResourceDescriptorHeap[g_gb_srv];

		// Half res: any water pixel of the 2x2 quad (the nearest one) stands for it
		uint2 src_xy = min(id.xy * g_scale, uint2(g_full_w - 1u, g_full_h - 1u));
		float4 gb = gb_tex[src_xy];
		if (g_scale > 1u)
		{
			float best_z = 1e30f;
			[unroll] for (uint oy = 0u; oy < 2u; ++oy)
			{
				[unroll] for (uint ox = 0u; ox < 2u; ++ox)
				{
					const uint2 pxy = min(id.xy * g_scale + uint2(ox, oy), uint2(g_full_w - 1u, g_full_h - 1u));
					const float4 p = gb_tex[pxy];
					if (p.w > 0.5f && p.z < best_z)
					{
						best_z = p.z;
						gb = p;
						src_xy = pxy;
					}
				}
			}
		}

		float4 result = float4(0.0f, 0.0f, 0.0f, 0.0f);
		if (gb.w > 0.5f && gb.z > 0.01f)
		{
			const float3 n = normalize(float3(gb.x, sqrt(saturate(1.0f - gb.x * gb.x - gb.y * gb.y)), gb.y));
			const float2 ndc = (float2(src_xy) + 0.5f) / float2(g_full_w, g_full_h) * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f);
			const float4 far_point = mul(float4(ndc, 1.0f, 1.0f), g_inv_view_proj);
			const float3 cam_ray = normalize(far_point.xyz / far_point.w - g_cam_pos);
			const float cos_view = max(dot(cam_ray, g_cam_dir), 1e-4f);

			// Camera under (or level with) the surface: no reflection from above, ssfx_water.ps falls back
			if (dot(cam_ray, n) < -0.005f)
			{
				const float3 surface = g_cam_pos + cam_ray * (gb.z / cos_view);
				const float3 dir = reflect(cam_ray, n);

				RayDesc ray;
				ray.Origin = surface + n * (0.02f + gb.z * 0.0005f);
				ray.Direction = dir;
				ray.TMin = 0.01f;
				ray.TMax = 1500.0f;

				RayQuery<RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> rq;
				rq.TraceRayInline(g_scene, RAY_FLAG_NONE, g_mask, ray);
				while (rq.Proceed())
					if (rt_alpha_pass(rq.CandidateInstanceID(), rq.CandidateGeometryIndex(), rq.CandidatePrimitiveIndex(), rq.CandidateTriangleBarycentrics()))
						rq.CommitNonOpaqueTriangleHit();

				float3 hdr;
				if (rq.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
				{
					const float3 hit_pos = ray.Origin + dir * rq.CommittedRayT();
					HitSurface surf;
					const float cone = rt_refl_cone_width(g_inv_view_proj, g_cam_pos, ndc, float(g_full_h), gb.z / cos_view, rq.CommittedRayT(), 0.0f);
					if (rt_hit_surface(rq.CommittedInstanceID(), rq.CommittedGeometryIndex(), rq.CommittedPrimitiveIndex(),
					                   rq.CommittedTriangleBarycentrics(), rq.CommittedObjectToWorld3x4(), dir, surf, cone))
						hdr = rt_shade_reflection_hit(surf, hit_pos, dir, g_scene, g_mask);
					else
						hdr = float3(0.12f, 0.12f, 0.12f) * rt_sky_irradiance(n, true) * 1.8f;
				}
				else
				{
					hdr = (g_is_underground != 0u) ? (g_amb_color_lin * 0.25f) : rt_sky_radiance(dir);
				}
				if (any(isnan(hdr)) || any(isinf(hdr)))
					hdr = 0.0f;
				result = float4(max(hdr, 0.0f), 1.0f);
				InterlockedAdd(gs_traced, 1u);
			}
		}
		g_out[id.xy] = result;
	}

	GroupMemoryBarrierWithGroupSync();
	if (gtid.x == 0u && gtid.y == 0u && g_stat_uav != 0u && gs_traced > 0u)
	{
		RWByteAddressBuffer stat_buf = ResourceDescriptorHeap[g_stat_uav];
		stat_buf.InterlockedAdd(0u, gs_traced);
	}
}
