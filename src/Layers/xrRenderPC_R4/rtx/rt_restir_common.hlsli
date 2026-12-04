// RTX: ReSTIR DI shared constants, reservoir helpers, and Atmospherics Lit_BRDF port.
#include "rt_common.hlsli"

RaytracingAccelerationStructure g_scene : register(t0);
Texture2D<float4> g_position : register(t1);

cbuffer Constants : register(b0)
{
	row_major float4x4 g_prev_vp; // 0..15
	float3 g_cam_pos;             // 16..18
	uint g_frame;                 // 19
	uint g_width;                 // 20
	uint g_height;                // 21
	uint g_albedo_srv;            // 22
	uint g_mv_srv;                // 23
	float3 g_ray_tl;              // 24..26
	uint g_res_uav;               // 27
	float3 g_ray_dx;              // 28..30
	uint g_res_srv;               // 31
	float3 g_ray_dy;              // 32..34
	uint g_res_prev_srv;          // 35
	uint g_diff_uav;              // 36
	uint g_spec_uav;              // 37
	uint g_mask;                  // 38
	float g_max_dist;             // 39
	uint g_flags;                 // 40: bit 0: reset, bit 1: rr_raw, bits 8..15: cands, bits 16..19: spatial_iter, bit 20: denoise_reset
	uint g_diff_srv;              // 41 (temporal/spatial: surf_curr_uav; denoise: diff_raw_srv)
	uint g_spec_srv;              // 42 (temporal/spatial: surf_prev_srv; denoise: spec_raw_srv)
	uint g_hist_diff_srv;         // 43
	uint g_hist_spec_srv;         // 44
	uint g_prev_z_srv;            // 45
	uint g_out_z_uav;             // 46 (temporal: remap_srv; denoise: z_curr_uav)
	uint g_aux;                   // 47
};

struct RestirSurfHist
{
	float depth;
	float3 N;
	bool valid;
	bool m_hud;
	bool m_flora;
	bool temporal_ok;
};

struct ReSTIRReservoir
{
	uint light_idx;
	float w_sum;
	float M;
	float p_hat;
	float3 sample_pos;
	uint packed_rad;
};

ReSTIRReservoir restir_empty()
{
	ReSTIRReservoir r;
	r.light_idx = 0xFFFFFFFFu;
	r.w_sum = 0.0f;
	r.M = 0.0f;
	r.p_hat = 0.0f;
	r.sample_pos = 0.0f;
	r.packed_rad = 0u;
	return r;
}

bool restir_update(inout ReSTIRReservoir r, uint light_idx, float3 sample_pos, uint packed_rad, float p_hat, float weight, inout uint rng)
{
	r.w_sum += weight;
	r.M += 1.0f;
	if (weight <= 0.0f)
		return false;
	rng = rt_pcg(rng + 131u);
	const float u = float(rng & 0xFFFFFFu) * (1.0f / 16777216.0f);
	if (u * r.w_sum <= weight)
	{
		r.light_idx = light_idx;
		r.p_hat = p_hat;
		r.sample_pos = sample_pos;
		r.packed_rad = packed_rad;
		return true;
	}
	return false;
}

// View-space G-buffer + Atmospherics PBR surface reconstruction
struct RestirSurf
{
	float3 pos;
	float3 N;
	float3 V;
	float depth;
	float3 albedo;
	float3 f0;
	float rough;
	float metal;
	bool m_terrain;
	bool m_flora;
	bool m_hud;
	bool valid;
};

float3 restir_world_pos(uint2 xy, float depth)
{
	const float2 uv = (float2(xy) + 0.5f) / float2(g_width, g_height);
	return g_cam_pos + (g_ray_tl + uv.x * g_ray_dx + uv.y * g_ray_dy) * depth;
}

float3 restir_view_to_world_dir(float3 nv)
{
	return normalize(nv.x * g_restir_v2w0.xyz + nv.y * g_restir_v2w1.xyz + nv.z * g_restir_v2w2.xyz);
}

