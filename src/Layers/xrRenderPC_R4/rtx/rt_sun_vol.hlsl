// RTX: sun visibility in a camera-aligned froxel grid for the volumetric sun shafts (cs_6_6).
// One shadow ray toward the sun per froxel (jittered inside it), accumulated over frames with reprojection through the
// previous view-projection. The grid is stored as a 2D atlas of depth slices (kVolTiles x kVolTiles tiles of
// kVolX x kVolY), read by the patched accum_volumetric_sun.ps in place of the sun's shadow map (not drawn under rt_sun 1).

#include "rt_common.hlsli"

RaytracingAccelerationStructure g_scene : register(t0);
RWTexture2D<float> g_out : register(u0);

cbuffer Constants : register(b0)
{
	row_major float4x4 g_inv_view_proj; // clip -> world (X-Ray row vectors: p * M)
	float3 g_cam_pos;
	float g_max_dist;
	uint g_width;   // kVolX
	uint g_height;  // kVolY
	uint g_frame;
	uint g_mask;
	float3 g_cam_dir;
	uint g_hist_srv; // previous atlas (0xFFFFFFFF: none)
	row_major float4x4 g_prev_view_proj; // world -> previous clip
	float3 g_prev_cam;
	uint g_reset;
};

static const uint kVolX = 160u;
static const uint kVolY = 90u;
static const uint kVolZ = 64u;
static const uint kVolTiles = 8u;
static const float kVolNear = 0.5f;
static const float kVolFar = 200.0f;

float vol_slice_dist(float s) // slice coordinate (0..kVolZ) -> distance along the view ray
{
	return kVolNear * exp2(s / float(kVolZ) * log2(kVolFar / kVolNear));
}

float vol_dist_slice(float d)
{
	return log2(max(d, kVolNear) / kVolNear) / log2(kVolFar / kVolNear) * float(kVolZ);
}

float vol_hist_tap(Texture2D<float> h, float2 xy, uint z) // xy in froxel units (0..kVolX), bilinear inside the tile
{
	const float2 c = clamp(xy, 0.5f, float2(kVolX, kVolY) - 0.5f);
	const float2 tile = float2(z % kVolTiles, z / kVolTiles) * float2(kVolX, kVolY);
	const float2 atlas = float2(kVolX * kVolTiles, kVolY * kVolTiles);
	return h.SampleLevel(g_smp_linear, (tile + c) / atlas, 0);
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= kVolX || id.y >= kVolY || id.z >= kVolZ)
		return;

	// jitter inside the froxel, different every frame (R2 sequence + per-cell hash)
	const uint n = g_frame * 7u + (id.x * 73856093u ^ id.y * 19349663u ^ id.z * 83492791u) % 64u;
	const float3 j = frac(float3(0.5f, 0.5f, 0.5f) + float(n) * float3(0.7548776662f, 0.5698402910f, 0.4140337400f));

	const float2 uv = (float2(id.xy) + j.xy) / float2(kVolX, kVolY);
	const float2 ndc = uv * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f);
	const float4 fp = mul(float4(ndc, 1.0f, 1.0f), g_inv_view_proj);
	const float3 dir = normalize(fp.xyz / fp.w - g_cam_pos);
	// accum_volumetric_sun.ps marches by view-space distance along the normalised view ray: the same metric here
	const float dist = vol_slice_dist(float(id.z) + j.z);
	const float3 pos = g_cam_pos + dir * dist;

	// the froxel centre in the previous frame's grid
	float hist = -1.0f;
	if (g_reset == 0u && g_hist_srv != 0xFFFFFFFFu)
	{
		const float3 c_pos = g_cam_pos + dir * vol_slice_dist(float(id.z) + 0.5f);
		const float4 pc = mul(float4(c_pos, 1.0f), g_prev_view_proj);
		if (pc.w > 1e-4f)
		{
			const float2 puv = float2(pc.x / pc.w, -pc.y / pc.w) * 0.5f + 0.5f;
			const float ps = vol_dist_slice(length(c_pos - g_prev_cam)) - 0.5f;
			if (all(puv > 0.0f) && all(puv < 1.0f) && ps > -0.5f && ps < float(kVolZ) - 0.5f)
			{
				Texture2D<float> htex = ResourceDescriptorHeap[g_hist_srv];
				const float sc = clamp(ps, 0.0f, float(kVolZ - 1u));
				const uint z0 = uint(sc);
				const uint z1 = min(z0 + 1u, kVolZ - 1u);
				const float2 pxy = puv * float2(kVolX, kVolY);
				hist = lerp(vol_hist_tap(htex, pxy, z0), vol_hist_tap(htex, pxy, z1), frac(sc));
			}
		}
	}

	// RTX: half of the froxels trace per frame (checkerboard in x, y, z), the others keep their reprojected history
	float result;
	if (hist >= 0.0f && ((id.x + id.y + id.z + g_frame) & 1u) != 0u)
	{
		result = hist;
	}
	else
	{
		RayDesc ray;
		ray.Origin = pos;
		ray.Direction = g_to_sun;
		ray.TMin = 0.02f;
		ray.TMax = max(g_sun_max_dist, 100.0f);
		RayQuery<RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> q;
		q.TraceRayInline(g_scene, RAY_FLAG_NONE, g_mask, ray);
		const uint fseed = rt_pcg(n * 26699u + id.x * 1973u + id.y * 9277u + id.z * 7919u); // leaves let the sun through
		uint fpass = 0u;
		while (q.Proceed())
			if (rt_shadow_blocks(q.CandidateInstanceID(), q.CandidateGeometryIndex(), q.CandidatePrimitiveIndex(), q.CandidateTriangleBarycentrics(), fseed, fpass))
				q.CommitNonOpaqueTriangleHit();
		const float vis = (q.CommittedStatus() == COMMITTED_TRIANGLE_HIT) ? 0.0f : 1.0f;
		result = hist >= 0.0f ? lerp(hist, vis, 0.2f) : vis; // 0.2 per traced frame ~ 0.1 per frame overall, as before
	}
	const uint2 tile = uint2(id.z % kVolTiles, id.z / kVolTiles) * uint2(kVolX, kVolY);
	g_out[tile + id.xy] = result;
}
