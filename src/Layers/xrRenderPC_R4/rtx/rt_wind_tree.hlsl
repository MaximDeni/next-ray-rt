// RTX tree wind deformation (cs_6_6): applies SSS wind formulas (screenspace_wind.h) to tree vertices
// and outputs world-space float3 positions for per-tree BLAS build/refit.

cbuffer WindConstants : register(b0)
{
	float4 g_wind_params;   // x: wind_direction, y: wind_velocity
	float4 g_wsetup_trees;  // x: branches speed, y: trunk speed, z: bending, w: min wind speed
	float4 g_wsetup_grass;  // x: anim speed, y: turbulence, z: push, w: wave
	float4 g_wind_anim;     // xy: wind offset, z: trunk phase, w: time
	float4 g_xform_r0;
	float4 g_xform_r1;      // .w = tree origin world Y
	float4 g_xform_r2;
	uint g_count;           // vertex count
	uint g_vb_offset;       // bytes to vertex 0 (vBase * stride)
	uint g_stride;
	uint g_pos_offset;
	uint g_uv_offset;
	uint g_mode;            // low byte: 1=trunk, 2=branches; bit 8 (0x100): record displacement probe
	uint g_waves_tex;       // heap index of fx\wind_wave
	uint g_uv_short;        // 1 if TEXCOORD0 is packed SHORT2/4 scaled by 1/2048
};

ByteAddressBuffer g_vb : register(t0);
RWByteAddressBuffer g_out : register(u0);
RWByteAddressBuffer g_probe : register(u1);
SamplerState g_smp_linear : register(s0);

[numthreads(64, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	const uint idx = id.x;
	if (idx >= g_count)
		return;

	const uint voff = g_vb_offset + idx * g_stride;
	const float3 local_p = asfloat(g_vb.Load3(voff + g_pos_offset));
	const float4 p4 = float4(local_p, 1.0f);
	const float3 pos = float3(dot(g_xform_r0, p4), dot(g_xform_r1, p4), dot(g_xform_r2, p4));
	const float H = pos.y - g_xform_r1.w;

	// ssfx_wind_setup()
	const float r = -g_wind_params.x + 1.57079f;
	const float2 w_dir = float2(cos(r), sin(r));
	const float w_speed = max(g_wsetup_trees.w, saturate(g_wind_params.y * 0.001f));
	const float w_sqrt_speed = saturate(sqrt(w_speed * 1.66f));

	// ssfx_wind_tree_trunk()
	const float phase = g_xform_r1.w + g_wind_anim.z * g_wsetup_trees.y;
	const float twave = (cos(phase) * sin(phase * 5.0f) + 0.5f) * g_wsetup_trees.z;
	const float wspeed_t = saturate(w_sqrt_speed * 1.5f);
	float base_bend = wspeed_t * 0.006f * saturate(1.0f - H * 0.005f);
	base_bend *= H * H * twave * wspeed_t;
	const float2 trunk_xz = base_bend.xx * w_dir;
	const float trunk_z = saturate((twave + 1.0f) * 0.5f);

	const uint mode = g_mode & 0xFFu;
	float3 wind_result = float3(trunk_xz.x, 0.0f, trunk_xz.y);

	if (mode == 2u)
	{
		// ssfx_wind_tree_branches()
		float tc_y = 0.0f;
		if (g_uv_short != 0u)
		{
			const uint packed_uv = g_vb.Load(voff + g_uv_offset);
			const int v_short = int(packed_uv) >> 16;
			tc_y = float(v_short) * (1.0f / 2048.0f);
		}
		const float2 offset = -g_wind_anim.xy * g_wsetup_trees.x;
		Texture2D<float4> waves = ResourceDescriptorHeap[g_waves_tex];
		const float3 flow = waves.SampleLevel(g_smp_linear, (pos.xz + offset) * 0.02f, 0).xyz;
		const float3 flow2 = waves.SampleLevel(g_smp_linear, (pos.xz + offset * 0.2f) * 0.1f, 0).xyz;

		float3 branch = float3(flow.x, flow2.y, flow.y) * 2.0f - 1.0f;
		branch.xz *= trunk_z * clamp(H * 0.1f, 1.0f, 2.5f);
		branch.xz += flow2.z * w_dir;
		branch.y *= saturate(H * 0.1f);
		branch *= (1.0f - tc_y) * w_speed;
		branch.xz += trunk_xz;
		wind_result = branch;
	}

	const float3 w_pos = pos + wind_result;
	g_out.Store3(idx * 12u, asuint(w_pos));

	if ((g_mode & 0x100u) != 0u && H > 0.5f)
	{
		const float disp_len = length(wind_result);
		uint dummy;
		g_probe.InterlockedMax(0, asuint(disp_len), dummy);
		g_probe.InterlockedMax(4, asuint(H), dummy);
	}
}