bool restir_load_surface(uint2 xy, out RestirSurf rs)
{
	rs = (RestirSurf)0;
	const float4 gb = g_position[xy];
	const float depth = gb.z;
	if (!(depth > 0.01f) || depth > g_max_dist)
		return false;

	Texture2D<float4> albedo_tex = ResourceDescriptorHeap[g_albedo_srv];
	const float4 ag = albedo_tex[xy];
	float3 alb_srgb = ag.rgb;
	float gloss = saturate(ag.a);
	const float mtl = rt_unpack_mtl(gb.w);

	rs.pos = restir_world_pos(xy, depth);
	rs.N = restir_view_to_world_dir(rt_unpack_gbuf_normal(gb.xy));
	rs.V = normalize(g_cam_pos - rs.pos);
	rs.depth = depth;

	bool mv_hud = false;
	if (g_mv_srv != 0xFFFFFFFFu)
	{
		Texture2D<float4> mv_tex = ResourceDescriptorHeap[g_mv_srv];
		mv_hud = mv_tex[xy].z > 0.5f;
	}
	rs.m_terrain = abs(mtl - 1.333333f) <= 0.020f;
	rs.m_flora = (!rs.m_terrain) && (abs(mtl - 1.161290f) <= 0.020f);
	rs.m_hud = (!rs.m_terrain) && (!rs.m_flora) && (mv_hud || mtl > 1.180f);

	const float wet = saturate(g_wetness);
	const float3 luma_v = float3(0.3086f, 0.6094f, 0.0820f);
	const float blend = lerp(0.5f, 1.0f - dot(alb_srgb, luma_v), 0.25f);
	const float3 alb_boost = (blend <= 0.5f) ? (alb_srgb - (1.0f - 2.0f * blend) * alb_srgb * (1.0f - alb_srgb))
	                                         : (alb_srgb + (2.0f * blend - 1.0f) * (sqrt(max(alb_srgb, 0.0f)) - alb_srgb));
	if (rs.m_terrain)
	{
		float3 a = saturate(rt_srgb_to_linear(alb_boost));
		const float not_puddle = 1.0f - smoothstep(0.45f, 0.75f, gloss);
		const float3 a_wet = (1.0f - 0.0659f) * (1.0f - 0.4719f) * a / max(1.0f - 0.4719f * a, 1e-4f);
		rs.albedo = lerp(a, a_wet, wet * 0.57f * not_puddle);
		const float f0w = lerp(lerp(0.035f, 0.025f, wet), 0.020f, smoothstep(0.45f, 0.75f, gloss));
		rs.f0 = f0w.xxx;
		rs.rough = clamp(lerp(0.825f, 0.325f, rt_gloss_curve_split(gloss, 2.2f, 0.40f)), 0.30f, 1.0f);
		rs.metal = 0.0f;
	}
	else if (rs.m_flora)
	{
		float3 a = saturate(rt_srgb_to_linear(alb_boost));
		const float3 a_wet = (1.0f - 0.0659f) * (1.0f - 0.4719f) * a / max(1.0f - 0.4719f * a, 1e-4f);
		rs.albedo = lerp(a, a_wet, wet * 0.45f);
		rs.f0 = lerp(0.035f, 0.0275f, wet).xxx;
		rs.rough = clamp(lerp(0.75f, 0.36f, rt_gloss_curve_split(gloss * 0.5f, 2.2f, 0.40f)), 0.35f, 1.0f);
		rs.metal = 0.0f;
	}
	else if (rs.m_hud)
	{
		const float slot = round((mtl / 1.333333f) * 31.0f);
		const float metals = (slot >= 30.0f) ? 1.0f : 0.0f;
		const float stable_id = 1.20f + (slot - 28.0f) * 0.05f;
		const float g_hud = rt_gloss_curve_split(gloss, 2.2f, 0.55f);
		float mg = pow(max(saturate(gloss), 1e-6f), 0.3f) * stable_id * 0.5f;
		mg = saturate((mg - 0.55f) / 0.2f);
		rs.metal = max(mg, metals);
		rs.albedo = saturate(rt_srgb_to_linear(max(0.0f, lerp(alb_boost, alb_srgb, 0.75f * rs.metal))));
		const float f0_base = (slot <= 28.0f) ? 0.02f : ((slot <= 29.0f) ? 0.045f : 0.04f);
		const float3 spec_base = f0_base.xxx * lerp(0.95f, 1.1f, sqrt(gloss));
		rs.f0 = (rs.metal > 0.0f) ? saturate(lerp(spec_base, rt_apply_metal_f0(rt_srgb_to_linear(alb_boost)), rs.metal)) : saturate(spec_base);
		const float r_lo = (slot <= 28.0f) ? 0.90f : ((slot <= 29.0f) ? 0.65f : 0.58f);
		const float r_hi = (slot <= 28.0f) ? 0.55f : ((slot <= 29.0f) ? 0.20f : 0.24f);
		const float r_fl = (slot <= 28.0f) ? 0.50f : ((slot <= 29.0f) ? 0.20f : 0.17f);
		rs.rough = clamp(lerp(r_lo, r_hi, g_hud), r_fl, 1.0f);
	}
	else
	{
		const float g_pbr = rt_gloss_curve_split(gloss, 2.2f, 0.40f);
		float r_char, f0_base, metal_c;
		rt_char_params(g_pbr, mtl, 0.5f, r_char, f0_base, metal_c);
		const float t_mtl = (mtl - 0.086022f) / 1.032258f * 4.0f;
		const int seg = clamp(int(t_mtl), 0, 3);
		const float fr = t_mtl - float(seg);
		const float bl = saturate(abs(fr - 0.5f) * 2.0f);
		const int rA = seg;
		const int rB = (fr < 0.5f) ? max(0, seg - 1) : min(3, seg + 1);
		const float fl_tbl[4] = { 0.55f, 0.22f, 0.25f, 0.18f };
		const float r_fl = lerp(fl_tbl[rA], fl_tbl[rB], bl);

		const float mg_pow = pow(max(saturate(g_pbr), 1e-6f), 0.3f) * (1.200f + (t_mtl - 2.0f) * 0.0645f) * 0.4f;
		const float reg_gate = ((mtl / 1.333333f) * 31.0f >= 13.5f) ? 1.0f : 0.0f;
		const float m_gloss = saturate((mg_pow - 0.4f) / 0.2f) * reg_gate;
		rs.metal = max(metal_c, m_gloss);
		const float lum = dot(alb_srgb, luma_v);
		rs.metal *= lerp(1.0f, saturate((lum - 0.125f) / 0.2f), reg_gate);
		rs.albedo = saturate(rt_srgb_to_linear(max(0.0f, lerp(alb_boost, alb_srgb, 0.75f * rs.metal))));
		const float3 spec_base = f0_base.xxx * lerp(0.95f, 1.1f, sqrt(gloss));
		rs.f0 = (rs.metal > 0.0f) ? saturate(lerp(spec_base, rt_apply_metal_f0(rt_srgb_to_linear(alb_boost)), rs.metal)) : saturate(spec_base);
		rs.rough = clamp(r_char, max(r_fl, 0.004f), 1.0f);
	}

	// RTX: match patch_lmodel_shader override from s_rtx_mat when enabled
	if (g_mat_enabled != 0u && g_mat_screen_srv != 0xFFFFFFFFu && !rs.m_flora)
	{
		Texture2D<float4> mat_tex = ResourceDescriptorHeap[g_mat_screen_srv];
		const float4 m4 = mat_tex[xy];
		bool use_m = (m4.x > 0.0f);
		uint cls = 0u;
		bool is_hud_prim = false;
		if (g_prim_hits_srv != 0xFFFFFFFFu)
		{
			Texture2D<uint4> prim = ResourceDescriptorHeap[g_prim_hits_srv];
			const uint4 pr = prim[xy];
			cls = (pr.z >> 8u) & 255u;
			is_hud_prim = (pr.w & 0x40000000u) != 0u;
		}
		if (use_m)
		{
			if (!rs.m_hud || is_hud_prim)
				rs.rough = max(m4.x, 0.004f);
			rs.metal = m4.y;
			float df0 = -1.0f;
			if (cls == 1u || cls == 2u)
			{
				StructuredBuffer<RTMatClass> classes = ResourceDescriptorHeap[g_mat_classes_srv];
				df0 = classes[cls].f0;
			}
			const float3 mf = rt_metal_bright(rt_apply_metal_f0(rs.albedo), m4.z);
			rs.f0 = lerp(df0 >= 0.0f ? df0.xxx : rs.f0, mf, m4.y);
		}
	}

	rs.valid = true;
	return true;
}

