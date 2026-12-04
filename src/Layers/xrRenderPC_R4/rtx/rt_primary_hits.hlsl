// RTX: the camera ray of every G-buffer pixel traced once per frame (cs_6_6, render resolution). The sun shadows, the
// RTAO and the per-pixel GI each traced this same ray (grass excluded, alpha tested, up to the G-buffer depth) for the true
// surface under GAMMA's parallax-shifted G-buffer; they now read it here (rt_primary_hit in rt_common.hlsli) and apply
// their own depth tolerance to the stored distance. Output uint4: x hit distance (float bits), y geometric normal
// (octahedral, 2x16 unorm), z flags (1 hit, 2 normal valid, 4 two-sided, 16 HUD material only; 8..15 material class),
// w RTX: metalness by recipe from the base texture and its authored gloss (bit 8 valid, 0..7 metal * 255);
// RTX: bits 16..26 the texture's F8-editor row + 1, bit 30 that row sets a roughness, bit 31 the editor's selection;
// RTX: bits 9..15 the texture's own gloss (7 bits), bit 27 it is valid (roughness levels, the editor's histogram).
// The gloss is the texture's, before rain darkens/wets the G-buffer: rain must not turn wet paint into metal.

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
	uint g_hud_mask;                    // 28 RTX: kMaskHud when this frame's TLAS has the HUD models
	float g_hud_scale;                  // 29 HUD clip scale against the world projection (as rt_sun_shadow)
	uint g_report_uav;                  // 30 0xFFFFFFFF, or the 1x1 target of rt_mat_mark: the surface under the crosshair
	uint g_sel_tex;                     // 31 RTX: the F8 editor's selected base texture (w bit 31), 0xFFFFFFFF none
	uint g_pick_xy;                     // 32 RTX: the pixel g_report_uav reports (x | y << 16; 0xFFFFFFFF: the screen centre)
};

float3 ph_dir(float2 px)
{
	const float2 ndc = px / float2(g_width, g_height) * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f);
	const float4 far_point = mul(float4(ndc, 1.0f, 1.0f), g_inv_view_proj);
	return normalize(far_point.xyz / far_point.w - g_cam_pos);
}

// RTX: the recipe metalness at a committed hit; texture mips by the pixel footprint
uint ph_metal(uint inst, uint geom, uint prim, float2 bary, float3x4 o2w, float3 dir, float t, float pixel_angle, out uint tex, bool hud = false)
{
	tex = 0xFFFFFFFFu;
	HitSurface hs;
	if (!rt_hit_surface(inst, geom, prim, bary, o2w, dir, hs, max(t * pixel_angle, 1e-5f)))
		return 0u;
	tex = hs.tex;
	const float m = rt_metal_mask(hs.flags, hs.tex, hs.gloss, hs.albedo_srgb, hud);
	uint w = m < 0.0f ? 0u : (0x100u | uint(m * 255.0f + 0.5f));
	if (hs.gloss >= 0.0f) w |= (uint(saturate(hs.gloss) * 127.0f + 0.5f) << 9u) | (1u << 27u);
	return w;
}

// RTX: the texture's editor row and the selection bits of w
uint ph_tex_bits(uint tex)
{
	uint w = 0u;
	const uint row = rt_tex_tweak_row(tex);
	if (row != 0u) {
		w |= min(row, 2047u) << 16u;
		if ((rt_tex_tweak(row).flags & 4u) != 0u) w |= 1u << 30u;
	}
	if (tex != 0xFFFFFFFFu && tex == g_sel_tex) w |= 1u << 31u;
	return w;
}

