// RTX ambient occlusion (cs_6_6, inline ray tracing): cosine-weighted hemisphere rays from the primary hit
// (geometric normal, alpha-tested foliage/grass, terrain Depth Offset aware). Outputs raw AO in [0, 1] (R16F).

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
	uint g_full_w;
	uint g_full_h;
	uint g_scale;
	uint g_mv_srv;
	uint g_ao_rays;
	row_major float3x4 g_view;
	float g_ao_radius;
	float g_terrain_high_dist;
	float g_terrain_max_push;
	float g_terrain_est_push;
};

uint bayer8(uint2 p)
{
	uint b = 0u;
	[unroll] for (int i = 2; i >= 0; --i)
	{
		const uint x = (p.x >> i) & 1u;
		const uint y = (p.y >> i) & 1u;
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
	v ^= v >> 16u;
	return float2(v.xy & 0xFFFFu) * (1.0f / 65536.0f);
}

// Spatio-temporal blue-noise 2D sample in [0, 1)^2
float2 stbn_sample(uint2 pix, uint sample_idx)
{
	const uint rank = bayer8(pix & 7u);
	const float u0 = float(reversebits(rank) >> 26) * (1.0f / 64.0f);
	uint r = rank;
	float u1 = 0.0f;
	float f = 1.0f / 3.0f;
	[unroll] for (int k = 0; k < 4; ++k)
	{
		u1 += float(r % 3u) * f;
		r /= 3u;
		f *= (1.0f / 3.0f);
	}
	const float2 tile_shift = hash22(pix >> 3);
	const float2 r2_time = float2(0.7548776662f, 0.5698402909f) * float(sample_idx & 1023u);
	return frac(float2(u0, u1) + tile_shift + r2_time);
}

void build_onb(float3 n, out float3 t, out float3 b)
{
	const float s = n.z >= 0.0f ? 1.0f : -1.0f;
	const float a = -1.0f / (s + n.z);
	const float bx = n.x * n.y * a;
	t = float3(1.0f + s * n.x * n.x * a, s * bx, -s * n.x);
	b = float3(bx, s + n.y * n.y * a, -n.y);
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= g_width || id.y >= g_height)
		return;

	const uint2 full_xy = min(id.xy * g_scale, uint2(g_full_w - 1u, g_full_h - 1u));
	const float4 gb = g_position[full_xy];
	const float depth = gb.z;
	if (!(depth > 0.01f) || depth > g_max_dist || depth >= 120.0f)
	{
		g_out[id.xy] = 1.0f;
		return;
	}

	const float mtl = rt_unpack_mtl(gb.w);
	const bool m_terrain = abs(mtl - 1.333333f) <= 0.020f;
	const bool m_flora = (!m_terrain) && (abs(mtl - 1.161290f) <= 0.020f);
	bool is_hud = (!m_terrain) && (!m_flora) && (mtl > 1.180f);
	if (g_mv_srv != 0xFFFFFFFFu)
	{
		Texture2D<float4> mv_tex = ResourceDescriptorHeap[g_mv_srv];
		if (mv_tex[full_xy].z > 0.5f)
			is_hud = true;
	}
	if (is_hud)
	{
		g_out[id.xy] = 1.0f;
		return;
	}

	const float2 ndc = (float2(full_xy) + 0.5f) / float2(g_full_w, g_full_h) * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f);
	const float4 far_point = mul(float4(ndc, 1.0f, 1.0f), g_inv_view_proj);
	const float3 dir = normalize(far_point.xyz / far_point.w - g_cam_pos);
	const float cos_view = max(dot(dir, g_cam_dir), 1e-4f);
	float3 world = g_cam_pos + dir * (depth / cos_view);

	const float3 n_gb = normalize(mul((float3x3)g_view, rt_unpack_gbuf_normal(gb.xy)));
	const float cos_surf = max(abs(dot(dir, n_gb)), 0.3f);
	const bool high_terrain = m_terrain && (depth < g_terrain_high_dist);
	if (high_terrain)
		world -= dir * (g_terrain_est_push / cos_surf);

	// Primary camera ray finds the true RT triangle & geometric normal (avoids G-buffer parallax / Depth Offset)
	float3 n_geom = n_gb;
	bool has_geom = false;
	float3 origin = world + n_gb * (m_flora ? (0.04f + depth * 0.004f) : (0.02f + depth * 0.002f));
	// RTX: flora keeps the G-buffer point: RT grass and crowns do not stand where the raster drew them (wind profile,
	// LOD), the ray hit another blade and the AO of that pixel jumped between two surfaces from frame to frame
	if (!m_flora)
	{
		const float extra_near = high_terrain ? (g_terrain_max_push / cos_surf) * cos_view : 0.0f;
		const float extra_far = high_terrain ? (0.06f / cos_surf) * cos_view : 0.0f;
		const float tol_base = max(0.10f, depth * 0.05f);

		RayDesc primary;
		primary.Origin = g_cam_pos;
		primary.Direction = dir;
		primary.TMin = 0.05f;
		primary.TMax = (depth / cos_view) * 1.1f + 0.5f;
		RayQuery<RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> p;
		// RTX: grass is in the primary ray for flora pixels: a blade then gets its own (sideways) geometric normal and
		// its AO rays pass through the neighbouring blades, instead of starting from the ground behind it facing the sky
		// RTX: grass is in the primary ray for flora pixels: a blade then gets its own (sideways) geometric normal and
		// its AO rays pass through the neighbouring blades, instead of starting from the ground behind it facing the sky
		p.TraceRayInline(g_scene, RAY_FLAG_NONE, m_flora ? g_mask : (g_mask & ~8u), primary);
		while (p.Proceed())
			if (rt_alpha_pass(p.CandidateInstanceID(), p.CandidateGeometryIndex(), p.CandidatePrimitiveIndex(), p.CandidateTriangleBarycentrics()))
				p.CommitNonOpaqueTriangleHit();

		if (p.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
		{
			const float t = p.CommittedRayT();
			const float hit_z = t * cos_view;
			if ((depth - hit_z) <= (tol_base + extra_near) && (hit_z - depth) <= (tol_base + extra_far))
			{
				uint hit_flags = 0u;
				float3 ng;
				if (rt_hit_geom_normal(p.CommittedInstanceID(), p.CommittedGeometryIndex(), p.CommittedPrimitiveIndex(),
				                       p.CommittedObjectToWorld3x4(), dir, ng, hit_flags))
				{
					n_geom = ng;
					has_geom = true;
				}
				const float pull = 0.01f + t * 0.0005f;
				origin = g_cam_pos + dir * (t - pull) + n_geom * pull;
			}
		}
	}

	float3 t_vec, b_vec;
	build_onb(n_geom, t_vec, b_vec);

	const uint rays = clamp(g_ao_rays, 1u, 4u);
	const float radius = max(g_ao_radius, 0.1f);
	const float tmin = has_geom ? 0.01f : 0.04f;
	float occ_sum = 0.0f;

	for (uint r = 0u; r < rays; ++r)
	{
		const float2 u_raw = stbn_sample(id.xy, g_frame * rays + r);
		const float u_phi = frac(u_raw.x + float(r) / float(rays));
		const float u_cos = clamp(u_raw.y * 0.96f, 0.0f, 0.96f);
		const float phi = u_phi * 6.2831853f;
		const float sin_theta = sqrt(u_cos);
		const float cos_theta = sqrt(1.0f - u_cos);
		float s_phi, c_phi;
		sincos(phi, s_phi, c_phi);
		const float3 ao_dir = t_vec * (c_phi * sin_theta) + b_vec * (s_phi * sin_theta) + n_geom * cos_theta;

		RayDesc ray;
		ray.Origin = origin;
		ray.Direction = ao_dir;
		ray.TMin = tmin;
		ray.TMax = radius;

		// RTX: grass blades stop an AO ray with probability 0.5. Opaque grass that sways in the wind (and not exactly
		// as in the raster) made the AO under and inside grass pump with the gusts; half-transparent grass averages out
		RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> q;
		q.TraceRayInline(g_scene, RAY_FLAG_NONE, g_mask, ray);
		uint rng = (id.x * 73856093u) ^ (id.y * 19349663u) ^ ((g_frame * rays + r) * 83492791u);
		while (q.Proceed())
		{
			const uint c_inst = q.CandidateInstanceID();
			const uint c_geom = q.CandidateGeometryIndex();
			if (!rt_alpha_pass(c_inst, c_geom, q.CandidatePrimitiveIndex(), q.CandidateTriangleBarycentrics()))
				continue;
			GeomInfo cg;
			if (rt_lookup_geom(c_inst, c_geom, cg) && (cg.flags & kGeomGrass) != 0u)
			{
				// RTX: the same half of the blades every frame (hash of the triangle), not a new coin per frame
				uint hb = c_inst * 0x9e3779b1u ^ c_geom * 0x85ebca77u ^ q.CandidatePrimitiveIndex() * 0xc2b2ae3du;
				hb ^= hb >> 16; hb *= 0x7feb352du; hb ^= hb >> 15; hb *= 0x846ca68bu; hb ^= hb >> 16;
				if ((hb & 1u) != 0u)
					continue;
			}
			q.CommitNonOpaqueTriangleHit();
		}

		if (q.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
		{
			const float ht = q.CommittedRayT();
			occ_sum += 1.0f - smoothstep(0.0f, radius, ht);
		}
	}

	g_out[id.xy] = saturate(1.0f - occ_sum / float(rays));
}