uint2 restir_pack_surf(RestirSurf rs, bool temporal_ok)
{
	if (!rs.valid)
		return uint2(0u, 0u);
	const float2 oct = saturate(rt_oct_encode(rs.N) * 0.5f + 0.5f);
	const uint ox = uint(round(oct.x * 4095.0f)) & 0xFFFu;
	const uint oy = uint(round(oct.y * 4095.0f)) & 0xFFFu;
	const uint fl = (1u << 24u) | (rs.m_hud ? (1u << 25u) : 0u) | (rs.m_flora ? (1u << 26u) : 0u) | (temporal_ok ? (1u << 27u) : 0u);
	return uint2(asuint(rs.depth), ox | (oy << 12u) | fl);
}

RestirSurfHist restir_unpack_surf(uint2 p)
{
	RestirSurfHist h;
	h.depth = asfloat(p.x);
	h.valid = ((p.y & (1u << 24u)) != 0u) && isfinite(h.depth) && (h.depth > 0.01f);
	h.m_hud = (p.y & (1u << 25u)) != 0u;
	h.m_flora = (p.y & (1u << 26u)) != 0u;
	h.temporal_ok = (p.y & (1u << 27u)) != 0u;
	const float2 oct = float2(float(p.y & 0xFFFu), float((p.y >> 12u) & 0xFFFu)) * (2.0f / 4095.0f) - 1.0f;
	h.N = normalize(rt_oct_decode(oct));
	return h;
}

