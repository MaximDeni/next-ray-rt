// RTX: the camera ray of every G-buffer pixel traced once per frame (cs_6_6, render resolution). The sun shadows, the
// RTAO and the per-pixel GI each traced this same ray (grass excluded, alpha tested, up to the G-buffer depth) for the true
// surface under GAMMA's parallax-shifted G-buffer; they now read it here (rt_primary_hit in rt_common.hlsli) and apply
// their own depth tolerance to the stored distance. Output uint4: x hit distance (float bits), y geometric normal
// (octahedral, 2x16 unorm), z flags (1 hit, 2 normal valid, 4 two-sided), w 0.

#include "rt_common.hlsli"

RaytracingAccelerationStructure g_scene : register(t0);
Texture2D<float4> g_position : register(t1);

cbuffer Constants : register(b0)
{
	row_major float4x4 g_inv_view_proj; // 0..15
	float3 g_cam_pos;                   // 16..18
	float g_max_dist;                   // 19
	uint g_width;                       // 20
	uint g_height;                      // 21
	uint g_frame;                       // 22
	uint g_mask;                        // 23
	float3 g_cam_dir;                   // 24..26
	uint g_out_uav;                     // 27
};

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= g_width || id.y >= g_height)
		return;
	RWTexture2D<uint4> out_tex = ResourceDescriptorHeap[g_out_uav];
	const float depth = g_position[id.xy].z;
	if (!(depth > 0.01f) || depth > g_max_dist)
	{
		out_tex[id.xy] = 0u;
		return;
	}
	const float2 ndc = (float2(id.xy) + 0.5f) / float2(g_width, g_height) * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f);
	const float4 far_point = mul(float4(ndc, 1.0f, 1.0f), g_inv_view_proj);
	const float3 dir = normalize(far_point.xyz / far_point.w - g_cam_pos);
	const float cos_view = max(dot(dir, g_cam_dir), 1e-4f);

	RayDesc primary;
	primary.Origin = g_cam_pos;
	primary.Direction = dir;
	primary.TMin = 0.05f;
	primary.TMax = (depth / cos_view) * 1.1f + 0.5f;
	RayQuery<RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> p;
	p.TraceRayInline(g_scene, RAY_FLAG_NONE, g_mask & ~8u, primary);
	while (p.Proceed())
		if (rt_alpha_pass(p.CandidateInstanceID(), p.CandidateGeometryIndex(), p.CandidatePrimitiveIndex(), p.CandidateTriangleBarycentrics()))
			p.CommitNonOpaqueTriangleHit();
	if (p.CommittedStatus() != COMMITTED_TRIANGLE_HIT)
	{
		out_tex[id.xy] = 0u;
		return;
	}
	uint flags = 1u;
	uint hit_flags = 0u;
	float3 ng = -dir;
	if (rt_hit_geom_normal(p.CommittedInstanceID(), p.CommittedGeometryIndex(), p.CommittedPrimitiveIndex(),
	                       p.CommittedObjectToWorld3x4(), dir, ng, hit_flags))
	{
		flags |= 2u;
		if ((hit_flags & kGeomTwoSided) != 0u)
			flags |= 4u;
	}
	const float2 e = saturate(rt_oct_encode(ng) * 0.5f + 0.5f);
	const uint packed = uint(e.x * 65535.0f + 0.5f) | (uint(e.y * 65535.0f + 0.5f) << 16);
	out_tex[id.xy] = uint4(asuint(p.CommittedRayT()), packed, flags, 0u);
}
