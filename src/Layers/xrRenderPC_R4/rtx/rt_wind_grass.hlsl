// RTX grass wind shear (cs_6_6): applies SSS ssfx_wind_grass displacement (fitted over the blade height) as an affine shear
// to each grass D3D12_RAYTRACING_INSTANCE_DESC directly in the default-heap TLAS instance buffer.

cbuffer WindConstants : register(b0)
{
	float4 g_wind_params;   // x: wind_direction, y: wind_velocity
	float4 g_wsetup_trees;  // w: min wind speed
	float4 g_wsetup_grass;  // x: anim speed, y: turbulence, z: push, w: wave
	float4 g_wind_anim;     // xy: wind offset
	float4 g_pad0;
	float4 g_pad1;
	float4 g_pad2;
	uint g_count;           // grass instance count
	uint g_dst_offset;      // byte offset in g_out where grass instances start
	uint g_pad3;
	uint g_pad4;
	uint g_pad5;
	uint g_pad6;
	uint g_waves_tex;       // heap index of fx\wind_wave
	uint g_pad7;
};

ByteAddressBuffer g_src_inst : register(t0);
StructuredBuffer<float> g_heights : register(t1);
RWByteAddressBuffer g_out : register(u0);
SamplerState g_smp_linear : register(s0);

[numthreads(64, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	const uint idx = id.x;
	if (idx >= g_count)
		return;

	const uint src_off = idx * 64u;
	float4 r0 = asfloat(g_src_inst.Load4(src_off + 0u));
	float4 r1 = asfloat(g_src_inst.Load4(src_off + 16u));
	float4 r2 = asfloat(g_src_inst.Load4(src_off + 32u));
	const uint4 meta = g_src_inst.Load4(src_off + 48u);

	const float h_local = g_heights[idx];
	if (h_local > 0.01f)
	{
		const float3 pos = float3(r0.w, r1.w, r2.w);
		const float H = max(0.0f, r1.y * h_local);

		// ssfx_wind_setup()
		const float r = -g_wind_params.x + 1.57079f;
		const float2 w_dir = float2(cos(r), sin(r));
		const float w_speed = max(g_wsetup_trees.w, saturate(g_wind_params.y * 0.001f));

		// ssfx_wind_grass(): the raster moves every vertex by HLimit(its height), about quadratic in height; an instance
		// transform can only shear linearly. RTX: the least-squares linear fit of HLimit over the blade height
		// instead of matching the tip (the tip match put the middle of a blade about twice as far as the raster's).
		float num = 0.0f, den = 0.0f;
		[unroll] for (uint k = 0u; k < 4u; ++k)
		{
			const float hv = H * (float(k) + 0.5f) * 0.25f;
			num += hv * saturate(hv * hv - 0.01f) * saturate(1.0f - hv * 0.1f);
			den += hv * hv;
		}
		const float h_limit = den > 1e-6f ? (num / den) * H : 0.0f;
		const float2 offset = -g_wind_anim.xy * g_wsetup_grass.x;
		Texture2D<float4> waves = ResourceDescriptorHeap[g_waves_tex];
		const float3 flow = waves.SampleLevel(g_smp_linear, (pos.xz + offset) * 0.018f, 0).xyz;
		const float2 motion = (flow.xy * 2.0f - 1.0f) * g_wsetup_grass.y;
		const float2 wpush = flow.z * w_dir * g_wsetup_grass.z;
		const float3 disp = float3(motion.x + wpush.x, flow.z * g_wsetup_grass.w, motion.y + wpush.y) * w_speed * h_limit;

		// Distribute tip displacement linearly along local Y by shearing column 1 of the 3x4 instance transform
		const float3 shear = disp / h_local;
		r0.y += shear.x;
		r1.y += shear.y;
		r2.y += shear.z;
	}

	const uint dst_off = g_dst_offset + idx * 64u;
	g_out.Store4(dst_off + 0u, asuint(r0));
	g_out.Store4(dst_off + 16u, asuint(r1));
	g_out.Store4(dst_off + 32u, asuint(r2));
	g_out.Store4(dst_off + 48u, meta);
}