bool restir_surf_compatible(RestirSurf rs, RestirSurfHist hs, float expected_depth)
{
	if (!hs.valid || hs.m_hud != rs.m_hud || hs.m_flora != rs.m_flora)
		return false;
	const float z_tol = max(0.08f, expected_depth * 0.05f);
	if (abs(hs.depth - expected_depth) > z_tol)
		return false;
	return dot(rs.N, hs.N) >= 0.90f;
}

float restir_rough_pow(float rough, float l_spec, bool is_hud)
{
	const float rp = is_hud ? lerp(1.0f, 0.5f / max(0.001f, 1.0f - l_spec), 0.20f)
	                        : (0.5f / max(0.001f, 1.0f - l_spec));
	return clamp(pow(max(0.001f, rough), rp), is_hud ? 0.17f : 0.02f, 1.0f);
}

// Fast scalar target weight p_hat for RIS and ReSTIR reuse (supports neighbor/prev position+normal override for MIS)
float restir_eval_p_hat_ex(RestirSurf rs, float3 surf_pos, float3 surf_N, GILight L, float3 sample_pos, uint packed_rad, float3 light_lin)
{
	float3 Ldir;
	float att = 0.0f;
	if ((L.flags & kLightFlagArea) != 0u)
	{
		const float3 d = sample_pos - surf_pos;
		const float dist2 = max(dot(d, d), 0.04f);
		Ldir = d * rsqrt(dist2);
		const float r2 = dist2 * L.range_rsq;
		float w = saturate(1.0f - r2 * r2);
		w *= w;
		light_lin = rt_unpack_rgbe(packed_rad) * (w / dist2);
	}
	else
	{
		float dl;
		att = rt_local_light_att(L, surf_pos, Ldir, dl);
		if (att <= 1e-6f)
			return 0.0f;
		light_lin = rt_srgb_to_linear(L.color) * (att * 1.1f);
	}
	const float3 N = rs.m_flora ? normalize(lerp(surf_N, Ldir, 0.5f)) : surf_N;
	const float nl = saturate(dot(N, Ldir));
	if (nl <= 0.0f && !rs.m_flora)
		return 0.0f;
	const float3 kd = rs.albedo * (1.0f - saturate(rs.metal) * (1.0f - (1.0f - rs.albedo) * 0.05f));
	float spec_est = 0.0f;
	if (nl > 0.0f)
	{
		const float3 H = normalize(rs.V + Ldir);
		const float nh = saturate(dot(N, H));
		const float a = max(rs.rough * rs.rough, 0.02f);
		const float a2 = a * a;
		const float dn = nh * nh * (a2 - 1.0f) + 1.0f;
		spec_est = min(a2 / max(3.14159f * dn * dn * 4.0f, 1e-4f), 4.0f) * max(rs.f0.r, max(rs.f0.g, rs.f0.b));
	}
	const float3 brdf_est = kd * nl + spec_est * nl + (rs.m_flora ? rs.albedo * 0.25f : 0.0f);
	const float p = dot(light_lin * brdf_est, float3(0.2126f, 0.7152f, 0.0722f));
	return (isfinite(p) && p > 0.0f) ? p : 0.0f;
}

