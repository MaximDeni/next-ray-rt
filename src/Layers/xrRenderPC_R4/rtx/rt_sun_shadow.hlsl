// RTX sun shadows (cs_6_6, inline ray tracing): for each G-buffer pixel a ray toward the sun through the level's TLAS;
// 1 lit, 0 in shadow. When g_tan_half <= 0 (rt_sun_soft 0), writes 1-ray hard shadows directly to g_out ($user$rtx_sun).
// When g_tan_half > 0 (rt_sun_soft 1), traces 1 stochastic ray inside the sun cone:
//   - nrd_mode == 1 (rt_sun_denoiser 1): writes NRD SIGMA inputs (IN_PENUMBRA via g_raw_uav, IN_VIEWZ, IN_NORMAL_ROUGHNESS).
//   - nrd_mode == 0 (rt_sun_denoiser 0): writes (shadow, blocker_dist) into g_raw_uav for legacy temporal/spatial passes.
// The G-buffer is GAMMA's (Screen Space Shaders): rt_Position = (packed view space normal, view depth, hemi/material).

#include "rt_common.hlsli"
#include "NRD.hlsli"

RaytracingAccelerationStructure g_scene : register(t0);
Texture2D<float4> g_position : register(t1);
RWTexture2D<float> g_out : register(u0);

cbuffer Constants : register(b0)
{
	row_major float4x4 g_inv_view_proj; // clip space -> world (X-Ray's row vectors: p * M)
	float3 g_cam_pos;
	float g_max_dist;
	uint g_width;
	uint g_height;
	uint g_frame; // frame index for temporal sample rotation
	uint g_mask;  // instance inclusion: 1 static, 2 trees, 4 dynamic, 8 grass
	float3 g_cam_dir;
	uint g_grass_info_start;
	float3 g_sun_dir; // toward the sun, world space
	float g_bias;     // ray origin offset: g_bias + depth * g_bias_scale along the normal
	row_major float3x4 g_view; // mView's rotation rows (xyz); w components pack NRD viewz/norm UAV heap indices & mode
	float g_bias_scale;
	float g_sun_dist; // how far the shadow rays look
	uint g_raw_uav;   // heap index of RWTexture2D (float2 raw for legacy, or float penumbra for SIGMA)
	float g_tan_half; // tan(radians(rt_sun_angle * 0.5)), 0 when soft shadows are off
};

// Screen Space Shaders' gbuf_unpack_normal (not INTERNAL_AMD)
float3 unpack_normal(float2 n)
{
	float2 theta;
	sincos(n.x * 3.14159f, theta.x, theta.y);
	float2 phi = float2(sqrt(max(0.0, 1.0 - n.y * n.y)), n.y);
	return float3(theta.y * phi.x, theta.x * phi.x, phi.y);
}

// 8x8 Bayer rank [0..63] for high-frequency spatial sample decorrelation
uint bayer8(uint2 p)
{
	uint b = 0;
	[unroll] for (int i = 2; i >= 0; i--)
	{
		uint x = (p.x >> i) & 1u;
		uint y = (p.y >> i) & 1u;
		b = (b << 2) | ((x ^ y) | (y << 1));
	}
	return b;
}

float2 hash22(uint2 p)
{
	uint3 v = uint3(p, p.x ^ (p.y * 1664525u));
	v = v * 1664525u + 1013904223u;
	v.x += v.y * v.z;
	v.y += v.z * v.x;
	v = v ^ (v >> 16u);
	return float2(v.xy & 0xFFFFu) * (1.0 / 65536.0);
}

