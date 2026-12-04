// RTX: ReSTIR DI final shading with 1 shadow ray and split diffuse + specular outputs.
#include "rt_restir_common.hlsli"

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= g_width || id.y >= g_height)
		return;
	RWTexture2D<float4> diff_out = ResourceDescriptorHeap[g_diff_uav];
	RWTexture2D<float4> spec_out = ResourceDescriptorHeap[g_spec_uav];

	RestirSurf rs;
	if (!restir_load_surface(id.xy, rs) || g_gi_lights_srv == 0xFFFFFFFFu || g_res_srv == 0xFFFFFFFFu)
	{
		diff_out[id.xy] = 0.0f;
		spec_out[id.xy] = 0.0f;
		return;
	}

	const uint pix_idx = id.y * g_width + id.x;
	StructuredBuffer<ReSTIRReservoir> res_in = ResourceDescriptorHeap[g_res_srv];
	const ReSTIRReservoir r = res_in[pix_idx];
	if (r.light_idx == 0xFFFFFFFFu || r.light_idx >= g_lights_total_count || r.w_sum <= 0.0f)
	{
		diff_out[id.xy] = 0.0f;
		spec_out[id.xy] = 0.0f;
		return;
	}

	StructuredBuffer<GILight> lights = ResourceDescriptorHeap[g_gi_lights_srv];
	const GILight L = lights[g_gi_lights_base + r.light_idx];
	const uint seed = rt_pcg(id.x * 73856093u ^ id.y * 19349663u ^ g_frame * 83492791u);
	const float vis = restir_trace_vis(rs, L, r.sample_pos, seed);
	if (vis <= 0.0f)
	{
		diff_out[id.xy] = 0.0f;
		spec_out[id.xy] = 0.0f;
		return;
	}

	float3 d_col, s_col;
	restir_lit_brdf_split(rs, L, r.sample_pos, r.packed_rad, d_col, s_col);
	const float rw = (isfinite(r.w_sum) && r.w_sum > 0.0f) ? min(r.w_sum, 16.0f) : 0.0f;
	const float w = rw * vis;
	d_col = all(isfinite(d_col)) ? max(d_col * w, 0.0f) : 0.0f;
	s_col = all(isfinite(s_col)) ? max(s_col * w, 0.0f) : 0.0f;

	// Soft firefly suppressor on grazing specular spikes
	const float max_lum = 64.0f;
	const float sl = dot(s_col, float3(0.2126f, 0.7152f, 0.0722f));
	if (sl > max_lum)
		s_col *= max_lum / sl;

	diff_out[id.xy] = float4(d_col, 1.0f);
	spec_out[id.xy] = float4(s_col, 1.0f);
}