float restir_eval_p_hat(RestirSurf rs, GILight L, float3 sample_pos, uint packed_rad, float3 light_lin)
{
	return restir_eval_p_hat_ex(rs, rs.pos, rs.N, L, sample_pos, packed_rad, light_lin);
}

// Exact Atmospherics Lit_BRDF split into diffuse & specular (matches accum_base.ps + lmodel.h)
void restir_lit_brdf_split(RestirSurf rs, GILight L, float3 sample_pos, uint packed_rad,
                           out float3 out_diff, out float3 out_spec)
{
	out_diff = 0.0f;
	out_spec = 0.0f;
	float3 Ldir;
	float3 light_lin;
	if ((L.flags & kLightFlagArea) != 0u)
	{
		const float3 d = sample_pos - rs.pos;
		const float dist2 = max(dot(d, d), 0.04f);
		Ldir = d * rsqrt(dist2);
		const float r2 = dist2 * L.range_rsq;
		float w = saturate(1.0f - r2 * r2);
		w *= w;
		light_lin = rt_unpack_rgbe(packed_rad) * (w / dist2);
	}
	else
	{
		float dl;
		const float att = rt_local_light_att(L, rs.pos, Ldir, dl);
		if (att <= 1e-6f)
			return;
		light_lin = rt_srgb_to_linear(L.color) * (att * 1.1f); // PLIGHT_BOOST = 1.1
	}

	const float3 N = rs.m_flora ? normalize(lerp(rs.N, Ldir, 0.5f)) : rs.N;
	const float rough = max(restir_rough_pow(rs.rough, asfloat(L.pad), rs.m_hud), 0.004f);
	const float3 V = rs.V;
	const float3 H = normalize(V + Ldir);
	const float nDotL = saturate(dot(N, Ldir));
	const float nDotH = saturate(dot(N, H));
	const float nDotV = max(1e-5f, saturate(abs(dot(N, V))));
	const float vDotH = saturate(dot(V, H));
	const float lDotV = dot(Ldir, V);

	// Diffuse (Heitz-Dupuy Burley approximation)
	const float a = rough * rough;
	const float x_diff = sqrt(max(0.0f, 2.0f * lDotV + 2.0f)) / max(nDotL + nDotV, 1e-5f);
	const float brdf_rough = (0.45f * lDotV * (lDotV + 0.155f) + 0.5f) * (0.45f * x_diff + 0.25f);
	const float diff_sc = (1.0f / RT_PI) * (1.0f + a * (brdf_rough - 1.0f));
	const float ms_factor = 1.0f + 0.05f * dot(rs.albedo, float3(0.3086f, 0.6094f, 0.0820f));

	const float max_f0 = max(rs.f0.r, max(rs.f0.g, rs.f0.b));
	const float f90 = saturate(max_f0 * 50.0f) * saturate(1.0f - rough);
	const float tL = 1.0f - nDotL; const float tV = 1.0f - nDotV;
	const float3 F_in = lerp(rs.f0, f90.xxx, tL * tL * tL * tL * tL);
	const float3 F_out = lerp(rs.f0, f90.xxx, tV * tV * tV * tV * tV);
	const float3 trans = max(0.0f, 1.0f - F_in) * max(0.0f, 1.0f - F_out);

	float3 diff = (diff_sc * RT_PI) * ms_factor * rs.albedo * trans;
	diff *= 1.0f - saturate(rs.metal) * (1.0f - (1.0f - rs.albedo) * 0.05f);
	diff *= nDotL;
	if (rs.m_flora)
	{
		const float s_sss = saturate(dot(V, -(Ldir + N))) * g_restir_pbr.z;
		const float3 sss_tint = lerp(1.0f.xxx, g_sun_color_lin, g_restir_pbr.w);
		diff += rs.albedo * (s_sss * sss_tint);
	}
	out_diff = diff * light_lin;

	// Specular (Lit_GGX with Smith correlated + horizon fade + msC + ssfx_lightsetup_1)
	if (nDotL > 0.0f)
	{
		const float a2 = a * a;
		const float denom_d = (nDotH * a2 - nDotH) * nDotH + 1.0f;
		const float D = a2 / max(RT_PI * denom_d * denom_d, 1e-6f);
		const float lam_v = (-1.0f + sqrt(a2 * (1.0f - nDotV * nDotV) / max(nDotV * nDotV, 1e-6f) + 1.0f)) * 0.5f;
		const float lam_l = (-1.0f + sqrt(a2 * (1.0f - nDotL * nDotL) / max(nDotL * nDotL, 1e-6f) + 1.0f)) * 0.5f;
		const float G = 1.0f / (1.0f + lam_v + lam_l);
		const float f90_kill = rs.m_flora ? pow(max(saturate(1.0f - rough), 1e-6f), 0.6f) : 1.0f;
		const float3 f90_s = lerp(rs.f0 / max(max_f0, 1e-4f), 1.0f.xxx, 0.75f) * f90_kill;
		const float tvH = 1.0f - vDotH;
		const float3 F_s = lerp(rs.f0, f90_s, tvH * tvH * tvH * tvH * tvH);
		float3 spec = (D * G * F_s) / max(1e-5f, 4.0f * nDotV * nDotL);

		const float g_h = saturate(min(nDotV, nDotL));
		spec *= lerp(0.6f, 1.0f, smoothstep(0.15f, 0.5f, g_h));

		// GGXEnvironmentBRDFScaleBias for msC
		const float nv_c = min(nDotV, 0.998f);
		const float rg_c = clamp(rough, 0.02f, 0.99f);
		const float nsqr = nv_c * nv_c;
		const float rsqr = rg_c * rg_c;
		const float sc_e = 0.025003f + 1.127573f * rg_c + 3.732941f * nv_c + 2.151906f * rsqr - 7.960743f * rg_c * nv_c - 3.591043f * nsqr
		                 - 3.966663f * rsqr * rg_c + 0.316966f * rsqr * nv_c + 10.964924f * rg_c * nsqr - 0.303459f * nsqr * nv_c
		                 + 1.604906f * rsqr * rsqr + 1.567608f * rsqr * rg_c * nv_c - 3.024201f * rsqr * nsqr - 3.451060f * rg_c * nsqr * nv_c + 1.071976f * nsqr * nsqr;
		const float bi_e = 0.972697f - 1.636494f * rg_c - 3.712419f * nv_c - 0.578980f * rsqr + 7.492956f * rg_c * nv_c + 4.290302f * nsqr
		                 + 2.167517f * rsqr * rg_c - 3.279970f * rsqr * nv_c - 7.938292f * rg_c * nsqr - 1.415350f * nsqr * nv_c
		                 - 0.884144f * rsqr * rsqr - 0.435793f * rsqr * rg_c * nv_c + 2.992383f * rsqr * nsqr + 2.106554f * rg_c * nsqr * nv_c - 0.118381f * nsqr * nsqr;
		const float msE = saturate(sc_e) + saturate(bi_e);
		const float3 msC = min(1.0f + rs.f0 * ((1.0f - msE) / max(msE, 0.05f)), 3.0f);
		spec *= msC;

		float ls_x = g_restir_pbr.x;
		float ls_y = saturate(g_restir_pbr.y);
		if (abs(ls_x) + abs(ls_y) < 1e-5f) { ls_x = 1.0f; ls_y = 1.0f; }
		const float3 lnorm = light_lin / max(1e-3f, max(light_lin.r, max(light_lin.g, light_lin.b)));
		const float lnorm_lum = max(1e-3f, dot(lnorm, float3(0.3086f, 0.6094f, 0.0820f)));
		spec *= max(ls_x, 0.0f) * lerp(1.0f.xxx, lnorm / lnorm_lum, ls_y);
		out_spec = spec * (nDotL * light_lin);
	}
}