// Spatio-temporal blue-noise-like 2D sample in [0, 1)^2
float2 stbn_sample(uint2 pix, uint frame)
{
	if (rt_rr_white())
		return rt_white2(pix, frame, 0x5Eu);
	const uint rank = bayer8(pix & 7u);
	// Van der Corput base-2 + base-3 on Bayer rank -> well-distributed 2D strata per 8x8 tile
	const float u0 = float(reversebits(rank) >> 26) * (1.0 / 64.0);
	uint r = rank;
	float u1 = 0.0;
	float f = 1.0 / 3.0;
	[unroll] for (int k = 0; k < 4; k++)
	{
		u1 += float(r % 3u) * f;
		r /= 3u;
		f *= (1.0 / 3.0);
	}
	// Per-tile Cranley-Patterson shift + temporal R2 sequence (plastic constant)
	const float2 tile_shift = hash22(pix >> 3);
	const float2 r2_time = float2(0.7548776662, 0.5698402909) * float(frame & 1023u);
	return frac(float2(u0, u1) + tile_shift + r2_time);
}

// Duff et al. branchless orthonormal basis around unit vector n
void build_onb(float3 n, out float3 t, out float3 b)
{
	const float s = n.z >= 0.0 ? 1.0 : -1.0;
	const float a = -1.0 / (s + n.z);
	const float bx = n.x * n.y * a;
	t = float3(1.0 + s * n.x * n.x * a, s * bx, -s * n.x);
	b = float3(bx, s + n.y * n.y * a, -n.y);
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= g_width || id.y >= g_height)
		return;

	const float4 gb = g_position[id.xy];
	const float depth = gb.z;
	const bool receiver_foliage = abs(rt_unpack_mtl(gb.w) - 1.161290f) < 0.02f; // RTX: GAMMA flora slot
	// RTX: HUD hands and weapon are not in the TLAS and their depth is in the HUD projection: the world position
	// rebuilt from it is a phantom point in front of the eye, whose shadow slid over the hand with every sway of the idle
	// animation (and boiled under the jittered soft ray). Like the lamp shadows (rt_light_shadow.hlsl) they take the
	// eye's visibility of the sun: one straight ray from the camera.
	const float mtl_rx = rt_unpack_mtl(gb.w);
	const bool is_hud = abs(mtl_rx - 1.333333) > 0.020 && !receiver_foliage && mtl_rx > 1.180;
	const bool soft = g_tan_half > 0.0;
	const uint nrd_viewz_uav = asuint(g_view[0][3]);
	const uint nrd_norm_uav = asuint(g_view[1][3]);
	const uint nrd_mode = asuint(g_view[2][3]) & 0xFFFFu;
	// RTX: kMaskHud (0x10) in g_mask: the HUD models are in the TLAS for the HUD pixels' own shadows only
	const uint wmask = g_mask & ~0x10u;
	const uint hud_mask = g_mask & 0x10u;
	const float hud_scale = float(asuint(g_view[2][3]) >> 16) * (1.0 / 16384.0);
	const bool sigma = soft && (nrd_mode != 0u);

	if (!(depth > 0.01) || depth > g_max_dist)
	{
		if (sigma)
		{
			RWTexture2D<float> out_viewz = ResourceDescriptorHeap[nrd_viewz_uav];
			RWTexture2D<float4> out_norm = ResourceDescriptorHeap[nrd_norm_uav];
			RWTexture2D<float> out_pen = ResourceDescriptorHeap[g_raw_uav];
			out_viewz[id.xy] = NRD_FP16_MAX;
			out_norm[id.xy] = float4(0.5, 0.5, 0.5, 1.0);
			out_pen[id.xy] = NRD_FP16_MAX;
		}
		else if (soft)
		{
			RWTexture2D<float2> out_raw = ResourceDescriptorHeap[g_raw_uav];
			out_raw[id.xy] = float2(1.0, -1.0);
		}
		else
		{
			g_out[id.xy] = 1.0; // sky: nothing to shade
		}
		return;
	}

	// The pixel's world position from its view depth along the camera ray
	const float2 ndc = (float2(id.xy) + 0.5) / float2(g_width, g_height) * float2(2, -2) + float2(-1, 1);
	const float4 far_point = mul(float4(ndc, 1, 1), g_inv_view_proj);
	const float3 dir = normalize(far_point.xyz / far_point.w - g_cam_pos);
	const float cos_view = dot(dir, g_cam_dir);
	const float3 world = g_cam_pos + dir * (depth / cos_view);

	const float3 n_view = unpack_normal(gb.xy);
	const float3 n_gb = normalize(mul((float3x3)g_view, n_view));

	// Trace primary camera ray to find the true surface & triangle geometric normal (G-buffer has parallax offset and
	// normal-mapped normals, which cause self-intersection if used to bias the shadow ray or clamp the sun cone).
	float3 n_geom = n_gb;
	bool has_geom = false;
	bool two_sided = false;
	float3 origin = world + n_gb * (g_bias + depth * g_bias_scale);
	if (!is_hud)
	{
		float t;
		float3 ng;
		bool geom_ok, two;
		if (rt_primary_hit(g_scene, wmask & ~8u, id.xy, g_cam_pos, dir, depth / cos_view * 1.1 + 0.5, t, ng, geom_ok, two))
		{
			if (abs(t * cos_view - depth) <= max(0.1, depth * 0.05))
			{
				const float pull = 0.01 + t * 0.0005;
				if (geom_ok)
				{
					n_geom = ng;
					has_geom = true;
					two_sided = two;
				}
				float3 push_n = n_geom;
				if (two_sided && dot(push_n, g_sun_dir) < 0.0)
					push_n = -push_n;
				origin = g_cam_pos + dir * (t - pull) + push_n * pull;
			}
		}
	}

	// Choose sun-facing side for two-sided / fallback surfaces; solid triangles backfacing the sun have NoL <= 0
	float3 n_sun = n_geom;
	const bool backfaced = has_geom && !two_sided && dot(n_geom, g_sun_dir) <= 0.0;
	if (!has_geom || two_sided)
	{
		if (dot(n_sun, g_sun_dir) < 0.0)
			n_sun = -n_sun;
		if (!has_geom)
			origin = world + n_sun * (g_bias + depth * g_bias_scale);
	}
	if (is_hud)
	{
		origin = g_cam_pos;
		n_sun = g_sun_dir;
	}

	if (sigma)
	{
		RWTexture2D<float> out_viewz = ResourceDescriptorHeap[nrd_viewz_uav];
		RWTexture2D<float4> out_norm = ResourceDescriptorHeap[nrd_norm_uav];
		RWTexture2D<float> out_pen = ResourceDescriptorHeap[g_raw_uav];
		out_viewz[id.xy] = depth;
		out_norm[id.xy] = NRD_FrontEnd_PackNormalAndRoughness(has_geom ? n_geom : n_gb, 1.0, 0.0);

		if (backfaced)
		{
			out_pen[id.xy] = 0.0; // NoL <= 0: SIGMA expects 0.0
			return;
		}
	}

	float3 sdir = g_sun_dir;
	if (soft && !is_hud)
	{
		const float2 u = stbn_sample(id.xy, g_frame);
		const float rad = sqrt(u.x) * g_tan_half;
		const float phi = u.y * 6.2831853;
		float3 t, b;
		build_onb(g_sun_dir, t, b);
		const float3 jittered = normalize(g_sun_dir + (t * cos(phi) + b * sin(phi)) * rad);
		if (dot(jittered, n_sun) > 0.001)
			sdir = jittered;
	}

	// RTX: leaves let the sun through stochastically, a new draw per pixel and frame (the denoisers average it)
	const uint fseed = rt_pcg(id.x * 1973u + id.y * 9277u + g_frame * 26699u);
	uint fpass = 0u;
	RayDesc ray;
	ray.Origin = origin;
	ray.Direction = sdir;
	ray.TMin = is_hud ? 0.05 : 0.0;
	ray.TMax = g_sun_dist;

	// RTX: the hand or weapon shadowing itself. The world part comes from the eye (above), the HUD part from the
	// pixel's own point on the HUD model: its position through the HUD projection (NDC * hud_scale is the same view ray
	// in the world projection), the ray sees only kMaskHud
	float hud_t = -1.0;
	if (is_hud && hud_mask != 0u && hud_scale > 0.0 && dot(n_gb, g_sun_dir) > 0.0)
	{
		const float4 fh = mul(float4(ndc * hud_scale, 1, 1), g_inv_view_proj);
		const float3 dir_h = normalize(fh.xyz / fh.w - g_cam_pos);
		const float3 p_h = g_cam_pos + dir_h * (depth / max(dot(dir_h, g_cam_dir), 1e-4));
		RayDesc hr;
		hr.Origin = p_h + n_gb * (0.004 + depth * 0.004);
		hr.Direction = g_sun_dir;
		hr.TMin = 0.0;
		hr.TMax = 4.0;
		RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> hq;
		hq.TraceRayInline(g_scene, RAY_FLAG_NONE, hud_mask, hr);
		while (hq.Proceed())
			if (rt_alpha_pass(hq.CandidateInstanceID(), hq.CandidateGeometryIndex(), hq.CandidatePrimitiveIndex(), hq.CandidateTriangleBarycentrics()))
				hq.CommitNonOpaqueTriangleHit();
		if (hq.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
			hud_t = max(hq.CommittedRayT(), 0.01);
	}

	if (!soft)
	{
		// Hard mode: first counted hit ends the search immediately
		RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> q;
		q.TraceRayInline(g_scene, RAY_FLAG_NONE, wmask, ray);
		while (q.Proceed())
			if (rt_shadow_blocks(q.CandidateInstanceID(), q.CandidateGeometryIndex(), q.CandidatePrimitiveIndex(), q.CandidateTriangleBarycentrics(), fseed, fpass, receiver_foliage))
				q.CommitNonOpaqueTriangleHit();
		g_out[id.xy] = (q.CommittedStatus() == COMMITTED_TRIANGLE_HIT || hud_t > 0.0) ? 0.0 : 1.0;
	}
	else if (sigma)
	{
		// Soft mode (NRD SIGMA): closest hit gives distanceToOccluder for SIGMA_FrontEnd_PackPenumbra
		RayQuery<RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> q;
		q.TraceRayInline(g_scene, RAY_FLAG_NONE, wmask, ray);
		while (q.Proceed())
			if (rt_shadow_blocks(q.CandidateInstanceID(), q.CandidateGeometryIndex(), q.CandidatePrimitiveIndex(), q.CandidateTriangleBarycentrics(), fseed, fpass, receiver_foliage))
				q.CommitNonOpaqueTriangleHit();
		float dist_to_occ = (q.CommittedStatus() == COMMITTED_TRIANGLE_HIT) ? max(q.CommittedRayT(), 0.01) : NRD_FP16_MAX;
		if (hud_t > 0.0)
			dist_to_occ = min(dist_to_occ, hud_t);
		RWTexture2D<float> out_pen = ResourceDescriptorHeap[g_raw_uav];
		out_pen[id.xy] = SIGMA_FrontEnd_PackPenumbra(dist_to_occ, g_tan_half);
	}
	else
	{
		// Soft mode (legacy): closest hit gives physical blocker distance for custom temporal+spatial passes
		RayQuery<RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> q;
		q.TraceRayInline(g_scene, RAY_FLAG_NONE, wmask, ray);
		while (q.Proceed())
			if (rt_shadow_blocks(q.CandidateInstanceID(), q.CandidateGeometryIndex(), q.CandidatePrimitiveIndex(), q.CandidateTriangleBarycentrics(), fseed, fpass, receiver_foliage))
				q.CommitNonOpaqueTriangleHit();
		const bool hit = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
		float occ_t = hit ? max(q.CommittedRayT(), 0.01) : -1.0;
		if (hud_t > 0.0)
			occ_t = (occ_t > 0.0) ? min(occ_t, hud_t) : hud_t;
		RWTexture2D<float2> out_raw = ResourceDescriptorHeap[g_raw_uav];
		out_raw[id.xy] = float2((hit || hud_t > 0.0) ? 0.0 : 1.0, occ_t);
	}
}
