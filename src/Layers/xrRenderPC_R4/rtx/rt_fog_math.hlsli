// RTX: one source for compute transport, GPU validation and injected material shaders.
// The C++ includer stringifies these HLSL tokens; ordinary HLSL includes expand them as code.
#ifndef RT_FOG_MATH_HLSLI
#define RT_FOG_MATH_HLSLI
#ifndef RTX_FOG_MATH
#define RTX_FOG_MATH(...) __VA_ARGS__
#define RTX_FOG_MATH_LOCAL
#endif
RTX_FOG_MATH(
static const float kFogScatteringAlbedo = 1.f; // Water droplets; changing absorption is an authored-medium decision.
float fog_phase(float mu, float g)
{
	float den = max(1.f + g*g - 2.f*g*clamp(mu,-1.f,1.f), 1e-6f);
	return (1.f-g*g) / (12.566370614359f * den * sqrt(den));
}
float fog_integral_factor(float sigma, float ds)
{
	float tau = max(sigma,0.f)*max(ds,0.f);
	return tau < 1e-3f ? ds*(1.f-tau*0.5f+tau*tau/6.f) : (1.f-exp(-tau))/sigma;
}
float4 fog_append(float4 prefix, float sigma, float3 q, float ds)
{
	return float4(prefix.rgb + prefix.a*q*fog_integral_factor(sigma,ds), prefix.a*exp(-max(sigma,0.f)*ds));
}
// Reconstruct a partial homogeneous segment; S and T always travel as one pair.
float4 fog_partial(float4 a,float4 b,float fraction)
{
	float t=saturate(b.a/max(a.a,1e-20f));
	float p=pow(max(t,1e-20f),fraction);
	float w=t<0.9999f?(1.f-p)/max(1.f-t,1e-20f):fraction;
	return float4(a.rgb+max(b.rgb-a.rgb,0.f)*w,a.a*p);
}
// RTX: the medium's own density. Input: the weather's requirement (fog_params: the fog starts at fog_near and
// hides everything at fog_far, from fog_distance/fog_density), read as optical depth tau(d) = -ln(1 - ramp(d)) so the
// authored visibility holds; height: an exponential ground layer after Atmospherics' intent (G_FOG_HEIGHT 8.15,
// G_FOG_HEIGHT_DENSITY 1.35), not SSS's ssfx_fog. k: rt_fog_density.
static const float kFogGroundHeight = 8.15f;
static const float kFogGroundBoost = 1.35f;
float fog_weather_tau(float d,float x,float w) { return -log(max(1.f-saturate(d*w+x),1e-3f)); }
float fog_height_factor(float y) { return 1.f+kFogGroundBoost*exp(-max(y+kFogGroundHeight,0.f)/kFogGroundHeight); }
float fog_tau_segment(float d0,float d1,float y0,float y1,float x,float w,float k)
{
	return max(fog_weather_tau(d1,x,w)-fog_weather_tau(d0,x,w),0.f)*fog_height_factor((y0+y1)*0.5f)*k;
}
float fog_tau_path(float d,float ycam,float yend,float x,float w,float k)
{
	float hbar=(fog_height_factor(ycam)+4.f*fog_height_factor((ycam+yend)*0.5f)+fog_height_factor(yend))/6.f;
	return fog_weather_tau(d,x,w)*hbar*k;
}

)
#ifdef RTX_FOG_MATH_LOCAL
#undef RTX_FOG_MATH
#undef RTX_FOG_MATH_LOCAL
#endif
#endif
