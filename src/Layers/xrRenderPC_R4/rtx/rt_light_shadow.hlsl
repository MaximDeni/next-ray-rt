// RTX shadows of local lights (cs_6_6, inline ray tracing): for each G-buffer pixel of the light's screen rectangle whose
// surface the light reaches, a ray from the surface to the light through the level's TLAS. 1 lit, 0 in shadow. One pass
// per light (a spot, or one omnipart face of a point light), run right before the light's accumulation draw, into the
// one shared mask ($user$rtx_light, R8) that the patched accum_base.ps reads where it read shadow( PS ).
// Soft shadows (g_soft_slot != 0xFFFFFFFF): one stochastic ray to a point on the light's disc (radius li.radius) with the
// closest hit, into the raw texture (shadow, penumbra radius in metres; -1 no blocker, -2 outside the light) for the temporal
// and spatial passes (rt_light_temporal.hlsl, rt_light_spatial.hlsl), which write the final mask. The penumbra radius of a
// blocker at b from the receiver and L from the light is b * radius / (L - b).
// The G-buffer is GAMMA's (Screen Space Shaders): rt_Position = (packed view space normal, view depth, hemi/material).

#include "rt_common.hlsli"

RaytracingAccelerationStructure g_scene : register(t0);
Texture2D<float4> g_position : register(t1);
RWTexture2D<float> g_out : register(u0);

struct LightInfo
{
	float3 pos;
	float range;
	float3 dir;
	float cos_half; // cosine of the cone's half angle; below -0.5: the whole sphere
	float radius;   // size of the light for soft shadows (m)
	float exclude;  // distance around the light center excluded from shadow hits (m)
	float2 pad;
};

cbuffer Constants : register(b0)
{
	row_major float4x4 g_inv_view_proj; // clip space -> world (X-Ray's row vectors: p * M)
	float3 g_cam_pos;
	float g_max_dist;
	uint g_width;
	uint g_height;
	uint g_frame;  // frame index for temporal sample rotation
	uint g_mask;   // instance inclusion: 1 static, 2 trees, 4 dynamic, 8 grass
	float3 g_cam_dir;
	uint g_surf_srv;     // heap index of Texture2D<float>: the primary ray's hit distance (rt_light_surface.hlsl), <= 0 none
	uint g_lights_srv;   // heap index of StructuredBuffer<LightInfo>
	uint g_light_index;  // this pass's light in it
	float g_bias;        // ray origin offset: g_bias + depth * g_bias_scale along the normal
	float g_bias_scale;
	row_major float3x4 g_view; // mView's rotation rows (xyz), w unused: world normal = mul(g_view, view normal)
	uint g_raw_uav;      // soft shadows: heap index of RWTexture2D<float2> (shadow, penumbra radius), slot layout as the mask
	uint g_soft_slot;    // soft shadows: the light's history slot (0xFFFFFFFF: hard shadows)
	uint g_rect_min;     // the pass's screen rectangle in pixels: x | y << 16
	uint g_rect_max;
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
		return rt_white2(pix, frame, 0x11u);
	const uint rank = bayer8(pix & 7u);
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
	const float2 tile_shift = hash22(pix >> 3);
	const float2 r2_time = float2(0.7548776662, 0.5698402909) * float(frame & 1023u);
	return frac(float2(u0, u1) + tile_shift + r2_time);
}

// Duff et al. branchless orthonormal basis around unit vector n
void build_onb(float3 n, out float3 t, out float3 b)
{
	const float sg = n.z >= 0.0 ? 1.0 : -1.0;
	const float a = -1.0 / (sg + n.z);
	const float bx = n.x * n.y * a;
	t = float3(1.0 + sg * n.x * n.x * a, sg * bx, -sg * n.x);
	b = float3(bx, sg + n.y * n.y * a, -n.y);
}

