// RTX: gather deterministic phase-weighted local light and player flashlight radiance for forward alpha-blend
// particles ($user$rtx_part_lights) and rain streaks ($user$rtx_rain_lights) without tracing new shadow rays.
// Reuses the GPU light grid (rt_light_grid_cell) and the rt_fog_lights RGB visibility / player mask.
#include "rt_common.hlsli"

RWTexture2D<float4> g_out : register(u0); // $user$rtx_part_lights (160x90x64 in 8x8 tiles)

cbuffer Constants : register(b0)
{
	row_major float4x4 g_inv_view_proj;
	float3 g_cam_pos;
	float g_max_dist;
	uint g_width;
	uint g_height;
	uint g_frame;
	uint g_mask;
	float3 g_pad_dir;
	uint g_rain_uav;     // $user$rtx_rain_lights UAV (ResourceDescriptorHeap index)
	uint g_fl_vis_srv;   // rt_fog_lights RGB visibility / player mask (320x180x64), or 0xFFFFFFFF
	float g_phase_g;
	float g_torch_scale;
	uint g_pad1;
};

static const uint kVolX = 160u;
static const uint kVolY = 90u;
static const uint kVolZ = 64u;
static const uint kVolTiles = 8u;

float vol_slice_dist(float z)
{
	return 0.5f * exp2(z / float(kVolZ) * log2(400.0f));
}

float pl_hg(float mu, float g)
{
	const float g2 = g * g;
	const float d = max(1.0f + g2 - 2.0f * g * mu, 1e-3f);
	return (1.0f - g2) / (4.0f * RT_PI * d * sqrt(d));
}

float pl_smoke_phase(float mu, float g)
{
	return lerp(0.55f * pl_hg(mu, g) + 0.45f * pl_hg(mu, -0.30f * g), 0.07957747f, 0.35f);
}

float pl_rain_phase(float mu)
{
	return 0.55f * pl_hg(mu, 0.60f) + 0.25f * pl_hg(mu, -0.35f) + 0.20f * 0.07957747f;
}

float4 sample_fog_visibility(float2 uv, uint slice_z)
{
	if (g_fl_vis_srv == 0xFFFFFFFFu)
		return float4(1.0f, 1.0f, 1.0f, 1.0f);
	Texture2D<float4> vis_tex = ResourceDescriptorHeap[g_fl_vis_srv];
	const float2 dims320 = float2(320.0f, 180.0f);
	const float2 tile320 = float2(slice_z % kVolTiles, slice_z / kVolTiles) * dims320;
	const float2 c320 = clamp(uv * dims320, 0.5f, dims320 - 0.5f);
	return vis_tex.SampleLevel(g_smp_linear, (tile320 + c320) / (dims320 * float(kVolTiles)), 0);
}

void accum_light(GILight L, float3 pos, float3 dir, float3 vis_rgb, float player_vis,
                 inout float3 smoke_sum, inout float3 rain_sum)
{
	if ((L.flags & kLightFlagArea) != 0u)
		return;

	float3 to_l;
	float dist;
	const float att = rt_local_light_att(L, pos, to_l, dist);
	if (att <= 1e-6f)
		return;

	float3 col = rt_srgb_to_linear(L.color) * att;
	if (L.player != 0u)
	{
		// Near-fade keeps camera-adjacent raindrops and smoke from blowing out under the flashlight cone.
		const float near_fade = smoothstep(0.45f, 1.80f, dist);
		const float torch_scale = clamp(g_torch_scale * 2.0f, 0.25f, 1.0f);
		col *= player_vis * near_fade * torch_scale;
	}
	else
	{
		col *= vis_rgb;
	}

	const float mu = dot(to_l, dir);
	smoke_sum += col * (pl_smoke_phase(mu, g_phase_g) * 4.0f * RT_PI); // isotropic phase = 1, like the sun term
	rain_sum += col * (pl_rain_phase(mu) * RT_PI);
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= kVolX || id.y >= kVolY || id.z >= kVolZ)
		return;

	const float2 uv = (float2(id.xy) + 0.5f) / float2(kVolX, kVolY);
	const float2 ndc = uv * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f);
	const float4 fp = mul(float4(ndc, 1.0f, 1.0f), g_inv_view_proj);
	const float3 dir = normalize(fp.xyz / fp.w - g_cam_pos);
	const float dm = vol_slice_dist(float(id.z) + 0.5f);
	const float3 pos = g_cam_pos + dir * dm;

	const float4 vis_sample = sample_fog_visibility(uv, id.z);
	const float3 vis_rgb = saturate(vis_sample.rgb);
	const float player_vis = (vis_sample.a >= 0.0f) ? saturate(vis_sample.a) : 1.0f;

	float3 smoke_sum = 0.0f;
	float3 rain_sum = 0.0f;

	if (g_gi_lights_srv != 0xFFFFFFFFu && g_gi_lights_count > 0u)
	{
		StructuredBuffer<GILight> lights = ResourceDescriptorHeap[g_gi_lights_srv];
		if ((g_light_grid_active & 1u) != 0u)
		{
			uint off = 0u, cnt = 0u;
			if (rt_light_grid_cell(pos, off, cnt))
			{
				StructuredBuffer<uint> indices = ResourceDescriptorHeap[g_light_grid_indices_srv];
				for (uint k = 0u; k < cnt; ++k)
				{
					const uint li = indices[off + k];
					accum_light(lights[g_gi_lights_base + li], pos, dir, vis_rgb, player_vis, smoke_sum, rain_sum);
				}
			}
		}
		else
		{
			const uint n = min(g_gi_lights_count, 64u);
			for (uint i = 0u; i < n; ++i)
				accum_light(lights[g_gi_lights_base + i], pos, dir, vis_rgb, player_vis, smoke_sum, rain_sum);
		}
	}

	const uint2 at = uint2(id.z % kVolTiles, id.z / kVolTiles) * uint2(kVolX, kVolY) + id.xy;
	g_out[at] = float4(smoke_sum, 1.0f);
	if (g_rain_uav != 0xFFFFFFFFu)
	{
		RWTexture2D<float4> rain_out = ResourceDescriptorHeap[g_rain_uav];
		rain_out[at] = float4(rain_sum, 1.0f);
	}
}
