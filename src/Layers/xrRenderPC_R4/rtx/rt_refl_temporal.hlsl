// RTX reflections temporal accumulation (cs_6_6): reprojects previous linear HDR history with 3x3 variance clamp.
// Skips blending when effective roughness <= 0.04 so mirror surfaces have zero motion ghosting.

#include "rt_common.hlsli"

Texture2D<float4> g_position : register(t1);
RWTexture2D<float4> g_out : register(u0);

cbuffer Constants : register(b0)
{
	row_major float4x4 g_prev_view_proj; // world -> prev clip (X-Ray row vectors: p * M)
	float3 g_cam_pos;
	float g_max_dist;
	uint g_width;   // dispatch width (full or half)
	uint g_height;
	uint g_reset;
	uint g_has_mv;
	float3 g_ray_tl;
	uint g_raw_srv;
	float3 g_ray_dx;
	uint g_prev_hist_srv;
	float3 g_ray_dy;
	uint g_mv_srv;
	uint g_albedo_srv;
	uint g_full_w;
	uint g_full_h;
	uint g_scale;
	float g_world_smooth;
	float g_wpn_smooth;
	uint2 g_pad;
};

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= g_width || id.y >= g_height)
		return;

	Texture2D<float4> raw_tex = ResourceDescriptorHeap[g_raw_srv];
	const float4 cur = raw_tex[id.xy];
	if (cur.a <= 0.0f)
	{
		g_out[id.xy] = cur;
		return;
	}

	const uint2 full_xy = min(id.xy * g_scale, uint2(g_full_w - 1u, g_full_h - 1u));
	const float4 gb = g_position[full_xy];
	const float depth = gb.z;
	if (!(depth > 0.01f) || depth > g_max_dist)
	{
		g_out[id.xy] = float4(cur.rgb, 1.0f);
		return;
	}

	const float2 uv = (float2(full_xy) + 0.5f) / float2(g_full_w, g_full_h);
	float2 prev_uv = float2(-1.0f, -1.0f);
	bool mv_hud = false;
	if (g_has_mv != 0u)
	{
		Texture2D<float4> mv_tex = ResourceDescriptorHeap[g_mv_srv];
		const float3 mv = mv_tex[full_xy].xyz;
		mv_hud = (mv.z > 0.5f);
		prev_uv = uv - mv.xy;
	}
	else
	{
		const float3 world = g_cam_pos + (g_ray_tl + uv.x * g_ray_dx + uv.y * g_ray_dy) * depth;
		const float4 prev_clip = mul(float4(world, 1.0f), g_prev_view_proj);
		if (prev_clip.w > 0.001f)
		{
			const float2 ndc = prev_clip.xy / prev_clip.w;
			prev_uv = ndc * float2(0.5f, -0.5f) + 0.5f;
		}
	}

	Texture2D<float4> albedo_tex = ResourceDescriptorHeap[g_albedo_srv];
	const float rough = rt_eval_refl_surf(saturate(albedo_tex[full_xy].a), gb.w, mv_hud, g_world_smooth, g_wpn_smooth).rough;
	if (rough <= 0.04f)
	{
		g_out[id.xy] = float4(cur.rgb, 1.0f);
		return;
	}

	// Reinhard-compressed variance clamp prevents bright sky/fire HDR outliers from breaking temporal history
	const int2 dim = int2(g_width, g_height);
	float3 m1 = 0.0f;
	float3 m2 = 0.0f;
	float w_sum = 0.0f;
	[unroll] for (int dy = -2; dy <= 2; ++dy)
	{
		[unroll] for (int dx = -2; dx <= 2; ++dx)
		{
			const int2 p = clamp(int2(id.xy) + int2(dx, dy), int2(0, 0), dim - 1);
			const float4 s = raw_tex[p];
			if (s.a > 0.0f)
			{
				const float w = (dx == 0 && dy == 0) ? 2.0f : ((abs(dx) <= 1 && abs(dy) <= 1) ? 1.0f : 0.5f);
				const float3 sc = s.rgb / (1.0f + s.rgb);
				m1 += sc * w;
				m2 += (sc * sc) * w;
				w_sum += w;
			}
		}
	}
	const float3 cur_c = cur.rgb / (1.0f + cur.rgb);
	const float3 mu = (w_sum > 0.0f) ? (m1 / w_sum) : cur_c;
	const float3 sigma = sqrt(max(0.0f, (w_sum > 0.0f ? m2 / w_sum : cur_c * cur_c) - mu * mu));
	const float gamma = lerp(1.5f, 3.25f, saturate(rough * 1.5f));
	const float3 c_min = max(0.0f, mu - sigma * gamma);
	const float3 c_max = clamp(mu + sigma * gamma, c_min, 0.995f);
	const float3 stab_c = clamp(cur_c, c_min, mu + sigma * 2.5f);
	const float3 cur_stab = stab_c / max(1.0f - stab_c, 1e-4f);

	if (g_reset != 0u || any(prev_uv < 0.0f) || any(prev_uv > 1.0f))
	{
		g_out[id.xy] = float4(cur_stab, 1.0f);
		return;
	}

	Texture2D<float4> prev_tex = ResourceDescriptorHeap[g_prev_hist_srv];
	const float2 pf = prev_uv * float2(g_width, g_height) - 0.5f;
	const int2 p0 = int2(floor(pf));
	const float2 bf = frac(pf);
	const float bw[4] = {
		(1.0f - bf.x) * (1.0f - bf.y), bf.x * (1.0f - bf.y),
		(1.0f - bf.x) * bf.y,          bf.x * bf.y
	};
	float3 prev_col = 0.0f;
	float prev_len = 0.0f;
	float prev_w = 0.0f;
	[unroll] for (int oy = 0; oy < 2; ++oy)
	{
		[unroll] for (int ox = 0; ox < 2; ++ox)
		{
			const int2 p = clamp(p0 + int2(ox, oy), int2(0, 0), dim - 1);
			const float4 ps = prev_tex[p];
			if (ps.a > 0.0f)
			{
				const float w = bw[oy * 2 + ox];
				prev_col += ps.rgb * w;
				prev_len += ps.a * w;
				prev_w += w;
			}
		}
	}
	if (prev_w <= 1e-4f)
	{
		g_out[id.xy] = float4(cur_stab, 1.0f);
		return;
	}

	prev_col /= prev_w;
	prev_len /= prev_w;
	const float3 prev_c = clamp(prev_col / (1.0f + prev_col), c_min, c_max);
	const float3 prev_clamped = prev_c / max(1.0f - prev_c, 1e-4f);
	const float max_hist = mv_hud
		? lerp(4.0f, 12.0f, smoothstep(0.04f, 0.40f, rough))
		: lerp(6.0f, 24.0f, smoothstep(0.04f, 0.40f, rough));
	const float hlen = min(prev_len + 1.0f, max_hist);
	const float alpha = 1.0f / hlen;
	g_out[id.xy] = float4(lerp(prev_clamped, cur_stab, alpha), hlen);
}
