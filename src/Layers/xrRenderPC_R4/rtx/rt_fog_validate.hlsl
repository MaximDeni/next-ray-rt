// RTX: deterministic GPU tests of the production transport helpers. Read back as FP32, not screenshots.
#include "rt_common.hlsli"
#include "rt_fog_transport.hlsli"
RWTexture2D<float4> g_out : register(u0);
[numthreads(32,1,1)]
void main(uint3 id : SV_DispatchThreadID)
{
	uint i=id.x;
	float4 value=0.f;
	if(i<20u)
	{
		const float sigmas[4]={0.f,0.045f,0.1f,0.2f};
		const float distances[5]={1.f,5.f,10.f,15.f,30.f};
		float sigma=sigmas[i/5u], d=distances[i%5u];
		float4 single=fog_append(float4(0,0,0,1),sigma,0.1f,d);
		float4 split=float4(0,0,0,1);
		for(uint k=0u;k<64u;++k) split=fog_append(split,sigma,0.1f,d/64.f);
		value=float4(single.a,single.r,split.a,split.r);
	}
	else if(i<23u)
	{
		const float gs[3]={0.f,0.5f,0.65f}; float g=gs[i-20u], integral=0.f;
		for(uint k=0u;k<16384u;++k) integral+=fog_phase(-1.f+(float(k)+0.5f)/8192.f,g)*(12.566370614359f/16384.f);
		value=float4(fog_phase(-1.f,g),fog_phase(0.f,g),fog_phase(1.f,g),integral);
	}
	else if(i==23u)
	{
		float4 a=fog_append(float4(0,0,0,1),0.1f,0.1f,2.231435513f);
		// Equal-depth contrast: vary S by 40x; the absolute surface difference must remain T*0.8.
		float2 low=a.a*float2(1.f,0.2f)+0.05f, high=a.a*float2(1.f,0.2f)+2.f;
		value=float4(low.x-low.y,high.x-high.y,(low.x-low.y)/(low.x+low.y),(high.x-high.y)/(high.x+high.y));
	}
	else if(i==24u)
	{
		GILight l=(GILight)0; l.pos=float3(0,0,0);l.range_rsq=0.01f;l.cos_half=-2.f;l.color=1.f;
		float3 tl;float dl;
		float3 E=rt_local_light_irr(l,float3(0,0,0.001f),float3(0,0,-1),tl,dl);
		value=float4(E,dl);
	}
	else if(i==25u)
		value=float4(exp(-0.1f*10.f),fog_phase(-1.f,0.35f),fog_phase(-1.f,0.65f),kFogScatteringAlbedo);
	else if(i==26u)
	{
		// Two visible coloured lights: the old selected RGB changes; the blocked-residual estimator is exact.
		float3 a=float3(1,0,0),b=float3(0,0,1);float wa=0.2126f,wb=0.0722f;
		float3 old=a*((wa+wb)/wa),exact=a+b;
		value=float4(length(old-exact),length((a+b)-exact),wa/(wa+wb),wb/(wa+wb));
	}
	else if(i==27u)
	{
		float a=10.f,b=10.001f;
		value=float4(f16tof32(f32tof16(b))-f16tof32(f32tof16(a)),b-a,0.001f,exp(-0.1f*30.f));
	}
	else if(i==28u)
		value=float4(0.1f*fog_phase(0.f,0.f)*RT_PI,RT_PI/RT_PI,RT_PI,1.f);
	else if(i==29u)
	{
		float3 to_light=float3(0,0,-1),view_dir=float3(0,0,1);
		value=float4(dot(to_light,view_dir),fog_phase(dot(to_light,view_dir),0.65f),fog_phase(1.f,0.65f),1.f);
	}
	else if(i==30u)
		value=float4(fog_append(float4(0,0,0,1),0.1f,0.f,10.f/0.5f).a,exp(-2.f),
		             float(f32tof16(-1e8f)&65535u),-1e8f);
	else if(i==31u)
	{
		float4 near_prefix=fog_append(float4(0,0,0,1),0.1f,0.1f,4.f);
		float4 far_prefix=fog_append(near_prefix,0.1f,0.1f,6.f);
		float4 partial=fog_partial(near_prefix,far_prefix,0.5f);
		float4 tiny=fog_append(float4(0,0,0,1),1e-8f,0.1f,30.f);
		value=float4(partial.r,partial.a,tiny.r,tiny.a);
	}
	g_out[uint2(i,0)]=value;
}