void ph_report(uint2 xy, uint tex, uint geom_flags, uint metal, uint kind)
{
	const uint2 at = g_pick_xy == 0xFFFFFFFFu ? uint2(g_width / 2u, g_height / 2u) : uint2(g_pick_xy & 0xFFFFu, g_pick_xy >> 16u);
	if (g_report_uav == 0xFFFFFFFFu || xy.x != at.x || xy.y != at.y)
		return;
	RWTexture2D<uint4> rep = ResourceDescriptorHeap[g_report_uav];
	rep[uint2(0, 0)] = uint4(tex, geom_flags, metal, kind); // kind: 0 nothing, 1 world, 2 HUD
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= g_width || id.y >= g_height)
		return;
	RWTexture2D<uint4> out_tex = ResourceDescriptorHeap[g_out_uav];
	const float4 gb = g_position[id.xy];
	const float depth = gb.z;
	if (!(depth > 0.01f) || depth > g_max_dist)
	{
		out_tex[id.xy] = 0u;
		ph_report(id.xy, 0xFFFFFFFFu, 0u, 0u, 0u);
		return;
	}
	const float3 dir = ph_dir(float2(id.xy) + 0.5f);
	const float pixel_angle = length(ph_dir(float2(id.xy) + float2(1.5f, 0.5f)) - dir);
	const float cos_view = max(dot(dir, g_cam_dir), 1e-4f);

	// RTX: hands and weapon. Their depth is in the HUD projection; the pixel's point on the HUD model is found as the
	// sun shadows find it (NDC * scale is the same view ray in the world projection), against kMaskHud only. Only the
	// material is written (class bits, bit 16, w); bits 0..2 and x/y stay what the eye ray gives, as before.
	const float mtl_rx = rt_unpack_mtl(gb.w);
	const bool is_hud = abs(mtl_rx - 1.333333f) > 0.020f && abs(mtl_rx - 1.161290f) > 0.020f && mtl_rx > 1.180f;
	uint4 o = 0u;
	uint hud_tex = 0xFFFFFFFFu, hud_gflags = 0u, hud_kind = 0u;
	if (is_hud)
	{
		if (g_hud_mask != 0u && g_hud_scale > 0.0f && (g_mat_metal & 2u) != 0u)
		{
			const float2 ndc = (float2(id.xy) + 0.5f) / float2(g_width, g_height) * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f);
			const float4 fh = mul(float4(ndc * g_hud_scale, 1.0f, 1.0f), g_inv_view_proj);
			const float3 dir_h = normalize(fh.xyz / fh.w - g_cam_pos);
			RayDesc hr;
			hr.Origin = g_cam_pos;
			hr.Direction = dir_h;
			hr.TMin = 0.01f;
			hr.TMax = depth / max(dot(dir_h, g_cam_dir), 1e-4f) * 1.25f + 0.05f;
			RayQuery<RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> hq;
			hq.TraceRayInline(g_scene, RAY_FLAG_NONE, g_hud_mask, hr);
			while (hq.Proceed())
				if (rt_alpha_pass(hq.CandidateInstanceID(), hq.CandidateGeometryIndex(), hq.CandidatePrimitiveIndex(), hq.CandidateTriangleBarycentrics()))
					hq.CommitNonOpaqueTriangleHit();
			GeomInfo hg;
			if (hq.CommittedStatus() == COMMITTED_TRIANGLE_HIT && rt_lookup_geom(hq.CommittedInstanceID(), hq.CommittedGeometryIndex(), hg))
			{
				o.z = 16u | (((hg.flags >> 16u) & 255u) << 8u);
				o.w = ph_metal(hq.CommittedInstanceID(), hq.CommittedGeometryIndex(), hq.CommittedPrimitiveIndex(), hq.CommittedTriangleBarycentrics(),
				               hq.CommittedObjectToWorld3x4(), dir_h, hq.CommittedRayT(), pixel_angle / g_hud_scale, hud_tex, true);
				if (hud_tex == 0xFFFFFFFFu) hud_tex = hg.tex;
				o.w |= ph_tex_bits(hud_tex);
				hud_gflags = hg.flags; hud_kind = 2u;
			}
		}
	}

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
		out_tex[id.xy] = o; // HUD pixels keep their HUD material
		ph_report(id.xy, hud_tex, hud_gflags, o.w, hud_kind);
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
	GeomInfo gi;
	uint metal = 0u, tex = 0xFFFFFFFFu, gflags = 0u;
	if (is_hud)
	{
		// the eye ray result as before (bits 0..2, x, y), the material is the HUD model's
		const float2 eh = saturate(rt_oct_encode(ng) * 0.5f + 0.5f);
		out_tex[id.xy] = uint4(asuint(p.CommittedRayT()), uint(eh.x * 65535.0f + 0.5f) | (uint(eh.y * 65535.0f + 0.5f) << 16), (flags & 7u) | o.z, o.w);
		ph_report(id.xy, hud_tex, hud_gflags, o.w, hud_kind);
		return;
	}
	if (rt_lookup_geom(p.CommittedInstanceID(), p.CommittedGeometryIndex(), gi)) {
		flags |= ((gi.flags >> 16u) & 255u) << 8u;
		gflags = gi.flags; tex = gi.tex;
		const uint2 at = g_pick_xy == 0xFFFFFFFFu ? uint2(g_width / 2u, g_height / 2u) : uint2(g_pick_xy & 0xFFFFu, g_pick_xy >> 16u);
		const bool want = g_report_uav != 0xFFFFFFFFu && id.x == at.x && id.y == at.y;
		const bool tweaked = rt_tex_tweak_row(gi.tex) != 0u;
		if (((rt_metal_recipe(gi.flags) != 0u || tweaked || gi.tex == g_sel_tex) && g_mat_enabled != 0u) || want)
			metal = ph_metal(p.CommittedInstanceID(), p.CommittedGeometryIndex(), p.CommittedPrimitiveIndex(), p.CommittedTriangleBarycentrics(),
			                 p.CommittedObjectToWorld3x4(), dir, p.CommittedRayT(), pixel_angle, tex);
		if (tex == 0xFFFFFFFFu) tex = gi.tex;
		metal |= ph_tex_bits(tex);
	}
	const float2 e = saturate(rt_oct_encode(ng) * 0.5f + 0.5f);
	const uint packed = uint(e.x * 65535.0f + 0.5f) | (uint(e.y * 65535.0f + 0.5f) << 16);
	out_tex[id.xy] = uint4(asuint(p.CommittedRayT()), packed, flags, metal);
	ph_report(id.xy, tex, gflags, metal, 1u);
}