float restir_trace_vis(RestirSurf rs, GILight L, float3 sample_pos, uint seed)
{
	if ((L.flags & kLightFlagShadow) == 0u)
		return 1.0f;
	const float3 origin = rs.m_hud ? g_cam_pos : (rs.pos + rs.N * clamp(0.02f + rs.depth * 0.002f, 0.02f, 0.08f));
	float3 target = sample_pos;
	if (!rs.m_hud)
	{
		// Keep disc/area samples on the receiver's front half-plane so wall-mounted lamps don't march behind walls
		const float3 to_c = L.pos - origin;
		const float dc = dot(to_c, rs.N);
		if (dc > 0.0f)
		{
			const float min_dn = min(dc * 0.5f, 0.02f);
			const float dn = dot(target - origin, rs.N);
			if (dn < min_dn)
				target += rs.N * (min_dn - dn);
		}
	}
	const float3 to_s = target - origin;
	const float dist = length(to_s);
	// Cap exclude proportionally at short wall distances so thin walls (0.15-0.25m) next to wall lamps still block light
	const float excl = L.player != 0u ? max(L.exclude, 0.05f) : min(max(L.exclude, 0.05f), max(dist * 0.45f, 0.06f));
	const float tmax = dist - excl;
	if (tmax <= 0.02f)
		return 1.0f;

	RayDesc ray;
	ray.Origin = origin;
	ray.Direction = to_s / dist;
	ray.TMin = rs.m_hud ? 0.05f : 0.01f;
	ray.TMax = tmax;

	RayQuery<RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> q;
	q.TraceRayInline(g_scene, RAY_FLAG_NONE, rs.m_hud ? (g_mask & ~0x10u) : g_mask, ray);
	uint passes = 0u;
	while (q.Proceed())
		if (rt_shadow_blocks(q.CandidateInstanceID(), q.CandidateGeometryIndex(), q.CandidatePrimitiveIndex(), q.CandidateTriangleBarycentrics(), seed, passes, rs.m_flora))
			q.CommitNonOpaqueTriangleHit();
	return (q.CommittedStatus() == COMMITTED_TRIANGLE_HIT) ? 0.0f : 1.0f;
}

float3 restir_disc_sample(float3 center, float3 origin, float radius, inout uint rng)
{
	if (radius <= 0.001f)
		return center;
	const float3 to_c = center - origin;
	const float dist = max(length(to_c), 0.1f);
	const float r = min(radius, dist * 0.35f);
	const float3 dir = to_c / dist;
	const float3 up = (abs(dir.y) < 0.99f) ? float3(0.0f, 1.0f, 0.0f) : float3(1.0f, 0.0f, 0.0f);
	const float3 t1 = normalize(cross(up, dir));
	const float3 t2 = cross(dir, t1);
	rng = rt_pcg(rng + 19u);
	const float u1 = float(rng & 0xFFFFFFu) * (1.0f / 16777216.0f);
	rng = rt_pcg(rng + 43u);
	const float u2 = float(rng & 0xFFFFFFu) * (1.0f / 16777216.0f);
	const float rad = r * sqrt(u1);
	const float ang = 2.0f * RT_PI * u2;
	float s, c;
	sincos(ang, s, c);
	return center + (t1 * c + t2 * s) * rad;
}
