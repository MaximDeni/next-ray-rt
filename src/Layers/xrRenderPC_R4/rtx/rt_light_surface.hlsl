// RTX local light shadows, the primary ray pass (cs_6_6): for each G-buffer pixel of the rectangle the camera ray's hit
// distance in the level's TLAS where it matches the G-buffer's depth (within the parallax), else -1. The shadow passes of all
// the lights read it instead of tracing the camera ray each (rt_light_shadow.hlsl).

#include "rt_common.hlsli"

RaytracingAccelerationStructure g_scene : register(t0);
Texture2D<float4> g_position : register(t1);
RWTexture2D<float> g_out : register(u0);

cbuffer Constants : register(b0)
{
	row_major float4x4 g_inv_view_proj;
	float3 g_cam_pos;
	float g_max_dist;
	uint g_width;
	uint g_height;
	uint g_frame;
	uint g_mask;
	float3 g_cam_dir;
	uint g_pad27;
	float4 g_unused[4]; // 28..43
	uint g_pad44;
	uint g_pad45;
	uint g_rect_min;
	uint g_rect_max;
};

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	const uint2 pix = uint2(g_rect_min & 0xFFFFu, g_rect_min >> 16) + id.xy;
	if (pix.x > (g_rect_max & 0xFFFFu) || pix.y > (g_rect_max >> 16) || pix.x >= g_width || pix.y >= g_height)
		return;

	const float depth = g_position[pix].z;
	g_out[pix] = -1.0;
	if (!(depth > 0.01) || depth > g_max_dist)
		return;

	const float2 ndc = (float2(pix) + 0.5) / float2(g_width, g_height) * float2(2, -2) + float2(-1, 1);
	const float4 far_point = mul(float4(ndc, 1, 1), g_inv_view_proj);
	const float3 dir = normalize(far_point.xyz / far_point.w - g_cam_pos);
	const float cos_view = dot(dir, g_cam_dir);

	RayDesc primary;
	primary.Origin = g_cam_pos;
	primary.Direction = dir;
	primary.TMin = 0.05;
	primary.TMax = depth / cos_view * 1.1 + 0.5;
	RayQuery<RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> p;
	p.TraceRayInline(g_scene, RAY_FLAG_NONE, g_mask & ~8u, primary);
	while (p.Proceed())
		if (rt_alpha_pass(p.CandidateInstanceID(), p.CandidateGeometryIndex(), p.CandidatePrimitiveIndex(), p.CandidateTriangleBarycentrics()))
			p.CommitNonOpaqueTriangleHit();
	if (p.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
	{
		const float t = p.CommittedRayT();
		if (abs(t * cos_view - depth) <= max(0.1, depth * 0.05))
			g_out[pix] = t;
	}
}
