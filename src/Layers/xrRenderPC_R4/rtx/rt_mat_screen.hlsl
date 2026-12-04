// RTX: no extra rays. Half-resolution luminance, then the shared material model.
#include "rt_common.hlsli"
Texture2D<float4> g_position : register(t1);
cbuffer Constants : register(b0)
{
	float4 g_unused[5];
	uint g_width, g_height, g_mode, g_color_srv;
	uint g_luma_srv, g_out_uav, g_debug_uav, g_hist_uav; // g_hist_uav: 16 bins of the selected texture's gloss, or ~0
};
float luma(float3 c) { return dot(c, float3(.2126f, .7152f, .0722f)); }
[numthreads(8,8,1)]
void main(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= g_width || id.y >= g_height) return;
	Texture2D<float4> color = ResourceDescriptorHeap[g_color_srv];
	if (g_mode == 0u) {
		if (g_hist_uav != 0xFFFFFFFFu && id.y == 0u && id.x < 16u) { RWTexture2D<uint> hist = ResourceDescriptorHeap[g_hist_uav]; hist[uint2(id.x, 0)] = 0u; }
		uint cw, ch; color.GetDimensions(cw,ch);
		const uint2 p = id.xy * 2u;
		RWTexture2D<float> low = ResourceDescriptorHeap[g_out_uav];
		low[id.xy] = .25f * (luma(color[min(p,uint2(cw-1,ch-1))].rgb) + luma(color[min(p+uint2(1,0),uint2(cw-1,ch-1))].rgb)
			+ luma(color[min(p+uint2(0,1),uint2(cw-1,ch-1))].rgb) + luma(color[min(p+1u,uint2(cw-1,ch-1))].rgb));
		return;
	}
	const float4 gb = g_position[id.xy];
	const float4 alb = color[id.xy];
	const RTReflSurf base = rt_eval_refl_surf(alb.a, gb.w, false, 0, 0);
	uint cls = base.skip ? 11u : 0u;
	float metal = -1.0f; // RTX: recipe metalness from the shared primary hit (texture gloss, not the wet G-buffer)
	uint tweak_row = 0u, prim_w = 0u; // RTX: the texture's F8-editor row, the primary w bits
	if (g_prim_hits_srv != 0xFFFFFFFFu && gb.z > .01f && !base.skip) {
		Texture2D<uint4> primary = ResourceDescriptorHeap[g_prim_hits_srv];
		const uint4 hit = primary[id.xy];
		prim_w = hit.w;
		tweak_row = (hit.w >> 16u) & 2047u;
		// Shared primary rays already reject misses; HUD pixels carry their HUD model's class (bit 16)
		if (base.is_hud ? (hit.z & 16u) != 0u : (hit.z & 1u) != 0u) cls = (hit.z >> 8u) & 255u;
		if ((hit.w & 0x100u) != 0u && cls > 0u && cls < 11u) metal = float(hit.w & 255u) * (1.0f / 255.0f);
	}
	Texture2D<float> low = ResourceDescriptorHeap[g_luma_srv];
	const float2 uv = (float2(id.xy)+.5f)/float2(g_width,g_height);
	const float2 step = 4.0f/float2(g_width,g_height);
	float blur = .25f * (low.SampleLevel(g_smp_linear,saturate(uv+step),0) + low.SampleLevel(g_smp_linear,saturate(uv-step),0)
		+ low.SampleLevel(g_smp_linear,saturate(uv+float2(step.x,-step.y)),0) + low.SampleLevel(g_smp_linear,saturate(uv+float2(-step.x,step.y)),0));
	float detail = (luma(alb.rgb)-blur) * saturate(20.0f/max(gb.z,1.0f));
	RTMaterial m = (RTMaterial)0; m.rough = base.rough;
	// The legacy hit model supplies artist metalness; screen roughness preserves the existing reflection guide.
	HitSurface hs = (HitSurface)0; hs.albedo_srgb = alb.rgb; hs.albedo = rt_srgb_to_linear(alb.rgb); hs.gloss = alb.a;
	hs.xmtl = rt_unpack_mtl(gb.w); hs.flags = abs(hs.xmtl-1.333333f)<.02f ? kGeomTerrain : 0u;
	m = rt_hit_material_032(hs); m.rough = base.rough;
	m = rt_material(cls,m,detail,hs.albedo);
	// RTX: roughness balance/contrast; on the HUD only the texture's own (the weapon sliders stay on top later)
	const bool hud_rough = base.is_hud && (prim_w & (1u << 30u)) != 0u;
	// RTX: the texture's own gloss from the primary hit (dry, as the RT hits see it); -1 without one
	const float tex_gloss = (prim_w & (1u << 27u)) != 0u ? float((prim_w >> 9u) & 127u) * (1.0f / 127.0f) : -1.0f;
	if (base.is_hud) {
		if (hud_rough) m.rough = rt_rough_adjust(rt_eval_refl_surf(alb.a, gb.w, true, 0, 0).rough, cls, tweak_row, tex_gloss, false);
	}
	else if (cls > 0u && cls < 11u && hs.flags == 0u)
		m.rough = rt_rough_adjust(m.rough, cls, tweak_row, tex_gloss);
	// RTX: the editor's histogram of the selected texture's gloss over its visible pixels
	if (g_hist_uav != 0xFFFFFFFFu && (prim_w >> 31u) != 0u && tex_gloss >= 0.0f) {
		RWTexture2D<uint> hist = ResourceDescriptorHeap[g_hist_uav];
		InterlockedAdd(hist[uint2(min(uint(tex_gloss * 16.0f), 15u), 0)], 1u);
	}
	// RTX: the texture's metal brightness (F0 floor) goes to the raster in the third channel
	const float bright = tweak_row != 0u ? saturate(rt_tex_tweak(tweak_row).m_bright) : 0.0f;
	m = rt_apply_metal(m,cls,metal,hs.albedo,bright);
	RWTexture2D<float4> output = ResourceDescriptorHeap[g_out_uav];
	// RTX: HUD pixels carry a recipe metalness, and a roughness only when the editor set one
	const bool valid = cls > 0u && cls < 11u && !base.skip && (!base.is_hud || metal >= 0.0f || hud_rough);
	output[id.xy] = valid ? float4(max(m.rough, 1.0f / 255.0f),m.metal,bright,0.0f) : 0.0f;
	if (g_debug_uav != 0xFFFFFFFFu) {
		RWTexture2D<float4> dbg = ResourceDescriptorHeap[g_debug_uav];
		const float3 palette[12] = { float3(0,0,0),float3(.7,.8,.9),float3(.2,.4,1),float3(.6,.3,.1),float3(.7,.7,.7),
			float3(0,1,1),float3(0,.3,1),float3(.4,.3,.1),float3(.4,0,.5),float3(1,1,0),float3(1,.4,.4),float3(0,1,0) };
		if (g_mode == 18u) {
			// RTX: the F8 editor's selection: an outline (and a faint fill) over the frame, alpha-blended
			Texture2D<uint4> primary = ResourceDescriptorHeap[g_prim_hits_srv];
			const bool sel = (prim_w >> 31u) != 0u;
			bool edge = false;
			if (sel && g_prim_hits_srv != 0xFFFFFFFFu) {
				const int2 o[4] = { int2(2,0), int2(-2,0), int2(0,2), int2(0,-2) };
				for (uint k = 0u; k < 4u; ++k) {
					const int2 q = clamp(int2(id.xy) + o[k], int2(0,0), int2(g_width - 1u, g_height - 1u));
					edge = edge || (primary[q].w >> 31u) == 0u;
				}
			}
			dbg[id.xy] = edge ? float4(1.0f, .75f, .1f, 1.0f) : (sel ? float4(1.0f, .75f, .1f, .12f) : 0.0f);
			return;
		}
		float3 v = g_mode == 17u ? (metal >= 0.0f ? float3(metal, metal, metal) : float3(.15f, 0, 0)) : g_mode == 14u ? palette[min(cls,11u)] : (g_mode == 15u ? m.rough.xxx : float3(saturate(-detail*8),0,saturate(detail*8)));
		dbg[id.xy] = float4(v,1);
	}
}