// The pixel is lit by the light, or outside it: the mask (hard) or the raw texture (soft) says so
void write_lit(uint2 pix, bool outside)
{
	if (g_soft_slot != 0xFFFFFFFFu)
	{
		RWTexture2D<float2> raw = ResourceDescriptorHeap[g_raw_uav];
		raw[pix] = float2(1.0, outside ? -2.0 : -1.0);
	}
	else
	{
		g_out[pix] = 1.0;
	}
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	const uint2 pix = uint2(g_rect_min & 0xFFFFu, g_rect_min >> 16) + id.xy;
	if (pix.x > (g_rect_max & 0xFFFFu) || pix.y > (g_rect_max >> 16) || pix.x >= g_width || pix.y >= g_height)
		return;

	const float4 gb = g_position[pix];
	const float depth = gb.z;
	if (!(depth > 0.01) || depth > min(g_max_dist, 120.0))
	{
		write_lit(pix, true); // sky and the far distance: nothing to shade
		return;
	}
	const float mtl = rt_unpack_mtl(gb.w);
	const bool m_terrain = abs(mtl - 1.333333) <= 0.020;
	const bool m_flora = !m_terrain && abs(mtl - 1.161290) <= 0.020;
	const bool is_hud = !m_terrain && !m_flora && mtl > 1.180;

	StructuredBuffer<LightInfo> lights = ResourceDescriptorHeap[g_lights_srv];
	const LightInfo li = lights[g_light_index];

	// The pixel's world position from its view depth along the camera ray
	const float2 ndc = (float2(pix) + 0.5) / float2(g_width, g_height) * float2(2, -2) + float2(-1, 1);
	const float4 far_point = mul(float4(ndc, 1, 1), g_inv_view_proj);
	const float3 dir = normalize(far_point.xyz / far_point.w - g_cam_pos);
	const float cos_view = dot(dir, g_cam_dir);
	const float3 world = g_cam_pos + dir * (depth / cos_view);

	const float3 n_view = unpack_normal(gb.xy);
	const float3 n0 = normalize(mul((float3x3)g_view, n_view));

	// Does the light's volume touch this pixel (a bit more than the volume: the G-buffer position is parallax-moved), and does
	// its light reach it at all: the light model's attenuation 1 - d^2 / (0.95 R)^2 is about 0 near the range, and the
	// diffuse term 0 on a surface facing away (margin: two-sided foliage, bump-mapped normals). Always trace m_flora:
	// deffer_grass writes a fake-up normal while accum_base tilts MAT_FLORA_SENTINEL normals toward the light, so a low
	// light behind a wall would otherwise skip its shadow ray and bleed through. The mask is 1 elsewhere
	const float3 to_pix = world - li.pos;
	const float d2 = dot(to_pix, to_pix);
	const float r95 = li.range * 0.95;
	bool inside = d2 < r95 * r95 && (m_flora || dot(n0, to_pix) < 0.3 * sqrt(d2));
	if (inside && li.cos_half > -0.5)
		inside = dot(to_pix, li.dir) > li.cos_half * sqrt(d2) - 0.3;
	if (!inside)
	{
		write_lit(pix, true);
		return;
	}

	// The G-buffer's position is moved by GAMMA's parallax shaders (up to a few % of the depth, into the surface), and
	// the level has coincident faces of opposite winding (two-sided materials): from under a surface no face culling
	// keeps the ray off them. So the shadow ray starts on the traced surface itself where the camera ray found it at
	// the G-buffer's depth (rt_light_surface.hlsl, once for all the lights), pulled a little toward the camera; elsewhere
	// (grass, the weapon, dynamic objects: not in the scene) from the G-buffer position offset along the normal.
	float3 surf = world;
	float off = g_bias + depth * g_bias_scale;
	if (!is_hud)
	{
		Texture2D<float> surf_t = ResourceDescriptorHeap[g_surf_srv];
		const float t = surf_t[pix];
		if (t > 0.0)
		{
			off = 0.01 + t * 0.0005;
			surf = g_cam_pos + dir * (t - off);
		}
	}

	float3 n = n0;
	if (dot(n, li.pos - surf) < 0)
		n = -n; // toward the light's side (two-sided foliage faces either way)

	RayDesc ray;
	// HUD hands/weapon are not in the TLAS and draw over nearby walls: trace from the eye so the barrel doesn't
	// poke behind close walls, and skip soft-shadow disc jitter so penumbra noise doesn't flicker on the HUD.
	ray.Origin = is_hud ? g_cam_pos : (surf + n * off);
	const float3 to_center = li.pos - ray.Origin;
	const float len_center = length(to_center);
	if (len_center <= li.exclude)
	{
		write_lit(pix, false);
		return;
	}

	float3 target = li.pos;
	const bool soft = g_soft_slot != 0xFFFFFFFFu;
	if (soft && !is_hud)
	{
		// a point on the light's disc facing the receiver
		const float2 u = stbn_sample(pix, g_frame * 4u + g_soft_slot * 7u);
		float3 tb, bb;
		build_onb(to_center / len_center, tb, bb);
		const float phi = u.y * 6.2831853;
		target += (tb * cos(phi) + bb * sin(phi)) * (sqrt(u.x) * li.radius);
		// Keep disc samples on the front side of the receiver's tangent plane so a wall lamp doesn't ray-march into the wall
		const float dc = dot(to_center, n);
		if (dc > 0.0)
		{
			const float min_dn = min(dc * 0.5, 0.02);
			const float dn = dot(target - ray.Origin, n);
			if (dn < min_dn)
				target += n * (min_dn - dn);
		}
	}
	const float3 to_target = target - ray.Origin;
	const float len = length(to_target);
	ray.Direction = to_target / max(len, 1e-4);
	ray.TMin = is_hud ? 0.05 : 0.0;
	ray.TMax = min(max(len_center - li.exclude, 0.0), max(len - 0.03, 0.0));
	if (ray.TMax <= 0.0)
	{
		write_lit(pix, false);
		return;
	}

	// RTX: the hand or weapon shadowing itself. The world part is traced from the eye (above); the HUD part from
	// the pixel's own point on the HUD model (its position through the HUD projection: NDC * g_view[.][3] is the same
	// view ray in the world projection) toward the light, against kMaskHud (0x10) only
	const uint hud_mask = g_mask & 0x10u;
	bool hud_hit = false;
	float hud_t = 0.0;
	if (is_hud && hud_mask != 0u && g_view[0][3] > 0.0)
	{
		const float4 fh = mul(float4(ndc * float2(g_view[0][3], g_view[1][3]), 1, 1), g_inv_view_proj);
		const float3 dir_h = normalize(fh.xyz / fh.w - g_cam_pos);
		const float3 p_h = g_cam_pos + dir_h * (depth / max(dot(dir_h, g_cam_dir), 1e-4));
		const float3 to_l = li.pos - p_h;
		const float dl = length(to_l);
		if (dot(n0, to_l) > 0.0 && dl > li.exclude)
		{
			RayDesc hr;
			hr.Origin = p_h + n0 * (0.004 + depth * 0.004);
			hr.Direction = to_l / dl;
			hr.TMin = 0.0;
			hr.TMax = min(dl - li.exclude, 4.0);
			RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> hq;
			hq.TraceRayInline(g_scene, RAY_FLAG_NONE, hud_mask, hr);
			while (hq.Proceed())
				if (rt_alpha_pass(hq.CandidateInstanceID(), hq.CandidateGeometryIndex(), hq.CandidatePrimitiveIndex(), hq.CandidateTriangleBarycentrics()))
					hq.CommitNonOpaqueTriangleHit();
			if (hq.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
			{
				hud_hit = true;
				hud_t = max(hq.CommittedRayT(), 0.01);
			}
		}
	}

	// grass (many alpha-tested blades) shadows only close to the camera, where its shadow can be seen
	const uint wmask = g_mask & ~0x10u;
	const uint mask = depth > 15.0 ? (wmask & ~8u) : wmask;
	if (soft)
	{
		// closest hit: the blocker's distance sizes the penumbra
		RayQuery<RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> q;
		q.TraceRayInline(g_scene, RAY_FLAG_NONE, mask, ray);
		while (q.Proceed())
			if (rt_alpha_pass(q.CandidateInstanceID(), q.CandidateGeometryIndex(), q.CandidatePrimitiveIndex(), q.CandidateTriangleBarycentrics()))
				q.CommitNonOpaqueTriangleHit();
		const bool hit = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT || hud_hit;
		float pen = -1.0;
		if (hit)
		{
			float b = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT ? max(q.CommittedRayT(), 0.01) : 1e9;
			if (hud_hit)
				b = min(b, hud_t);
			pen = max(b * li.radius / max(len - b, 0.05), 0.0005);
		}
		RWTexture2D<float2> raw = ResourceDescriptorHeap[g_raw_uav];
		raw[pix] = float2(hit ? 0.0 : 1.0, pen);
	}
	else
	{
		RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> q;
		q.TraceRayInline(g_scene, RAY_FLAG_NONE, mask, ray);
		while (q.Proceed())
			if (rt_alpha_pass(q.CandidateInstanceID(), q.CandidateGeometryIndex(), q.CandidatePrimitiveIndex(), q.CandidateTriangleBarycentrics()))
				q.CommitNonOpaqueTriangleHit();
		g_out[pix] = (q.CommittedStatus() == COMMITTED_TRIANGLE_HIT || hud_hit) ? 0.0 : 1.0;
	}
}
