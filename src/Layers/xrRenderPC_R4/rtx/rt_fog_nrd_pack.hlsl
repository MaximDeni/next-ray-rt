// RTX: adapt the froxel light field to NRD REBLUR spatial filtering.
// NRD is not a native volumetric denoiser. Virtual planes at slice depth plus alternating material IDs isolate tiles.
// Temporal filtering/stabilization are disabled in this NRD instance; player lights retain no history.
#include "rt_common.hlsli"
#include "NRD.hlsli"
cbuffer Constants : register(b0)
{
	uint g_input_srv;
	uint g_rad_uav;
	uint g_viewz_uav;
	uint g_norm_uav;
	uint g_mv_uav;
};
[numthreads(8,8,1)]
void main(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= 2560u || id.y >= 1440u) return;
	uint2 tile = id.xy / uint2(320,180);
	uint z = tile.y*8u + tile.x;
	float depth = 0.5f * exp2((float(z)+0.5f)/64.f*log2(400.f));
	Texture2D<float4> input_tex = ResourceDescriptorHeap[g_input_srv];
	RWTexture2D<float4> rad = ResourceDescriptorHeap[g_rad_uav];
	RWTexture2D<float> viewz = ResourceDescriptorHeap[g_viewz_uav];
	RWTexture2D<float4> norm = ResourceDescriptorHeap[g_norm_uav];
	RWTexture2D<float4> mv = ResourceDescriptorHeap[g_mv_uav];
	viewz[id.xy] = depth;
	norm[id.xy] = NRD_FrontEnd_PackNormalAndRoughness(float3(0,0,-1),1.f,float((tile.x+tile.y)&1u));
	mv[id.xy] = 0.f;
	rad[id.xy] = REBLUR_FrontEnd_PackRadianceAndNormHitDist(input_tex[id.xy].rgb,0.5f,true);
}
