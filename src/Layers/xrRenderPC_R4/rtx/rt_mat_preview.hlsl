// RTX: the F8 editor's 2D view of the selected base texture, through the same material functions as the game
// (rt_hit_material: class model, recipe metal, the texture's adjustments and the global sliders). Modes: 0 albedo,
// 1 artist gloss (s_bump.r; dark red without one), 2 metalness (dark red tint where no recipe decides it), 3 roughness.
#include "rt_common.hlsli"

cbuffer Constants : register(b0)
{
	uint g_size;      // output edge (square)
	uint g_tex;       // heap index of the base texture
	uint g_bump;      // heap index of its s_bump, ~0 without one
	uint g_flags;     // GeomInfo flags of the selected geometry (class, recipe, bump/xmtl bits)
	uint g_xmtl;      // asuint(xmaterial) or ~0
	uint g_mode;
	uint g_out_uav;
	uint g_hud;       // 1: the HUD's metal sliders
};

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= g_size || id.y >= g_size)
		return;
	RWTexture2D<float4> output = ResourceDescriptorHeap[g_out_uav];
	Texture2D<float4> tex = ResourceDescriptorHeap[g_tex];
	uint tw, th, mips;
	tex.GetDimensions(0, tw, th, mips);
	const float2 uv = (float2(id.xy) + 0.5f) / float(g_size);
	const float lod = clamp(log2(max(float(max(tw, th)) / float(g_size), 1.0f)), 0.0f, float(max(mips, 1u) - 1u));
	HitSurface hs = (HitSurface)0;
	hs.albedo_srgb = tex.SampleLevel(g_smp_linear, uv, lod).rgb;
	hs.albedo = rt_srgb_to_linear(hs.albedo_srgb);
	hs.gloss = -1.0f;
	if (g_bump != 0xFFFFFFFFu)
	{
		Texture2D<float4> bump = ResourceDescriptorHeap[g_bump];
		uint bw, bh, bmips;
		bump.GetDimensions(0, bw, bh, bmips);
		const float blod = clamp(log2(max(float(max(bw, bh)) / float(g_size), 1.0f)), 0.0f, float(max(bmips, 1u) - 1u));
		hs.gloss = saturate(bump.SampleLevel(g_smp_linear, uv, blod).r);
	}
	hs.xmtl = g_xmtl != 0xFFFFFFFFu ? asfloat(g_xmtl) : -1.0f;
	hs.flags = g_flags;
	hs.tex = g_tex;
	hs.valid = true;
	float3 v = hs.albedo_srgb;
	if (g_mode == 1u)
		v = hs.gloss >= 0.0f ? hs.gloss.xxx : float3(.25f, 0, 0);
	else if (g_mode == 2u)
	{
		const float m = rt_metal_mask(g_flags, g_tex, hs.gloss, hs.albedo_srgb, g_hud != 0u);
		v = m >= 0.0f ? m.xxx : lerp(float3(.25f, 0, 0), float3(.6f, .2f, .2f), saturate(rt_hit_material(hs).metal));
	}
	else if (g_mode == 3u)
		v = rt_hit_material(hs).rough.xxx;
	output[id.xy] = float4(saturate(v), 1.0f);
}
