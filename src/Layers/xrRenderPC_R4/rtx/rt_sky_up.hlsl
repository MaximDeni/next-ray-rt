// RTX: 1x1 cosine-weighted RT open-sky irradiance reference for honest flora contrast (cs_6_6).

#include "rt_gip_common.hlsli"

[numthreads(1, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	RWTexture2D<float4> out_tex = ResourceDescriptorHeap[g_out_uav];
	float3 sum_irr = 0.0f;
	float sum_w = 0.0f;
	const uint kSamples = 16u;
	const float golden = 2.39996323f;
	for (uint i = 0u; i < kSamples; ++i)
	{
		const float y = (float(i) + 0.5f) / float(kSamples);
		const float r = sqrt(max(1.0f - y * y, 0.0f));
		const float phi = float(i) * golden;
		const float3 dir = float3(cos(phi) * r, y, sin(phi) * r);
		sum_irr += rt_sky_probe_radiance(dir) * y;
		sum_w += y;
	}
	const float3 sky_irr = (sum_irr / max(sum_w, 1e-4f)) * g_gi_intensity;
	out_tex[uint2(0, 0)] = float4(sky_irr, 1.0f);
}
