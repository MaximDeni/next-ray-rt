// RTX shared definitions (cs_6_6: ResourceDescriptorHeap). Included by the RayQuery passes.
#ifndef RT_COMMON_HLSLI
#define RT_COMMON_HLSLI

static const float RT_PI = 3.14159265359f;

// Instance IDs:
//   0 .. 0x7FFFFF           : index into g_geoms (t2), static level + trees + grass
//   0x800000 .. 0xFFFFFD    : (id & 0x7FFFFF) index into dynamic GeomInfo buffer (EnvCB.g_dyn_geoms_srv)
//   0xFFFFFE                : dynamic object without material info
//   0xFFFFFF                : static/tree object without material info
static const uint kGeomDynBit = 0x800000u;
static const uint kGeomIndexMask = 0x7FFFFFu;
static const uint kInstanceDynNoMat = 0xFFFFFEu;
static const uint kInstanceNoMat = 0xFFFFFFu;

static const uint kGeomHasMat = 1u << 0;
static const uint kGeomAlphaTest = 1u << 1;
static const uint kGeomTwoSided = 1u << 2;
static const uint kGeomTree = 1u << 3;
static const uint kGeomGrass = 1u << 4;
static const uint kGeomDyn = 1u << 5;
static const uint kGeomUvShort = 1u << 6;
static const uint kGeomUvF16 = 1u << 7;
static const uint kGeomTerrain = 1u << 8; // pad / mat_id / alpha_ref bits: heap indices of the mask and the 4 detail textures
static const uint kGeomHasBump = 1u << 9; // RTX: pad = heap index of s_bump (gloss in .r); never with kGeomTerrain
static const uint kGeomHasXmtl = 1u << 10; // RTX: mat_id = asuint(xmaterial) of the base texture (raster L_material.w)
static const uint kGeomFlora = 1u << 11; // RTX: shading foliage (leaves, grass blades); kGeomTree is only the instancing
static const uint kGeomRecipeShift = 12u; // RTX: bits 12..15 metal recipe (0 off); class 16..23, source 24..26
static const uint kGeomEmissive = 1u << 27; // RTX: ShaderElement::flags.bEmissive
static const uint kGeomEmissivePda = 1u << 28; // RTX: brightness modulated by g_emissive_pda
static const uint kGeomEmissiveWhite = 1u << 29; // RTX: colorless white emission (accum_emissivelel)

// DDGI probe volume layout (2 cascades, packed in 64x68 atlas tiles)
static const int3 kGI0Dims = int3(16, 9, 16);
static const int3 kGI1Dims = int3(16, 8, 16);
static const uint kGI0Count = 2304u;
static const uint kGI1Count = 2048u;
static const uint kGI0Base = 0u;
static const uint kGI1Base = 2304u;
static const uint kGITotalProbes = 4352u;
static const uint kGIAtlasCols = 64u;
static const uint kGIAtlasRows = 68u;
static const uint kGIIrrRes = 8u;
static const uint kGIDistRes = 16u;
static const float kGIIrrGamma = 5.0f;
static const float kGIFoliageOpacity = 0.5f; // RTX: chance that a probe ray stops at a leaf (see rt_gi_trace.hlsl)
// Probe state.w = kGIBackfaceLimit - running backface ratio; <= 0 disables the probe, >= kGIBackfaceLimit - kGIBackfaceFull
// gives it full weight, in between the weight fades linearly (no on/off flicker near thin walls)
static const float kGIBackfaceLimit = 0.25f;
static const float kGIBackfaceFull = 0.15f;
static const float kGIBackfaceSmooth = 0.95f;
static const float kFoliageTransmission = 0.6f; // share of the sun that leaves pass to their far side

struct GeomInfo
{
	uint vb;            // heap index of original vertex buffer raw SRV (UVs & undeformed positions)
	uint ib;            // heap index of index buffer raw SRV (16-bit indices)
	uint tex;           // heap index of base Texture2D SRV (0xFFFFFFFF if missing)
	uint flags;         // kGeom* bitmask
	uint vb_offset;     // byte offset to vertex 0 in vb (vBase * stride)
	uint stride;        // vertex stride in vb
	uint uv_offset;     // TEXCOORD0 byte offset within vertex in vb
	uint ib_offset;     // byte offset to first index in ib (ibase * 2)
	uint pos_vb;        // heap index of position buffer raw SRV (vb, or skin/wind out_pos)
	uint pos_vb_offset; // byte offset to vertex 0 in pos_vb
	uint pos_stride;    // vertex stride in pos_vb (stride or 12 for out_pos)
	uint pos_offset;    // POSITION byte offset within vertex in pos_vb
	float alpha_ref;
	float uv_scale;     // 1/1024 for static/dyn, 1/2048 for trees, 1/16384 for grass
	uint mat_id;        // asuint(xmaterial) with kGeomHasXmtl; terrain: detail texture indices
	uint pad;           // s_bump heap index with kGeomHasBump; terrain: mask/detail texture indices
};

struct GIProbeTask
{
	float3 base_world_pos; // grid world_cell * spacing
	uint packed;           // bits 0..15: probe_id, bit 16: reset flag, bit 17: cascade index
	float spacing;
	float3 pad;
};

struct HitSurface
{
	float3 albedo; // linear RGB
	float3 normal; // world space geometric normal
	float2 uv;
	uint flags;
	bool valid;
	float3 albedo_srgb; // RTX: as sampled (the raster material curves gate metalness by its sRGB luminance)
	float gloss;        // RTX: s_bump.r, or a conservative value without bump (see rt_hit_material)
	float detail;       // RTX: signed sRGB high-pass
	float xmtl;         // RTX: xmaterial of the base texture (raster L_material.w), -1 if unknown
	uint tex;           // RTX: heap index of the base texture (the player's marks block metalness by it)
	float3 emission;    // RTX: linear self-emission radiance (0 when non-emissive)
	uint hit_inst;      // RTX: committed InstanceID
	uint hit_geom;      // RTX: committed GeometryIndex
};

StructuredBuffer<GeomInfo> g_geoms : register(t2);
SamplerState g_smp_linear : register(s0);

cbuffer EnvCB : register(b1)
{
	float3 g_to_sun;
	float g_sun_max_dist;
	float3 g_sun_color_lin;
	float g_sun_shadow_bias;
	float3 g_env_color_lin;
	float g_env_weight;
	float3 g_amb_color_lin;
	float g_sun_depth_bias;
	float3 g_sky_tint;
	uint g_dyn_geoms_srv;
	uint g_sky0_srv;
	uint g_sky1_srv;
	uint g_env0_srv;
	uint g_env1_srv;
	float g_tonemap_scale;
	uint g_env_frame;
	float g_sky_rotation;
	uint g_is_underground;
	// DDGI probe volume parameters (fit within 256-byte root CBV)
	int3 g_gi_origin0;
	uint g_gi_irr_srv;
	int3 g_gi_origin1;
	uint g_gi_dist_srv;
	float g_gi_spacing0;
	float g_gi_spacing1;
	uint g_gi_state_srv;
	uint g_gi_enabled;
	float g_gi_intensity;
	uint g_gi_color_gbuf_srv;
	float g_wetness;
	float g_rain_density;
	uint g_ao_srv;
	float g_sun_spec; // RTX: u_diffuse2s(sun colour) = Ldynamic_color.w of combine_1 (Atmospherics roughpow)
	uint g_foliage_trans; // RTX: UNORM10 tree | grass<<10 | self<<20, enable at bit 30
	uint g_env_pad0;
	float3 g_gi_cam; // RTX: camera position for camera-centred cascade blending (Majercik et al. 2021, 7.4)
	uint g_gi_lights_srv; // RTX: local lights near the camera for GI/reflection hit shading (GILight)
	uint g_gi_lights_base;
	uint g_gi_lights_count;
	float g_gi_lights_scale;
	uint g_rr_flags; // RTX: bit 0: DLSS Ray Reconstruction (white-noise sampling)
	uint g_prim_hits_srv; // RTX: the frame's shared primary hits (rt_primary_hits.hlsl), 0xFFFFFFFF: trace
	uint g_mat_classes_srv;
	uint g_mat_enabled;
	float g_mat_detail;
	uint g_mat_screen_srv;
	uint g_mat_refl_debug;
	uint g_mat_debug_srv;
	uint g_mat_metal; // RTX: bit 0 metal recipes, bit 1 also on the HUD
	// RTX: unified light grid + emission + ReSTIR (bytes 256..511)
	float3 g_light_grid_origin;
	float g_light_grid_cell;
	uint3 g_light_grid_dims;
	uint g_light_grid_active; // bit 0: light grid, bit 1: emissive, bit 2: area lights, bit 3: restir di
	uint g_light_grid_counts_srv;
	uint g_light_grid_offsets_srv;
	uint g_light_grid_indices_srv;
	uint g_lights_total_count;
	uint g_area_emitters_srv;
	uint g_area_cdf_srv;
	uint g_area_count;
	uint g_area_hash_srv;
	float g_emissive_scale;
	float g_emissive_pda;
	uint g_area_hash_base;
	uint g_area_pad;
	float4 g_restir_v2w0;
	float4 g_restir_v2w1;
	float4 g_restir_v2w2;
	float4 g_restir_pbr; // xy: ssfx_lightsetup_1.xy, zw: ssfx_florafixes_2.xy
	float g_sky_cie;      // RTX: rt_gi_sky_cie, overcast gradient of the sky the GI rays see
	uint g_probe_sky_vis; // RTX: rt_gi_probe_sky, probe misses read the visible sky
	uint2 g_env_pad510;
	uint4 g_env_pad512[6];
};

// RTX: emissive mesh area light emitter entry (matches C++ AreaEmitterGPU, 80B)
struct AreaEmitterGPU
{
	uint geom_idx;
	uint is_dyn;
	uint tri_count;
	uint cdf_offset;
	float4 xform_row0;
	float4 xform_row1;
	float4 xform_row2;
	float total_area;
	float est_power;
	uint inst_id;
	uint geom_local_idx;
};

static const uint kLightFlagSpot = 1u << 0;
static const uint kLightFlagArea = 1u << 1;
static const uint kLightFlagHud = 1u << 2;
static const uint kLightFlagShadow = 1u << 3;
static const uint kLightFlagHasProj = 1u << 4;
static const uint kLightFlagRestir = 1u << 5;
static const uint kLightFlagVolumetric = 1u << 6;

// RTX: a point or spot light (or area emitter) in the unified frame light buffer
struct GILight
{
	float3 pos;
	float range_rsq; // 1 / (0.95 range)^2, as Ldynamic_pos.w
	float3 dir;
	float cos_half;  // < -1: point light (whole sphere)
	float3 color;    // Ldynamic_color (sRGB-encoded, may exceed 1)
	float cos_full;  // spot: cone edge of the smooth fade
	float haze; // RTX: volumetric scattering strength; independent of extinction
	float haze_range;
	uint player;
	uint gi_enabled;
	float range;
	float radius;
	float exclude;
	uint flags;
	uint proj_srv;
	uint aux_idx;
	float power;
	uint pad;
};

float rt_srgb_to_linear_ch(float c)
{
	const float low = c / 12.92f;
	const float high = pow(max((c + 0.055f) / 1.055f, 0.0f), 2.4f);
	return (c <= 0.04045f) ? low : high;
}

float3 rt_srgb_to_linear(float3 c)
{
	c = max(0.0f, c);
	return float3(rt_srgb_to_linear_ch(c.r), rt_srgb_to_linear_ch(c.g), rt_srgb_to_linear_ch(c.b));
}

float rt_linear_to_srgb_ch(float c)
{
	const float low = c * 12.92f;
	const float high = 1.055f * pow(max(c, 0.0f), 1.0f / 2.4f) - 0.055f;
	return (c < 0.0031308f) ? low : high;
}

float3 rt_linear_to_srgb(float3 c)
{
	c = max(0.0f, c);
	return float3(rt_linear_to_srgb_ch(c.r), rt_linear_to_srgb_ch(c.g), rt_linear_to_srgb_ch(c.b));
}

// Same tonemapping curve as GAMMA tonemap_sRGB(x, 11.2)
float3 rt_tonemap_srgb(float3 hdr_linear, float scale = 1.0f)
{
	float3 x = max(0.0f, hdr_linear * scale);
	const float w = 11.2f;
	x = x / (x + 1.0f);
	x /= (w / (w + 1.0f));
	return saturate(rt_linear_to_srgb(x));
}

// Screen Space Shaders' gbuf_unpack_normal (not INTERNAL_AMD)
float3 rt_unpack_gbuf_normal(float2 n)
{
	float2 theta;
	sincos(n.x * RT_PI, theta.x, theta.y);
	float2 phi = float2(sqrt(max(0.0f, 1.0f - n.y * n.y)), n.y);
	return float3(theta.y * phi.x, theta.x * phi.x, phi.y);
}

// Octahedral mapping in [-1, 1] <-> unit direction
float2 rt_oct_encode(float3 v)
{
	float3 n = v / max(abs(v.x) + abs(v.y) + abs(v.z), 1e-8f);
	if (n.z < 0.0f)
	{
		float2 s = float2(n.x >= 0.0f ? 1.0f : -1.0f, n.y >= 0.0f ? 1.0f : -1.0f);
		n.xy = (1.0f - abs(n.yx)) * s;
	}
	return n.xy;
}

float3 rt_oct_decode(float2 e)
{
	float3 v = float3(e.xy, 1.0f - abs(e.x) - abs(e.y));
	if (v.z < 0.0f)
	{
		float2 s = float2(v.x >= 0.0f ? 1.0f : -1.0f, v.y >= 0.0f ? 1.0f : -1.0f);
		v.xy = (1.0f - abs(v.yx)) * s;
	}
	return normalize(v);
}

// Spherical Fibonacci + per-frame random rotation shared across trace and update shaders
// RTX, as in NVIDIA RTXGI: the first kGIFixedRays rays of every probe keep the same directions every update
// (never rotated) and serve only relocation and classification, so a probe's state is deterministic for a static scene
// instead of jumping with each random ray set. The remaining rays are randomly rotated and feed irradiance/distance.
static const uint kGIFixedRays = 32u;
float3 rt_probe_ray_dir(uint ray_idx, uint ray_count, uint frame_idx)
{
	const float phi_golden = 1.61803398875f;
	if (ray_idx < kGIFixedRays)
	{
		const float uf = (float(ray_idx) + 0.5f) / float(kGIFixedRays);
		const float ctf = 1.0f - 2.0f * uf;
		const float stf = sqrt(max(0.0f, 1.0f - ctf * ctf));
		const float phf = 6.28318530718f * frac(float(ray_idx) * phi_golden);
		return float3(cos(phf) * stf, sin(phf) * stf, ctf);
	}
	ray_idx -= kGIFixedRays;
	ray_count = (ray_count > kGIFixedRays) ? (ray_count - kGIFixedRays) : 1u;
	const float u = (float(ray_idx) + 0.5f) / float(max(ray_count, 1u));
	const float cos_theta = 1.0f - 2.0f * u;
	const float sin_theta = sqrt(max(0.0f, 1.0f - cos_theta * cos_theta));
	const float phi = 6.28318530718f * frac(float(ray_idx) * phi_golden);
	const float3 d = float3(cos(phi) * sin_theta, sin(phi) * sin_theta, cos_theta);

	const float3 r = frac(float3(0.7548776662f, 0.5698402909f, 0.3819660113f) * float(frame_idx & 1023u) +
	                      float3(0.13f, 0.37f, 0.61f));
	const float theta = r.x * 6.28318530718f;
	const float phi_r = r.y * 6.28318530718f;
	const float r_xy = sqrt(r.z);
	const float3 v = float3(sin(phi_r) * r_xy, cos(phi_r) * r_xy, sqrt(max(0.0f, 1.0f - r.z)));
	const float ct = cos(theta), st = sin(theta);
	const float3 dr = float3(d.x * ct - d.y * st, d.x * st + d.y * ct, d.z);
	return normalize(dr - 2.0f * dot(v, dr) * v);
}

float2 rt_gi_atlas_uv(uint probe_id, float3 dir, uint res)
{
	const uint col = probe_id & 63u;
	const uint row = probe_id >> 6;
	const uint stride = res + 2u;
	const float2 e = rt_oct_encode(dir);
	const float2 local_tex = (e * 0.5f + 0.5f) * float(res) + 1.0f;
	return (float2(col * stride, row * stride) + local_tex) /
	       float2(float(kGIAtlasCols * stride), float(kGIAtlasRows * stride));
}

int3 rt_gi_wrap_cell(int3 world_cell, int3 dims)
{
	int3 m = world_cell % dims;
	if (m.x < 0) m.x += dims.x;
	if (m.y < 0) m.y += dims.y;
	if (m.z < 0) m.z += dims.z;
	return m;
}

uint rt_gi_probe_id(int3 world_cell, int3 dims, uint base_probe)
{
	const int3 p = rt_gi_wrap_cell(world_cell, dims);
	return base_probe + uint((p.y * dims.z + p.z) * dims.x + p.x);
}

bool rt_lookup_geom(uint instance_id, uint geom_index, out GeomInfo gi)
{
	gi = (GeomInfo)0;
	if (instance_id >= kInstanceDynNoMat)
		return false;
	if ((instance_id & kGeomDynBit) != 0u)
	{
		if (g_dyn_geoms_srv == 0xFFFFFFFFu)
			return false;
		StructuredBuffer<GeomInfo> dyn = ResourceDescriptorHeap[g_dyn_geoms_srv];
		gi = dyn[(instance_id & kGeomIndexMask) + geom_index];
		return true;
	}
	gi = g_geoms[instance_id + geom_index];
	return true;
}

uint3 rt_load_tri_indices(ByteAddressBuffer ib, uint ib_offset, uint prim)
{
	const uint at = ib_offset + prim * 6u;
	const uint2 d = ib.Load2(at & ~3u);
	if ((at & 3u) == 0u)
		return uint3(d.x & 0xFFFFu, d.x >> 16, d.y & 0xFFFFu);
	return uint3(d.x >> 16, d.y & 0xFFFFu, d.y >> 16);
}

float2 rt_load_uv(ByteAddressBuffer vb, uint byte_off, uint flags, float uv_scale)
{
	if ((flags & kGeomUvShort) != 0u)
	{
		const uint rem = byte_off & 3u;
		uint packed;
		if (rem == 0u)
		{
			packed = vb.Load(byte_off);
		}
		else
		{
			const uint2 d = vb.Load2(byte_off & ~3u);
			const uint sh = rem * 8u;
			packed = (d.x >> sh) | (d.y << (32u - sh));
		}
		const int u = int(packed << 16) >> 16;
		const int v = int(packed) >> 16;
		return float2(u, v) * uv_scale;
	}
	if ((flags & kGeomUvF16) != 0u)
	{
		const uint rem = byte_off & 3u;
		uint packed;
		if (rem == 0u)
		{
			packed = vb.Load(byte_off);
		}
		else
		{
			const uint2 d = vb.Load2(byte_off & ~3u);
			const uint sh = rem * 8u;
			packed = (d.x >> sh) | (d.y << (32u - sh));
		}
		return float2(f16tof32(packed & 0xFFFFu), f16tof32(packed >> 16));
	}
	return asfloat(vb.Load2(byte_off));
}

// Alpha test for foliage and grass at candidate hit
bool rt_alpha_pass(uint instance_id, uint geom_index, uint prim, float2 bary)
{
	GeomInfo gi;
	if (!rt_lookup_geom(instance_id, geom_index, gi))
		return true;
	if ((gi.flags & kGeomAlphaTest) == 0u || gi.tex == 0xFFFFFFFFu)
		return true;

	ByteAddressBuffer ib = ResourceDescriptorHeap[gi.ib];
	ByteAddressBuffer vb = ResourceDescriptorHeap[gi.vb];
	Texture2D<float4> tex = ResourceDescriptorHeap[gi.tex];

	const uint3 i = rt_load_tri_indices(ib, gi.ib_offset, prim);
	const float2 uv0 = rt_load_uv(vb, gi.vb_offset + i.x * gi.stride + gi.uv_offset, gi.flags, gi.uv_scale);
	const float2 uv1 = rt_load_uv(vb, gi.vb_offset + i.y * gi.stride + gi.uv_offset, gi.flags, gi.uv_scale);
	const float2 uv2 = rt_load_uv(vb, gi.vb_offset + i.z * gi.stride + gi.uv_offset, gi.flags, gi.uv_scale);
	const float2 t = uv0 * (1.0f - bary.x - bary.y) + uv1 * bary.x + uv2 * bary.y;
	return tex.SampleLevel(g_smp_linear, t, 0).a >= gi.alpha_ref;
}

// World geometric normal (flipped toward the incoming ray) and GeomInfo flags at a triangle hit
bool rt_hit_geom_normal(uint instance_id, uint geom_index, uint prim, float3x4 obj_to_world, float3 ray_dir,
                        out float3 out_normal, out uint out_flags)
{
	out_normal = -ray_dir;
	out_flags = 0u;
	GeomInfo gi;
	if (!rt_lookup_geom(instance_id, geom_index, gi))
		return false;

	out_flags = gi.flags;
	if (gi.pos_vb == 0xFFFFFFFFu || gi.ib == 0xFFFFFFFFu)
		return false;

	ByteAddressBuffer ib = ResourceDescriptorHeap[gi.ib];
	const uint3 i = rt_load_tri_indices(ib, gi.ib_offset, prim);
	ByteAddressBuffer pvb = ResourceDescriptorHeap[gi.pos_vb];
	const float3 p0 = asfloat(pvb.Load3(gi.pos_vb_offset + i.x * gi.pos_stride + gi.pos_offset));
	const float3 p1 = asfloat(pvb.Load3(gi.pos_vb_offset + i.y * gi.pos_stride + gi.pos_offset));
	const float3 p2 = asfloat(pvb.Load3(gi.pos_vb_offset + i.z * gi.pos_stride + gi.pos_offset));
	const float3 w0 = mul(obj_to_world, float4(p0, 1.0f));
	const float3 w1 = mul(obj_to_world, float4(p1, 1.0f));
	const float3 w2 = mul(obj_to_world, float4(p2, 1.0f));
	float3 ng = cross(w1 - w0, w2 - w0);
	const float len2 = dot(ng, ng);
	ng = (len2 > 1e-18f) ? (ng * rsqrt(len2)) : -ray_dir;
	// Always face the incoming ray: X-Ray duplicates double-sided triangles with reversed winding
	if (dot(ng, ray_dir) > 0.0f)
		ng = -ng;
	out_normal = ng;
	return true;
}

// Sample material albedo, world geometric normal and UV at committed triangle hit
// RTX: cone_width > 0 (world width of the ray footprint at the hit, ray cones) picks the mip of the base and bump
// textures from the triangle's texel density (Akenine-Moller et al. 2019, simplified); 0 keeps mip 0 (GI, probes)
bool rt_hit_surface(uint instance_id, uint geom_index, uint prim, float2 bary, float3x4 obj_to_world, float3 ray_dir, out HitSurface surf,
                    float cone_width = 0.0f)
{
	surf = (HitSurface)0;
	GeomInfo gi;
	if (!rt_lookup_geom(instance_id, geom_index, gi))
		return false;

	surf.flags = gi.flags;
	surf.tex = gi.tex;
	surf.hit_inst = instance_id;
	surf.hit_geom = geom_index;

	ByteAddressBuffer ib = ResourceDescriptorHeap[gi.ib];
	const uint3 i = rt_load_tri_indices(ib, gi.ib_offset, prim);

	float3 ng;
	uint dummy_flags;
	rt_hit_geom_normal(instance_id, geom_index, prim, obj_to_world, ray_dir, ng, dummy_flags);
	surf.normal = ng;

	if ((gi.flags & kGeomHasMat) == 0u || gi.tex == 0xFFFFFFFFu || gi.vb == 0xFFFFFFFFu)
		return false;

	ByteAddressBuffer vb = ResourceDescriptorHeap[gi.vb];
	Texture2D<float4> tex = ResourceDescriptorHeap[gi.tex];

	const float2 uv0 = rt_load_uv(vb, gi.vb_offset + i.x * gi.stride + gi.uv_offset, gi.flags, gi.uv_scale);
	const float2 uv1 = rt_load_uv(vb, gi.vb_offset + i.y * gi.stride + gi.uv_offset, gi.flags, gi.uv_scale);
	const float2 uv2 = rt_load_uv(vb, gi.vb_offset + i.z * gi.stride + gi.uv_offset, gi.flags, gi.uv_scale);
	surf.uv = uv0 * (1.0f - bary.x - bary.y) + uv1 * bary.x + uv2 * bary.y;

	float lod = 0.0f;
	if (cone_width > 0.0f)
	{
		ByteAddressBuffer pvb = ResourceDescriptorHeap[gi.pos_vb];
		const float3 w0 = mul(obj_to_world, float4(asfloat(pvb.Load3(gi.pos_vb_offset + i.x * gi.pos_stride + gi.pos_offset)), 1.0f));
		const float3 w1 = mul(obj_to_world, float4(asfloat(pvb.Load3(gi.pos_vb_offset + i.y * gi.pos_stride + gi.pos_offset)), 1.0f));
		const float3 w2 = mul(obj_to_world, float4(asfloat(pvb.Load3(gi.pos_vb_offset + i.z * gi.pos_stride + gi.pos_offset)), 1.0f));
		const float world_a = length(cross(w1 - w0, w2 - w0));
		const float2 e1 = uv1 - uv0, e2 = uv2 - uv0;
		const float uv_a = abs(e1.x * e2.y - e1.y * e2.x);
		uint tw, th, mips;
		tex.GetDimensions(0, tw, th, mips);
		const float cos_t = max(abs(dot(ray_dir, ng)), 0.25f);
		const float texels = cone_width * sqrt(uv_a / max(world_a, 1e-12f)) * sqrt(float(tw) * float(th)) / cos_t;
		lod = clamp(log2(max(texels, 1e-6f)), 0.0f, float(max(mips, 1u) - 1u));
	}

	float3 albedo_srgb = tex.SampleLevel(g_smp_linear, surf.uv, lod).rgb;
	const uint cls = (gi.flags >> 16u) & 255u;
	if (g_mat_enabled != 0u && cls > 0u && cls < 11u)
		surf.detail = dot(albedo_srgb - tex.SampleLevel(g_smp_linear, surf.uv, lod + 3.0f).rgb, float3(.2126f, .7152f, .0722f));
	if ((gi.flags & kGeomTerrain) != 0u)
	{
		// deffer_terrain_*: colour = (sum of mask-weighted detail colours) * colour map * 2; the detail textures are tiled finely,
		// so their average colour (the last mip) stands in for them
		const uint i_mask = gi.pad & 0xFFFFu, i_r = gi.pad >> 16, i_g = gi.mat_id & 0xFFFFu, i_b = gi.mat_id >> 16, i_a = asuint(gi.alpha_ref);
		Texture2D<float4> t_mask = ResourceDescriptorHeap[i_mask];
		Texture2D<float4> t_r = ResourceDescriptorHeap[i_r];
		Texture2D<float4> t_g = ResourceDescriptorHeap[i_g];
		Texture2D<float4> t_b = ResourceDescriptorHeap[i_b];
		Texture2D<float4> t_a = ResourceDescriptorHeap[i_a];
		float4 w = t_mask.SampleLevel(g_smp_linear, surf.uv, 0);
		w /= max(dot(w, 1.0f), 1e-4f);
		const float3 det = t_r.SampleLevel(g_smp_linear, 0.5f, 12.0f).rgb * w.x + t_g.SampleLevel(g_smp_linear, 0.5f, 12.0f).rgb * w.y +
		                   t_b.SampleLevel(g_smp_linear, 0.5f, 12.0f).rgb * w.z + t_a.SampleLevel(g_smp_linear, 0.5f, 12.0f).rgb * w.w;
		albedo_srgb = saturate(det * albedo_srgb * 2.0f);
	}
	surf.albedo = rt_srgb_to_linear(albedo_srgb);
	surf.albedo_srgb = albedo_srgb;
	surf.xmtl = ((gi.flags & kGeomHasXmtl) != 0u) ? asfloat(gi.mat_id) : -1.0f;
	surf.gloss = -1.0f;
	if ((gi.flags & kGeomHasBump) != 0u)
	{
		Texture2D<float4> bump = ResourceDescriptorHeap[gi.pad];
		uint bw, bh, bmips;
		bump.GetDimensions(0, bw, bh, bmips);
		uint tw, th, tmips;
		tex.GetDimensions(0, tw, th, tmips);
		// same footprint in texels of the bump texture (it may differ in size from the base)
		const float blod = (cone_width > 0.0f) ? clamp(lod + 0.5f * log2(float(bw) * float(bh) / max(float(tw) * float(th), 1.0f)), 0.0f, float(max(bmips, 1u) - 1u)) : 0.0f;
		surf.gloss = saturate(bump.SampleLevel(g_smp_linear, surf.uv, blod).r);
	}
	if ((gi.flags & kGeomEmissive) != 0u && (g_light_grid_active & 2u) != 0u && g_emissive_scale > 0.0f)
	{
		const float mult = ((gi.flags & kGeomEmissivePda) != 0u) ? max(g_emissive_pda, 0.0f) : 16.0f;
		const float3 em_col = ((gi.flags & kGeomEmissiveWhite) != 0u) ? 1.0f : surf.albedo;
		surf.emission = em_col * (mult * g_emissive_scale);
	}
	surf.valid = true;
	return true;
}

// Sky radiance on miss for camera/debug view and reflections (linear HDR, matching sky2.ps pre-tonemap units)
float3 rt_sky_radiance(float3 dir)
{
	float s, c;
	sincos(-g_sky_rotation, s, c);
	const float3 rdir = float3(dir.x * c + dir.z * s, dir.y, -dir.x * s + dir.z * c);
	float3 s0 = 0.0f;
	float3 s1 = 0.0f;
	if (g_sky0_srv != 0xFFFFFFFFu)
	{
		TextureCube<float4> sky0 = ResourceDescriptorHeap[g_sky0_srv];
		s0 = sky0.SampleLevel(g_smp_linear, rdir, 0).rgb;
	}
	if (g_sky1_srv != 0xFFFFFFFFu)
	{
		TextureCube<float4> sky1 = ResourceDescriptorHeap[g_sky1_srv];
		s1 = sky1.SampleLevel(g_smp_linear, rdir, 0).rgb;
	}
	else
	{
		s1 = s0;
	}
	return rt_srgb_to_linear(lerp(s0, s1, g_env_weight) * g_sky_tint);
}

// RTX: the visible sky (the sky texture sky2.ps draws) in a direction, blurred to a mip, as Atmospherics samples
// it for its fog (combine_1.ps get_fog_color: cube-normalized, y remapped to the skybox geometry). gain: sky_color scale
// (1 = as drawn, with sky2's 1.525). The GI rays read this, not the ambient cubemap: RTXPT step 2 samples the
// environment map itself on a miss; GAMMA's ambient cubemap was made bright to stand in for the bounce the raster lacks.
float3 rt_sky_visible(float3 dir, float mip, float gain)
{
	if (g_is_underground != 0u)
		return g_amb_color_lin * 0.25f;
	float s, c;
	sincos(-g_sky_rotation, s, c);
	float3 t = float3(dir.x * c + dir.z * s, max(dir.y, 0.0f), -dir.x * s + dir.z * c);
	const float3 a = abs(t);
	t /= max(max(a.x, max(a.y, a.z)), 1e-4f);
	t.y = t.y * 2.0f - 1.0f;
	float3 s0 = 0.0f, s1 = 0.0f;
	if (g_sky0_srv != 0xFFFFFFFFu)
	{
		TextureCube<float4> sky0 = ResourceDescriptorHeap[g_sky0_srv];
		s0 = sky0.SampleLevel(g_smp_linear, t, mip).rgb;
	}
	s1 = s0;
	if (g_sky1_srv != 0xFFFFFFFFu)
	{
		TextureCube<float4> sky1 = ResourceDescriptorHeap[g_sky1_srv];
		s1 = sky1.SampleLevel(g_smp_linear, t, mip).rgb;
	}
	return rt_srgb_to_linear(lerp(s0, s1, g_env_weight) * g_sky_tint * gain);
}

// RTX: CIE standard overcast sky shape, L(z) = Lz (1 + 2z) / 3, normalized so a horizontal plane under the open
// sky gets the same irradiance as from the uniform sky: (3/7)(1 + 2z). g_sky_cie 0 = as before, 1 = full CIE overcast.
float rt_sky_cie_weight(float3 dir)
{
	return lerp(1.0f, (3.0f / 7.0f) * (1.0f + 2.0f * saturate(dir.y)), saturate(g_sky_cie));
}

// Sky illumination along a probe ray miss (uses prefiltered env cubemaps + hemi scale matching hmodel.h)
float3 rt_sky_probe_radiance(float3 dir)
{
	float3 e0 = 0.0f;
	float3 e1 = 0.0f;
	const float mip = 2.0f;
	if (g_env0_srv != 0xFFFFFFFFu)
	{
		TextureCube<float4> env0 = ResourceDescriptorHeap[g_env0_srv];
		e0 = env0.SampleLevel(g_smp_linear, dir, mip).rgb;
	}
	if (g_env1_srv != 0xFFFFFFFFu)
	{
		TextureCube<float4> env1 = ResourceDescriptorHeap[g_env1_srv];
		e1 = env1.SampleLevel(g_smp_linear, dir, mip).rgb;
	}
	else
	{
		e1 = e0;
	}
	return rt_srgb_to_linear(lerp(e0, e1, g_env_weight)) * g_env_color_lin;
}

// Sky hemisphere irradiance at hit point (linear HDR, matching Atmospherics hmodel.h)
float3 rt_sky_irradiance(float3 N, bool include_hemi = true)
{
	if (!include_hemi)
		return 0.0f;
	const float eps = 0.001f;
	const float3 n2 = N * N;
	const float cube_mip = 5.0f;
	float3 e0d = 0.0f;
	float3 e1d = 0.0f;
	if (g_env0_srv != 0xFFFFFFFFu)
	{
		TextureCube<float4> env0 = ResourceDescriptorHeap[g_env0_srv];
		e0d += n2.x * env0.SampleLevel(g_smp_linear, float3(N.x, eps, eps), cube_mip).rgb;
		e0d += n2.y * env0.SampleLevel(g_smp_linear, float3(eps, N.y, eps), cube_mip).rgb;
		e0d += n2.z * env0.SampleLevel(g_smp_linear, float3(eps, eps, N.z), cube_mip).rgb;
	}
	if (g_env1_srv != 0xFFFFFFFFu)
	{
		TextureCube<float4> env1 = ResourceDescriptorHeap[g_env1_srv];
		e1d += n2.x * env1.SampleLevel(g_smp_linear, float3(N.x, eps, eps), cube_mip).rgb;
		e1d += n2.y * env1.SampleLevel(g_smp_linear, float3(eps, N.y, eps), cube_mip).rgb;
		e1d += n2.z * env1.SampleLevel(g_smp_linear, float3(eps, eps, N.z), cube_mip).rgb;
	}
	else
	{
		e1d = e0d;
	}
	const float3 env_d = rt_srgb_to_linear(lerp(e0d, e1d, g_env_weight));
	return env_d * g_env_color_lin + g_amb_color_lin;
}

// RTX: probe atlases store irradiance^(1/5); return irradiance^(1/2) for blending (squared after the sum)
float3 rt_gi_decode_half(float3 enc)
{
	const float3 e = max(enc, 0.0f);
	const float3 e2 = e * e;
	return e2 * sqrt(e); // e^2.5
}

// RTX: weight of the fine cascade at a point. The fade region is centred on the camera (continuous), not on the
// snapped grid origin, and tightened by one cell: when a plane of probes leapfrogs, points near the edge do not jump
// from the coarse to the fine cascade in one frame (Majercik et al. 2021, 7.4, figure 13)
float rt_gi_cascade_blend(float3 world_pos, float3 cam, int3 dims, float spacing)
{
	// RTX: full coverage up to one cell inside the volume, fade over one cell. The first version faded over 1.5
	// cells from dims/2 - 1.5: vertically (9 probes) only +-1.5 m around the eyes were fine-cascade-only, and ceilings
	// a little higher took the coarse cascade, whose probes outside the house light the room (leak seen from a door)
	const float3 half_ext = (float3(dims - 1) * 0.5f - 1.0f) * spacing;
	const float3 edge = (half_ext - abs(world_pos - cam)) / max(spacing, 0.1f);
	return saturate(min(edge.x, min(edge.y, edge.z)));
}

// Sample indirect irradiance from a single DDGI cascade with Chebyshev visibility weights
float3 rt_gi_sample_cascade(float3 world_pos, float3 biased_pos, float3 normal, int3 origin, int3 dims,
                            uint base_probe, float spacing, out float out_weight)
{
	out_weight = 0.0f;
	if (g_gi_irr_srv == 0xFFFFFFFFu || g_gi_dist_srv == 0xFFFFFFFFu || g_gi_state_srv == 0xFFFFFFFFu)
		return 0.0f;

	Texture2D<float4> irr_tex = ResourceDescriptorHeap[g_gi_irr_srv];
	Texture2D<float2> dist_tex = ResourceDescriptorHeap[g_gi_dist_srv];
	Texture2D<float4> state_tex = ResourceDescriptorHeap[g_gi_state_srv];

	const int3 min_cell = origin - dims / 2;
	const float3 rel = biased_pos / spacing - float3(min_cell);
	const int3 base_cell = clamp(int3(floor(rel)), int3(0, 0, 0), dims - int3(2, 2, 2));
	const float3 alpha = saturate(rel - float3(base_cell));

	float3 sum_irr = 0.0f;
	float sum_w = 0.0f;
	float3 fb_irr = 0.0f;
	float fb_w = 0.0f;
	float conf = 0.0f;

	[unroll] for (uint ci = 0u; ci < 8u; ++ci)
	{
		const int3 off = int3(int(ci & 1u), int((ci >> 1) & 1u), int((ci >> 2) & 1u));
		const int3 grid_coord = base_cell + off;
		const int3 world_cell = min_cell + grid_coord;
		const uint pid = rt_gi_probe_id(world_cell, dims, base_probe);

		const float4 st = state_tex.Load(int3(int(pid & 63u), int(pid >> 6), 0));
		const float3 trilin = max(lerp(1.0f - alpha, alpha, float3(off)), 0.001f);
		const float trilin_w = trilin.x * trilin.y * trilin.z;
		const float live = saturate(st.w / (kGIBackfaceLimit - kGIBackfaceFull));
		conf += trilin_w * live; // RTX: trilinear share of live probes, continuous in space
		if (st.w <= 0.0f)
			continue; // disabled probe inside solid geometry

		const float3 probe_pos = float3(world_cell) * spacing + st.xyz;
		const float3 dir_unbiased = normalize(probe_pos - world_pos);
		const float w_dir = saturate((dot(dir_unbiased, normal) + 1.0f) * 0.5f);
		float w = (w_dir * w_dir) + 0.2f; // wrap shading, as in RTXGI

		const float3 to_probe = probe_pos - biased_pos;
		const float dist = length(to_probe);
		const float3 probe_to_pt = -to_probe / max(dist, 1e-4f);
		const float2 moments = dist_tex.SampleLevel(g_smp_linear, rt_gi_atlas_uv(pid, probe_to_pt, kGIDistRes), 0).xy;
		if (dist > moments.x)
		{
			const float variance = max(abs(moments.y - moments.x * moments.x), 0.015f);
			const float diff = dist - moments.x;
			const float cheb = variance / (variance + diff * diff);
			w *= max(cheb * cheb * cheb, 0.05f); // RTXGI: occluded probes keep a small weight
		}

		const float crush = 0.2f;
		w = max(w, 1e-6f);
		if (w < crush)
			w *= (w * w) / (crush * crush);
		w *= live;

		// RTX: decode each probe to gamma 2 before blending (Majercik et al. 2021, Listing 2). Blending the gamma-5
		// encoded values pulled every cage towards its darkest probe, so one dark probe darkened the whole cell.
		const float3 irr_enc = rt_gi_decode_half(irr_tex.SampleLevel(g_smp_linear, rt_gi_atlas_uv(pid, normal, kGIIrrRes), 0).rgb);

		if (trilin_w > 0.0f)
		{
			fb_irr += irr_enc * trilin_w;
			fb_w += trilin_w;
		}
		const float final_w = w * trilin_w;
		if (final_w > 1e-6f)
		{
			sum_irr += irr_enc * final_w;
			sum_w += final_w;
		}
	}

	// RTX: the trilinear-only fallback is mixed in with a tiny weight instead of switched to, so a cage whose probes
	// all fail the visibility test no longer jumps to another value at the cell border
	const float tot_w = sum_w + fb_w * 1e-4f;
	if (tot_w <= 1e-8f)
		return 0.0f;
	out_weight = conf;
	const float3 g2 = (sum_irr + fb_irr * 1e-4f) / tot_w;
	return g2 * g2;
}

// Public DDGI irradiance lookup (shared by debug_view 9, secondary rays, and combine_1)
float3 rt_gi_irradiance(float3 world_pos, float3 normal, float3 view_dir)
{
	if (g_gi_enabled == 0u)
		return 0.0f;

	const float blend0 = rt_gi_cascade_blend(world_pos, g_gi_cam, kGI0Dims, g_gi_spacing0);

	// surface bias, Majercik et al. 2021: (0.2 N + 0.8 V) * 0.75 * spacing * 0.3
	const float3 bdir = normal * 0.2f + view_dir * 0.8f;
	const float bias0 = 0.225f * g_gi_spacing0;
	const float bias1 = 0.225f * g_gi_spacing1;

	// RTX: cascades count by coverage times the share of live probes (see rtx_gi_sample_c in combine_1)
	float w0 = 0.0f;
	float3 irr0 = 0.0f;
	if (blend0 > 0.0f)
		irr0 = rt_gi_sample_cascade(world_pos, world_pos + bdir * bias0,
		                            normal, g_gi_origin0, kGI0Dims, kGI0Base, g_gi_spacing0, w0);
	const float c0 = blend0 * smoothstep(0.15f, 0.6f, w0);
	if (c0 >= 0.999f)
		return irr0 * g_gi_intensity;

	float w1 = 0.0f;
	const float3 irr1 = rt_gi_sample_cascade(world_pos, world_pos + bdir * bias1,
	                                         normal, g_gi_origin1, kGI1Dims, kGI1Base, g_gi_spacing1, w1);
	const float c1 = smoothstep(0.15f, 0.6f, w1);
	const float cov = c0 + (1.0f - c0) * c1;
	if (cov <= 1e-4f)
		return irr1 * g_gi_intensity; // no live probes around: whatever the coarse cage holds
	return (irr0 * c0 + irr1 * ((1.0f - c0) * c1)) / cov * g_gi_intensity;
}

// RTX: does an alpha-tested candidate stop a sun ray? Opaque texels of fences and such always do; a leaf or grass
// blade lets the sun through with probability rt_foliage_trans (stochastic per ray and leaf: the temporal filters of
// the shadow mask, the grid and the GI average it to a partial transmittance that drops with every leaf on the way)
uint rt_pcg(uint v)
{
	const uint state = v * 747796405u + 2891336453u;
	const uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
	return (word >> 22u) ^ word;
}

uint rt_pack_rgbe(float3 c)
{
	c = max(c, 0.0f);
	const float mx = max(c.r, max(c.g, c.b));
	if (mx < 1e-12f)
		return 0u;
	float exp_f = 0.0f;
	frexp(mx, exp_f);
	const int exp_i = clamp(int(exp_f), -127, 127);
	const float scale = 255.0f * exp2(float(-exp_i));
	const uint r = min(uint(c.r * scale + 0.5f), 255u);
	const uint g = min(uint(c.g * scale + 0.5f), 255u);
	const uint b = min(uint(c.b * scale + 0.5f), 255u);
	return r | (g << 8u) | (b << 16u) | (uint(exp_i + 128) << 24u);
}

float3 rt_unpack_rgbe(uint v)
{
	if (v == 0u)
		return 0.0f;
	const int exp_i = int((v >> 24u) & 255u) - 128;
	const float scale = exp2(float(exp_i)) * (1.0f / 255.0f);
	return float3(v & 255u, (v >> 8u) & 255u, (v >> 16u) & 255u) * scale;
}

// RTX: O(1) hash check whether (instance_id, geom_index) is an active ReSTIR area emitter
bool rt_is_active_area_emitter(uint instance_id, uint geom_index)
{
	if ((g_light_grid_active & 12u) != 12u || g_area_hash_srv == 0xFFFFFFFFu || g_area_count == 0u)
		return false;
	StructuredBuffer<uint2> tbl = ResourceDescriptorHeap[g_area_hash_srv];
	uint h = (instance_id * 73856093u ^ geom_index * 19349663u) & 511u;
	[unroll]
	for (uint p = 0u; p < 8u; ++p)
	{
		const uint2 kv = tbl[g_area_hash_base + ((h + p) & 511u)];
		if (kv.x == 0xFFFFFFFFu)
			return false;
		if (kv.x == instance_id && kv.y == geom_index)
			return true;
	}
	return false;
}

// RTX: uniformly sample a point on an emissive mesh emitter using its triangle-area CDF
bool rt_sample_area_emitter(uint emitter_idx, float3 hit_pos, float range, inout uint rng,
                            out float3 out_sample_pos, out float3 out_to_l, out float out_dist, out float3 out_light_lin)
{
	out_sample_pos = 0.0f;
	out_to_l = float3(0.0f, 1.0f, 0.0f);
	out_dist = 0.0f;
	out_light_lin = 0.0f;
	if ((g_light_grid_active & 4u) == 0u || g_area_emitters_srv == 0xFFFFFFFFu || g_emissive_scale <= 0.0f)
		return false;
	StructuredBuffer<AreaEmitterGPU> emitters = ResourceDescriptorHeap[g_area_emitters_srv];
	const AreaEmitterGPU ae = emitters[emitter_idx];
	if (ae.tri_count == 0u)
		return false;

	GeomInfo gi;
	if (ae.is_dyn != 0u)
	{
		if (g_dyn_geoms_srv == 0xFFFFFFFFu) return false;
		StructuredBuffer<GeomInfo> dgeoms = ResourceDescriptorHeap[g_dyn_geoms_srv];
		gi = dgeoms[ae.geom_idx];
	}
	else
	{
		gi = g_geoms[ae.geom_idx];
	}
	if ((gi.flags & kGeomHasMat) == 0u || gi.ib == 0xFFFFFFFFu || gi.vb == 0xFFFFFFFFu || gi.pos_vb == 0xFFFFFFFFu || gi.tex == 0xFFFFFFFFu)
		return false;

	rng = rt_pcg(rng + 17u);
	const float u0 = float(rng & 0xFFFFFFu) * (1.0f / 16777216.0f);
	uint tri = 0u;
	bool used_cdf = false;
	if (ae.cdf_offset != 0xFFFFFFFFu && g_area_cdf_srv != 0xFFFFFFFFu)
	{
		used_cdf = true;
		StructuredBuffer<float> cdf = ResourceDescriptorHeap[g_area_cdf_srv];
		uint lo = 0u;
		uint hi = ae.tri_count - 1u;
		[loop]
		while (lo < hi)
		{
			const uint mid = (lo + hi) >> 1u;
			if (cdf[ae.cdf_offset + mid] < u0)
				lo = mid + 1u;
			else
				hi = mid;
		}
		tri = lo;
	}
	else
	{
		tri = rng % ae.tri_count;
	}

	ByteAddressBuffer ib = ResourceDescriptorHeap[gi.ib];
	ByteAddressBuffer pvb = ResourceDescriptorHeap[gi.pos_vb];
	ByteAddressBuffer vb = ResourceDescriptorHeap[gi.vb];
	const uint3 idx = rt_load_tri_indices(ib, gi.ib_offset, tri);
	const float3 p0 = asfloat(pvb.Load3(gi.pos_vb_offset + idx.x * gi.pos_stride + gi.pos_offset));
	const float3 p1 = asfloat(pvb.Load3(gi.pos_vb_offset + idx.y * gi.pos_stride + gi.pos_offset));
	const float3 p2 = asfloat(pvb.Load3(gi.pos_vb_offset + idx.z * gi.pos_stride + gi.pos_offset));
	const float3x4 xf = float3x4(ae.xform_row0, ae.xform_row1, ae.xform_row2);
	const float3 w0 = mul(xf, float4(p0, 1.0f));
	const float3 w1 = mul(xf, float4(p1, 1.0f));
	const float3 w2 = mul(xf, float4(p2, 1.0f));

	rng = rt_pcg(rng + 31u);
	const float u1 = float(rng & 0xFFFFFFu) * (1.0f / 16777216.0f);
	rng = rt_pcg(rng + 53u);
	const float u2 = float(rng & 0xFFFFFFu) * (1.0f / 16777216.0f);
	const float sq = sqrt(u1);
	const float b0 = 1.0f - sq;
	const float b1 = sq * (1.0f - u2);
	const float b2 = sq * u2;
	out_sample_pos = w0 * b0 + w1 * b1 + w2 * b2;

	const float3 cr = cross(w1 - w0, w2 - w0);
	const float len2 = dot(cr, cr);
	if (len2 <= 1e-12f)
		return false;
	const float tri_area = 0.5f * sqrt(len2);
	const float3 e_n = cr * rsqrt(len2);
	const float area_pdf = used_cdf ? (1.0f / max(ae.total_area, 1e-5f)) : (1.0f / (float(ae.tri_count) * tri_area));

	const float3 d = out_sample_pos - hit_pos;
	const float dist2 = max(dot(d, d), 0.04f);
	out_dist = sqrt(dist2);
	out_to_l = d / out_dist;
	const float cos_e = ((gi.flags & kGeomTwoSided) != 0u) ? abs(dot(e_n, -out_to_l)) : max(dot(e_n, -out_to_l), 0.0f);
	if (cos_e <= 1e-4f)
		return false;

	const float r2 = dist2 / max(range * range, 1e-4f);
	float window = saturate(1.0f - r2 * r2);
	window *= window;
	if (window <= 1e-5f)
		return false;

	const float2 uv0 = rt_load_uv(vb, gi.vb_offset + idx.x * gi.stride + gi.uv_offset, gi.flags, gi.uv_scale);
	const float2 uv1 = rt_load_uv(vb, gi.vb_offset + idx.y * gi.stride + gi.uv_offset, gi.flags, gi.uv_scale);
	const float2 uv2 = rt_load_uv(vb, gi.vb_offset + idx.z * gi.stride + gi.uv_offset, gi.flags, gi.uv_scale);
	const float2 uv = uv0 * b0 + uv1 * b1 + uv2 * b2;
	Texture2D<float4> tex = ResourceDescriptorHeap[gi.tex];
	const float3 albedo_srgb = tex.SampleLevel(g_smp_linear, uv, 1.0f).rgb;
	const float3 albedo = rt_srgb_to_linear(albedo_srgb);
	const float mult = ((gi.flags & kGeomEmissivePda) != 0u) ? max(g_emissive_pda, 0.0f) : 16.0f;
	const float3 emit = (((gi.flags & kGeomEmissiveWhite) != 0u) ? 1.0f : albedo) * (mult * g_emissive_scale);
	// Light-unit irradiance / PI equivalent so diffuse matches cosine-hemisphere GI
	out_light_lin = emit * (cos_e * window / (RT_PI * dist2 * area_pdf));
	return any(out_light_lin > 1e-5f);
}

// RTX: DLSS Ray Reconstruction needs independent samples (Integration Guide 3.5: no screen-space dithering, no pattern
// shared across the screen). The passes' 8x8 Bayer strata were hidden by their own filters; RR kept them as diagonal
// streaks on the moving weapon. Under RR: white noise from a PCG hash of pixel, frame and pass.
bool rt_rr_white() { return (g_rr_flags & 1u) != 0u; }
float2 rt_white2(uint2 pix, uint frame, uint salt)
{
	const uint h = rt_pcg(pix.x ^ rt_pcg(pix.y ^ rt_pcg(frame * 0x9E3779B9u ^ salt)));
	return float2(h >> 8u, rt_pcg(h) >> 8u) * (1.0f / 16777216.0f);
}

// At most kFoliagePasses leaves per ray let it through; the next one stops it. That bounds the any-hit work of a ray
// through a crown (unbounded, a high rt_foliage_trans_k cost ~7 ms and made the frame time jump) and keeps dense
// crown cores dark, while the thin edges and single layers pass light.
static const uint kFoliagePasses = 2u;
// RTX: a weak medium exists independently of which lights are switched on.
static const float kFogClearAirSigma = 0.0003f;

// RTX: leaves and grass by the CPU's semantic flag; X-Ray also instances vehicles and props as trees
bool rt_is_foliage(uint flags)
{
	return (flags & (kGeomGrass | kGeomFlora)) != 0u;
}

// RTX: a foliage receiver uses self; other receivers use the caster's tree/grass share.
float rt_foliage_share(bool receiver_foliage, bool grass = false)
{
	const uint shift = receiver_foliage ? 20u : (grass ? 10u : 0u);
	return float((g_foliage_trans >> shift) & 1023u) * (1.f / 1023.f);
}

bool rt_shadow_blocks(uint instance_id, uint geom_index, uint prim, float2 bary, uint seed, inout uint passes, bool receiver_foliage = false)
{
	if (!rt_alpha_pass(instance_id, geom_index, prim, bary))
		return false;
	if (g_foliage_trans == 0u)
		return true;
	GeomInfo gi;
	if (!rt_lookup_geom(instance_id, geom_index, gi))
		return true;
	const bool leaf = rt_is_foliage(gi.flags);
	if (!leaf)
		return true;
	if (passes >= kFoliagePasses)
		return true;
	const float r = float(rt_pcg(seed ^ rt_pcg(prim * 2654435761u + geom_index * 97u + instance_id)) & 0xFFFFFFu) * (1.0f / 16777216.0f);
	if (r >= rt_foliage_share(receiver_foliage, (gi.flags & kGeomGrass) != 0u))
		return true;
	++passes;
	return false;
}

// Hard shadow visibility ray toward the sun from world_pos along surf normal
float rt_trace_sun_visibility(RaytracingAccelerationStructure scene, uint mask, float3 world_pos, float3 normal, bool receiver_foliage = false)
{
	RayDesc ray;
	ray.Origin = world_pos + normal * max(g_sun_shadow_bias, 0.02f);
	ray.Direction = g_to_sun;
	ray.TMin = 0.01f;
	ray.TMax = max(g_sun_max_dist, 100.0f);

	RayQuery<RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> sq;
	sq.TraceRayInline(scene, RAY_FLAG_NONE, mask, ray);
	const uint seed = asuint(world_pos.x) ^ rt_pcg(asuint(world_pos.y) ^ rt_pcg(asuint(world_pos.z) + g_env_frame));
	uint passes = 0u;
	while (sq.Proceed())
		if (rt_shadow_blocks(sq.CandidateInstanceID(), sq.CandidateGeometryIndex(), sq.CandidatePrimitiveIndex(), sq.CandidateTriangleBarycentrics(), seed, passes, receiver_foliage))
			sq.CommitNonOpaqueTriangleHit();
	return sq.CommittedStatus() == COMMITTED_TRIANGLE_HIT ? 0.0f : 1.0f;
}

bool rt_light_grid_cell(float3 world_pos, out uint offset, out uint count);

bool rt_emissive_near_lamp(float3 world_pos)
{
	if (g_gi_lights_count == 0u || g_gi_lights_srv == 0xFFFFFFFFu)
		return false;
	StructuredBuffer<GILight> lights = ResourceDescriptorHeap[g_gi_lights_srv];
	uint off = 0u, cnt = 0u;
	if (rt_light_grid_cell(world_pos, off, cnt))
	{
		StructuredBuffer<uint> indices = ResourceDescriptorHeap[g_light_grid_indices_srv];
		for (uint k = 0u; k < cnt; ++k)
		{
			const GILight L = lights[g_gi_lights_base + indices[off + k]];
			if ((L.flags & kLightFlagArea) != 0u || L.player != 0u)
				continue;
			const float3 d = L.pos - world_pos;
			const float r = max(L.exclude, 0.9f);
			if (dot(d, d) <= r * r)
				return true;
		}
		return false;
	}
	if ((g_light_grid_active & 1u) != 0u)
		return false;
	const uint n = min(g_gi_lights_count, 64u);
	for (uint i = 0u; i < n; ++i)
	{
		const GILight L = lights[g_gi_lights_base + i];
		if ((L.flags & kLightFlagArea) != 0u || L.player != 0u)
			continue;
		const float3 d = L.pos - world_pos;
		const float r = max(L.exclude, 0.9f);
		if (dot(d, d) <= r * r)
			return true;
	}
	return false;
}

// Outgoing diffuse radiance at hit point: direct sun + optional sky irradiance + indirect GI + emission
float3 rt_shade_hit(HitSurface surf, float3 world_pos, float3 indirect, RaytracingAccelerationStructure scene, uint mask, bool include_sky = true)
{
	const float ndotl = saturate(dot(surf.normal, g_to_sun));
	float vis = 0.0f;
	if (ndotl > 0.0f)
		vis = rt_trace_sun_visibility(scene, mask, world_pos, surf.normal, rt_is_foliage(surf.flags));
	float3 direct = g_sun_color_lin * (ndotl * vis);
	// RTX: leaves and grass blades are thin: sun on the far side shines through them (the raster ambient hid this
	// by lighting foliage from baked hemi values, so crowns and undergrowth came out too dark in the GI)
	if ((surf.flags & kGeomTwoSided) != 0u && rt_is_foliage(surf.flags))
	{
		const float ndotl_back = saturate(dot(-surf.normal, g_to_sun));
		if (ndotl_back > 0.0f)
			direct += g_sun_color_lin * (ndotl_back * (g_foliage_trans != 0u ? rt_foliage_share(true) : kFoliageTransmission) * rt_trace_sun_visibility(scene, mask, world_pos, -surf.normal, rt_is_foliage(surf.flags)));
	}
	const float3 sky = rt_sky_irradiance(surf.normal, include_sky);
	float3 emit = surf.emission;
	if (any(emit > 0.0f) && rt_emissive_near_lamp(world_pos))
		emit = 0.0f;
	return emit + surf.albedo * (direct + sky + indirect);
}

// RTX: unshadowed irradiance of one local light at a point (attenuation of Atmospherics plight_local_att)
float rt_local_light_att(GILight L, float3 world_pos, out float3 to_l, out float dist)
{
	const float3 d = L.pos - world_pos;
	const float rsqr = max(dot(d, d), 0.0025f);
	dist = sqrt(rsqr);
	to_l = d / dist;
	const float r2 = rsqr * L.range_rsq;
	float window = saturate(1.0f - r2 * r2);
	window *= window;
	float att = window / (1.0f + r2 * 4.0f);
	if (L.cos_half > -1.5f)
		att *= smoothstep(L.cos_full, L.cos_half, dot(-to_l, L.dir));
	return att;
}

float3 rt_local_light_irr(GILight L, float3 world_pos, float3 normal, out float3 to_l, out float dist)
{
	const float att = rt_local_light_att(L, world_pos, to_l, dist);
	const float ndotl = saturate(dot(normal, to_l));
	return rt_srgb_to_linear(L.color) * (att * ndotl);
}

// RTX: lookup cell in the world-space light grid around the camera
bool rt_light_grid_cell(float3 world_pos, out uint offset, out uint count)
{
	offset = 0u;
	count = 0u;
	if ((g_light_grid_active & 1u) == 0u || g_light_grid_counts_srv == 0xFFFFFFFFu ||
	    g_light_grid_offsets_srv == 0xFFFFFFFFu || g_light_grid_indices_srv == 0xFFFFFFFFu)
		return false;
	const int3 c = int3(floor((world_pos - g_light_grid_origin) / g_light_grid_cell));
	if (any(c < 0) || any(c >= int3(g_light_grid_dims)))
		return false;
	const uint cell = (uint(c.y) * g_light_grid_dims.z + uint(c.z)) * g_light_grid_dims.x + uint(c.x);
	StructuredBuffer<uint> counts = ResourceDescriptorHeap[g_light_grid_counts_srv];
	StructuredBuffer<uint> offsets = ResourceDescriptorHeap[g_light_grid_offsets_srv];
	count = counts[cell];
	offset = offsets[cell];
	return count > 0u;
}

float3 rt_ggx_spec(float3 N, float3 V, float3 L, float rough, float3 f0);

// RTX: direct light of the local lights at a secondary hit (probe rays, reflections).
// Under rt_lights_grid 1: RIS over candidates in the light grid cell + optional GGX specular with the same pdf (C14).
void rt_local_lights_eval(HitSurface surf, float3 world_pos, float3 view_dir, RaytracingAccelerationStructure scene,
                          uint mask, float rnd, bool do_spec, float rough, float3 f0,
                          out float3 out_diff, out float3 out_spec)
{
	out_diff = 0.0f;
	out_spec = 0.0f;
	if (g_gi_lights_scale == 0.f || g_gi_lights_count == 0u || g_gi_lights_srv == 0xFFFFFFFFu)
		return;
	StructuredBuffer<GILight> lights = ResourceDescriptorHeap[g_gi_lights_srv];

	if ((g_light_grid_active & 1u) != 0u)
	{
		uint off = 0u, cnt = 0u;
		if (!rt_light_grid_cell(world_pos, off, cnt))
			return;
		StructuredBuffer<uint> indices = ResourceDescriptorHeap[g_light_grid_indices_srv];
		const uint M = min(cnt, 16u);
		const bool subsample = cnt > 16u;
		uint rng = rt_pcg(asuint(rnd) ^ asuint(world_pos.x) ^ rt_pcg(asuint(world_pos.y) ^ g_env_frame));
		float w_sum = 0.0f;
		float sel_w = 0.0f;
		uint sel_idx = 0u;
		float3 sel_tl = 0.0f;
		float sel_dl = 0.0f;
		float sel_att = 0.0f;
		bool has_sel = false;

		for (uint i = 0u; i < M; ++i)
		{
			uint pick = i;
			if (subsample)
			{
				rng = rt_pcg(rng);
				pick = rng % cnt;
			}
			const uint li = indices[off + pick];
			const GILight L = lights[g_gi_lights_base + li];
			if (L.gi_enabled == 0u || (L.flags & kLightFlagArea) != 0u)
				continue;
			float3 tl; float dl;
			const float att = rt_local_light_att(L, world_pos, tl, dl);
			if (att <= 1e-6f)
				continue;
			const float ndotl = saturate(dot(surf.normal, tl));
			const float3 lcol = rt_srgb_to_linear(L.color) * att;
			float3 est = lcol * ndotl;
			if (do_spec)
				est += rt_ggx_spec(surf.normal, view_dir, tl, rough, f0) * lcol;
			const float w = dot(est, float3(0.3f, 0.6f, 0.1f));
			if (w <= 0.0f)
				continue;
			w_sum += w;
			rng = rt_pcg(rng + 131u);
			const float u = float(rng & 0xFFFFFFu) * (1.0f / 16777216.0f);
			if (u * w_sum <= w)
			{
				sel_w = w;
				sel_idx = li;
				sel_tl = tl;
				sel_dl = dl;
				sel_att = att;
				has_sel = true;
			}
		}
		if (!has_sel || w_sum <= 1e-6f || sel_w <= 0.0f)
			return;
		const GILight sel = lights[g_gi_lights_base + sel_idx];
		RayDesc ray;
		ray.Origin = world_pos + surf.normal * 0.03f;
		ray.Direction = sel_tl;
		ray.TMin = 0.01f;
		ray.TMax = max(sel_dl - max(sel.exclude, 0.15f), 0.02f);
		RayQuery<RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> q;
		q.TraceRayInline(scene, RAY_FLAG_NONE, mask, ray);
		while (q.Proceed())
			if (rt_alpha_pass(q.CandidateInstanceID(), q.CandidateGeometryIndex(), q.CandidatePrimitiveIndex(), q.CandidateTriangleBarycentrics()))
				q.CommitNonOpaqueTriangleHit();
		if (q.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
			return;

		const float inv_pdf = (w_sum / sel_w) * (subsample ? (float(cnt) / float(M)) : 1.0f);
		const float3 light_lin = rt_srgb_to_linear(sel.color) * (sel_att * inv_pdf * g_gi_lights_scale);
		out_diff = light_lin * saturate(dot(surf.normal, sel_tl));
		if (do_spec)
			out_spec = rt_ggx_spec(surf.normal, view_dir, sel_tl, rough, f0) * light_lin;
		return;
	}

	float total = 0.0f;
	const uint n = min(g_gi_lights_count, 64u);
	for (uint i = 0u; i < n; ++i)
	{
		float3 tl; float dl;
		if (lights[g_gi_lights_base + i].gi_enabled == 0u) continue;
		total += dot(rt_local_light_irr(lights[g_gi_lights_base + i], world_pos, surf.normal, tl, dl), float3(0.3f, 0.6f, 0.1f));
	}
	if (total <= 1e-5f)
		return;
	float target = rnd * total;
	for (uint j = 0u; j < n; ++j)
	{
		const GILight L = lights[g_gi_lights_base + j];
		if (L.gi_enabled == 0u) continue;
		float3 tl; float dl;
		const float3 irr = rt_local_light_irr(L, world_pos, surf.normal, tl, dl);
		const float w = dot(irr, float3(0.3f, 0.6f, 0.1f));
		if (w <= 0.0f)
			continue;
		target -= w;
		if (target > 0.0f && j + 1u < n)
			continue;
		RayDesc ray;
		ray.Origin = world_pos + surf.normal * 0.03f;
		ray.Direction = tl;
		ray.TMin = 0.01f;
		ray.TMax = max(dl - 0.2f, 0.02f); // stop short of the fixture around the light
		RayQuery<RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> q;
		q.TraceRayInline(scene, RAY_FLAG_NONE, mask, ray);
		while (q.Proceed())
			if (rt_alpha_pass(q.CandidateInstanceID(), q.CandidateGeometryIndex(), q.CandidatePrimitiveIndex(), q.CandidateTriangleBarycentrics()))
				q.CommitNonOpaqueTriangleHit();
		if (q.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
			return;
		out_diff = irr * (total / w) * g_gi_lights_scale;
		return;
	}
}

float3 rt_local_lights(HitSurface surf, float3 world_pos, RaytracingAccelerationStructure scene, uint mask, float rnd)
{
	float3 diff, spec;
	rt_local_lights_eval(surf, world_pos, 0.0f, scene, mask, rnd, false, 1.0f, 0.04f, diff, spec);
	return diff;
}

float rt_hash_float(float3 p, uint salt)
{
	uint3 v = asuint(p) ^ uint3(salt * 747796405u, salt * 2891336453u, salt * 277803737u);
	v = v * 1664525u + 1013904223u;
	v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y;
	v ^= v >> 16u;
	return float(v.x & 0xFFFFFFu) * (1.0f / 16777216.0f);
}

// Local light direct illumination at reflection hit points
float3 rt_eval_refl_local_lights(HitSurface surf, float3 world_pos, RaytracingAccelerationStructure scene, uint mask)
{
	return rt_local_lights(surf, world_pos, scene, mask, rt_hash_float(world_pos, g_env_frame));
}

// Decode packed G-buffer material ID from s_position.w (matches GAMMA gbuffer_stage.h)
float rt_unpack_mtl(float mtl_hemi)
{
	const uint packed = asuint(mtl_hemi);
	const uint packed_mtl = ((packed >> 21u) & 15u) + (((packed & 0x80000000u) == 0u) ? 0u : 16u);
	return float(packed_mtl) * (1.0f / 31.0f) * 1.333333333f;
}

float rt_gloss_curve_split(float gloss, float g, float p)
{
	gloss = saturate(gloss);
	const bool lo = (gloss < p);
	const float u_lo = gloss / max(p, 1e-4f);
	const float u_hi = (gloss - p) / max(1.0f - p, 1e-4f);
	const float base = lo ? max(u_lo, 1e-6f) : max(1.0f - u_hi, 1e-6f);
	const float t = pow(base, g);
	return lo ? (p * t) : (p + (1.0f - p) * (1.0f - t));
}

// RTX: Atmospherics calc_char_params (pbr_brdf_character.h) without the metalsgloss / luminance gates: roughness
// from the region tables blended by material ID, the region's dielectric F0 and the metalness ramp of Phong..Metal
void rt_char_params(float g_pbr, float mtl, float rough_pow, out float rough, out float f0_base, out float metal_ramp)
{
	const float t = (mtl - 0.086022f) / 1.032258f * 4.0f;
	const int seg = clamp(int(t), 0, 3);
	const float fr = t - float(seg);
	const float blend = saturate(abs(fr - 0.5f) * 2.0f);
	const int rA = seg;
	const int rB = (fr < 0.5f) ? max(0, seg - 1) : min(3, seg + 1);
	const float lo_tbl[4] = { 0.90f, 0.65f, 0.60f, 0.85f };
	const float hi_tbl[4] = { 0.40f, 0.17f, 0.20f, 0.05f };
	const float fl_tbl[4] = { 0.55f, 0.22f, 0.25f, 0.18f };
	const float f0_tbl[4] = { 0.020f, 0.045f, 0.040f, 0.040f };
	const float mm_tbl[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
	const float rough_raw = lerp(lerp(lo_tbl[rA], lo_tbl[rB], blend), lerp(hi_tbl[rA], hi_tbl[rB], blend), g_pbr);
	const float rough_fl = lerp(fl_tbl[rA], fl_tbl[rB], blend);
	rough = clamp(pow(clamp(rough_raw, 0.004f, 1.0f), rough_pow), max(rough_fl, 0.004f), 1.0f);
	f0_base = lerp(f0_tbl[rA], f0_tbl[rB], blend);
	metal_ramp = lerp(mm_tbl[rA], mm_tbl[rB], blend) * saturate(t - 2.0f);
}

struct RTReflSurf
{
	float rough;
	bool is_hud;
	bool skip;
};

// Decode GAMMA PBR roughness & surface type from G-buffer and apply world/HUD smoothness sliders (-1..1).
// Used solely to guide RT tracing cost/GGX spread; actual F0/Fresnel/energy/shading runs in hmodel.h.
RTReflSurf rt_eval_refl_surf(float gloss, float gb_w, bool mv_is_hud, float world_smooth, float wpn_smooth)
{
	RTReflSurf s;
	s.rough = 1.0f;
	s.skip = false;

	const float mtl = rt_unpack_mtl(gb_w);
	const bool m_terrain = abs(mtl - 1.333333f) <= 0.020f;
	const bool m_flora = (!m_terrain) && (abs(mtl - 1.161290f) <= 0.020f);
	s.is_hud = mv_is_hud || ((!m_terrain) && (!m_flora) && (mtl > 1.180f));

	if (m_flora)
	{
		s.skip = true;
		return s;
	}

	const float wet = saturate(g_wetness);
	float rough = 1.0f;
	if (s.is_hud)
	{
		const float slot = round((mtl / 1.333333f) * 31.0f);
		const float g_hud = rt_gloss_curve_split(gloss, 2.2f, 0.55f);
		const float rough_lo = (slot <= 28.0f) ? 0.90f : ((slot <= 29.0f) ? 0.65f : 0.58f);
		const float rough_hi = (slot <= 28.0f) ? 0.55f : ((slot <= 29.0f) ? 0.20f : 0.24f);
		const float rough_floor = (slot <= 28.0f) ? 0.50f : ((slot <= 29.0f) ? 0.20f : 0.17f);
		const float rough_pow = lerp(1.0f, 0.5f / max(0.05f, 1.0f - wet), 0.20f);
		rough = clamp(pow(max(0.001f, lerp(rough_lo, rough_hi, g_hud)), rough_pow), rough_floor, 1.0f);
	}
	else if (m_terrain)
	{
		const float g_pbr = rt_gloss_curve_split(gloss, 2.2f, 0.40f);
		const float rough_pow = 0.5f / max(0.05f, 1.0f - wet);
		const float puddle = smoothstep(0.22f, 0.52f, gloss);
		const float r_base = lerp(0.825f, 0.325f, g_pbr);
		rough = lerp(clamp(pow(max(0.001f, r_base), rough_pow), 0.30f, 1.0f), 0.04f, puddle);
	}
	else
	{
		const float g_pbr = rt_gloss_curve_split(gloss, 2.2f, 0.40f);
		const float rough_pow = 0.5f / max(0.05f, 1.0f - wet);
		float f0_unused, metal_unused;
		rt_char_params(g_pbr, mtl, rough_pow, rough, f0_unused, metal_unused);
	}

	const float k = s.is_hud ? wpn_smooth : world_smooth;
	rough = (k >= 0.0f) ? lerp(rough, 0.0f, k) : lerp(rough, 1.0f, -k);
	s.rough = clamp(rough, 0.004f, 1.0f);
	return s;
}

// RTX: material at a secondary (reflection) hit, from the legacy inputs as the raster Atmospherics 2.69 reads them
// : gloss from s_bump.r, xmaterial of the base texture, flora/terrain curves
struct RTMaterial
{
	float rough; // perceptual roughness
	float3 f0;
	float metal;
	uint kind;   // 0 world (char curves), 1 flora, 2 terrain, 3 world without bump (fallback gloss)
};

// Atmospherics apply_metal_f0: tame the chroma of the metal F0, lift its luminance (METAL_F0_* in pbr_settings.h)
float3 rt_apply_metal_f0(float3 f0_metal)
{
	const float3 luma_w = float3(0.2126f, 0.7152f, 0.0722f);
	const float lum = max(dot(f0_metal, luma_w), 1e-4f);
	const float3 dev = clamp((f0_metal - lum) / lum, -0.85f, 0.85f);
	float3 tamed = lum * (1.0f + dev);
	const float lum2 = max(dot(tamed, luma_w), 1e-4f);
	tamed *= min(lum2 * 2.72f, 0.95f) / lum2;
	tamed /= max(max(tamed.r, max(tamed.g, tamed.b)), 1.0f);
	return max(tamed, 0.0f);
}

RTMaterial rt_hit_material_032(HitSurface surf)
{
	RTMaterial m;
	m.metal = 0.0f;
	const float wet = saturate(g_wetness);
	const float rough_pow = 0.5f / max(0.001f, 1.0f - g_sun_spec); // Atmospherics: Ldynamic_color.w of combine_1
	const bool flora = rt_is_foliage(surf.flags);
	if (flora)
	{
		// pbr_brdf_flora.h; the leaf/blade gloss comes from ssfx_florafixes (not known here): a mid value
		const float g = rt_gloss_curve_split(surf.gloss >= 0.0f ? surf.gloss : 0.3f, 2.2f, 0.40f);
		m.rough = clamp(pow(max(0.001f, lerp(0.75f, 0.36f, g)), rough_pow), 0.35f, 1.0f);
		m.f0 = lerp(0.035f, 0.0275f, wet);
		m.kind = 1u;
		return m;
	}
	if ((surf.flags & kGeomTerrain) != 0u)
	{
		// pbr_brdf_terrain.h; the detail bumps (gloss) are not read yet: a matte ground
		const float g = rt_gloss_curve_split(0.25f, 2.2f, 0.40f);
		m.rough = clamp(pow(max(0.001f, lerp(0.825f, 0.325f, g)), rough_pow), 0.30f, 1.0f);
		m.f0 = lerp(0.035f, 0.025f, wet);
		m.kind = 2u;
		return m;
	}
	// No bump: a low gloss, never plastic-shiny flat walls. No .thm: the engine's m_material 1 -> xmaterial 0.375
	const float gloss = surf.gloss >= 0.0f ? surf.gloss : 0.15f;
	m.kind = surf.gloss >= 0.0f ? 0u : 3u;
	const float xm = surf.xmtl >= 0.0f ? surf.xmtl : 0.375f;
	// the G-buffer keeps xmaterial in 5 bits (slot / 31 * 1.333); quantise the same way so the regions match the raster
	const float slot_raw = round(saturate(xm / 1.333333f) * 31.0f);
	const float mtl = slot_raw * (1.0f / 31.0f) * 1.333333f;
	const float g_pbr = rt_gloss_curve_split(gloss, 2.2f, 0.40f);
	float f0_base;
	rt_char_params(g_pbr, mtl, rough_pow, m.rough, f0_base, m.metal);
	// metalsgloss from the metal slots (METAL_REGION_SLOT 14) and the luminance gate: dark soot does not shine as metal
	const float t = (mtl - 0.086022f) / 1.032258f * 4.0f;
	const float gate = (slot_raw >= 13.5f) ? 1.0f : 0.0f;
	const float mg = saturate((pow(max(1e-6f, g_pbr), 0.3f) * (1.2f + (t - 2.0f) * 0.0645f) * 0.4f - 0.4f) / 0.2f) * gate;
	m.metal = max(m.metal, mg);
	const float lum = dot(surf.albedo_srgb, float3(0.3f, 0.38f, 0.22f)); // X-Ray LUMINANCE_VECTOR
	m.metal *= lerp(1.0f, saturate((lum - 0.125f) / 0.2f), gate);
	const float3 f0_d = f0_base * lerp(0.95f, 1.1f, sqrt(gloss));
	m.f0 = saturate(lerp(f0_d, rt_apply_metal_f0(surf.albedo), m.metal));
	return m;
}

// RTX: one material model for hits, screen reflections and Atmospherics.
struct RTMatClass { float rough_mean, rough_min, rough_max, artist_weight; float f0, metal, detail, pad; };
RTMaterial rt_material(uint cls, RTMaterial m032, float detail, float3 albedo)
{
	if (g_mat_enabled == 0u || cls == 0u || cls >= 11u) return m032;
	StructuredBuffer<RTMatClass> classes = ResourceDescriptorHeap[g_mat_classes_srv];
	const RTMatClass c = classes[cls];
	if (cls == 7u && m032.rough < c.rough_min) return m032; // RTX: retain GAMMA wet puddles
	m032.rough = clamp(lerp(c.rough_mean, m032.rough, c.artist_weight) - c.detail * g_mat_detail * detail, c.rough_min, c.rough_max);
	if (cls == 1u || cls == 2u) {
		m032.metal = c.metal;
		m032.f0 = lerp(c.f0.xxx, rt_apply_metal_f0(albedo), c.metal);
	}
	return m032;
}
// RTX: approximate metalness by recipe . The authored gloss (s_bump.r)
// of old X-Ray textures was painted dark on rust and bright on bare metal and chrome: it is evidence, not physical
// metalness. A recipe mixes a metal prior with that gloss gate, weakens warm oxide colours, and may keep dark texels
// dielectric so a metal with baked-dark albedo does not lose its diffuse to a near-black F0. Roughness is not touched.
struct RTMetalRule { float prior, gloss_lo, gloss_hi, gloss_weight, rust_lo, rust_hi, rust_weight, dark_hi; };
struct RTMatRow { uint4 a, b; };
uint rt_metal_recipe(uint flags) { return (flags >> kGeomRecipeShift) & 15u; }
// RTX: per-texture adjustments (the F8 editor, rt_materials_user.ltx), two rows each from row 32 of the
// material table, sorted by the base texture's heap index; row 12 a.x = their count.
//   row 0: tex, recipe, flags, gloss black point, gloss white point, gamma, roughness min, roughness max
//   row 1: texture strength, metal prior, gloss weight, gloss threshold, threshold softness, rust weight, dark gate, -
// flags: 1 metal off, 2 recipe override, 4 roughness levels, 8 own metal parameters
struct RTTexTweak
{
	uint tex, recipe, flags;
	float g_lo, g_hi, gamma, r_lo, r_hi;
	float strength, m_prior, m_gw, m_thr, m_soft, m_rust, m_dark, m_bright; // m_bright: the metal's F0 floor
};
// RTX: the global sliders, row 13: world roughness bias/contrast, world metal bias/contrast, HUD metal bias/contrast;
// p0: the index of the trim recipe (metal for a texture without a recipe)
struct RTMatGlobals { float rb, rc, mb, mc, hmb, hmc; uint trim; float p1; };
static const uint kMatRowTweaks = 32u;
RTMatGlobals rt_mat_globals()
{
	StructuredBuffer<RTMatGlobals> rows = ResourceDescriptorHeap[g_mat_classes_srv];
	return rows[13];
}
// 0: none, otherwise index + 1
uint rt_tex_tweak_row(uint tex)
{
	if (g_mat_enabled == 0u || tex == 0xFFFFFFFFu) return 0u;
	StructuredBuffer<RTMatRow> rows = ResourceDescriptorHeap[g_mat_classes_srv];
	uint lo = 0u, hi = min(rows[12].a.x, 1024u);
	while (lo < hi) {
		const uint mid = (lo + hi) >> 1u;
		const uint key = rows[kMatRowTweaks + mid * 2u].a.x;
		if (key == tex) return mid + 1u;
		if (key < tex) lo = mid + 1u; else hi = mid;
	}
	return 0u;
}
RTTexTweak rt_tex_tweak(uint row)
{
	StructuredBuffer<RTMatRow> rows = ResourceDescriptorHeap[g_mat_classes_srv];
	const RTMatRow r0 = rows[kMatRowTweaks + (row - 1u) * 2u], r1 = rows[kMatRowTweaks + (row - 1u) * 2u + 1u];
	RTTexTweak t;
	t.tex = r0.a.x; t.recipe = r0.a.y; t.flags = r0.a.z;
	t.g_lo = asfloat(r0.a.w); t.g_hi = asfloat(r0.b.x); t.gamma = asfloat(r0.b.y); t.r_lo = asfloat(r0.b.z); t.r_hi = asfloat(r0.b.w);
	t.strength = asfloat(r1.a.x); t.m_prior = asfloat(r1.a.y); t.m_gw = asfloat(r1.a.z); t.m_thr = asfloat(r1.a.w);
	t.m_soft = asfloat(r1.b.x); t.m_rust = asfloat(r1.b.y); t.m_dark = asfloat(r1.b.z); t.m_bright = asfloat(r1.b.w);
	return t;
}
float rt_contrast(float v, float mid, float bias, float contrast) { return mid + (v - mid) * contrast + bias; }
// -1: no recipe here (the class model stays); otherwise the metalness 0..1 with the texture's and the global adjustments
float rt_metal_mask(uint flags, uint tex, float gloss, float3 srgb, bool hud = false)
{
	if (g_mat_enabled == 0u || (g_mat_metal & 1u) == 0u) return -1.0f;
	uint r = rt_metal_recipe(flags);
	const uint row = rt_tex_tweak_row(tex);
	RTTexTweak t = (RTTexTweak)0;
	if (row != 0u) {
		t = rt_tex_tweak(row);
		if ((t.flags & 1u) != 0u) return 0.0f; // the player switched this texture's metal off
		if ((t.flags & 2u) != 0u) r = t.recipe;
	}
	const RTMatGlobals gl = rt_mat_globals();
	const bool own = (t.flags & 8u) != 0u;
	if (own && r == 0u) r = gl.trim; // own metal parameters on a texture without a recipe start from trim
	if (r == 0u) return -1.0f;
	StructuredBuffer<RTMetalRule> rules = ResourceDescriptorHeap[g_mat_classes_srv];
	RTMetalRule k = rules[16u + r];
	if (own) {
		// the editor's metal (Histogram Scan on the gloss: threshold + softness; the recipe keeps the rust colour range)
		k.prior = t.m_prior; k.gloss_weight = t.m_gw; k.gloss_lo = t.m_thr; k.gloss_hi = t.m_thr + max(t.m_soft, .01f);
		k.rust_weight = t.m_rust; k.dark_hi = t.m_dark;
	}
	const float g = gloss >= 0.0f ? smoothstep(k.gloss_lo, k.gloss_hi, saturate(gloss)) : k.prior;
	const float warmth = (srgb.r - srgb.b) / max(max(srgb.r, max(srgb.g, srgb.b)), .05f);
	float m = lerp(k.prior, g, saturate(k.gloss_weight)) * (1.0f - saturate(k.rust_weight) * smoothstep(k.rust_lo, k.rust_hi, warmth));
	if (k.dark_hi > 0.0f) m *= saturate(dot(srgb, float3(.2126f, .7152f, .0722f)) / k.dark_hi);
	return saturate(hud ? rt_contrast(m, 0.5f, gl.hmb, gl.hmc) : rt_contrast(m, 0.5f, gl.mb, gl.mc));
}
// RTX: a texture's roughness "levels" on the artist gloss (Substance Levels): input black/white point and gamma,
// output smoothest/roughest, and how much of the texture's pattern stays (strength) against the flat middle. Rain makes
// the result smoother, as the raster's wet surfaces. Then the global world sliders around the class mean.
float rt_rough_adjust(float rough, uint cls, uint row, float gloss, bool world = true)
{
	if (g_mat_enabled == 0u) return rough;
	StructuredBuffer<RTMatClass> classes = ResourceDescriptorHeap[g_mat_classes_srv];
	const float mid = (cls > 0u && cls < 11u) ? classes[cls].rough_mean : 0.5f;
	if (row != 0u && gloss >= 0.0f) {
		const RTTexTweak t = rt_tex_tweak(row);
		if ((t.flags & 4u) != 0u) {
			float g = saturate((gloss - t.g_lo) / max(t.g_hi - t.g_lo, 1e-3f));
			g = pow(g, max(t.gamma, 0.05f));
			const float r = lerp(t.r_hi, t.r_lo, g);
			rough = lerp(0.5f * (t.r_lo + t.r_hi), r, saturate(t.strength));
			rough *= lerp(1.0f, 0.4f, saturate(g_wetness));
		}
	}
	if (world) {
		const RTMatGlobals gl = rt_mat_globals();
		rough = rt_contrast(rough, mid, gl.rb, gl.rc);
	}
	return clamp(rough, 0.02f, 1.0f);
}
// RTX: a texture's metal brightness lifts the metal F0 to at least that luminance (the colour kept, desaturated as it
// is lifted): near-black albedo (GAMMA's weapons, painted level metal) otherwise gives metal as dark as paint. The raster
// (lmodel.h / hmodel.h patches) does the same with the screen material's third channel.
float3 rt_metal_bright(float3 f0, float bright)
{
	if (bright <= 0.0f) return f0;
	const float l = max(dot(f0, float3(.2126f, .7152f, .0722f)), 1e-4f);
	const float target = max(l, bright);
	float3 r = lerp(f0 * (target / l), target.xxx, saturate((target - l) / target) * .35f);
	return r / max(max(r.r, max(r.g, r.b)), 1.0f);
}
float rt_tex_metal_bright(uint tex)
{
	const uint row = rt_tex_tweak_row(tex);
	return row != 0u ? rt_tex_tweak(row).m_bright : 0.0f;
}
RTMaterial rt_apply_metal(RTMaterial m, uint cls, float metal, float3 albedo, float bright = 0.0f)
{
	if (metal < 0.0f) return m;
	StructuredBuffer<RTMatClass> classes = ResourceDescriptorHeap[g_mat_classes_srv];
	const float dielectric = cls < 12u ? classes[cls].f0 : .04f;
	m.metal = metal;
	m.f0 = lerp(dielectric.xxx, rt_metal_bright(rt_apply_metal_f0(albedo), bright), metal);
	return m;
}
RTMaterial rt_hit_material(HitSurface surf)
{
	const uint cls = (surf.flags >> 16u) & 255u;
	RTMaterial m = rt_material(cls,rt_hit_material_032(surf),surf.detail,surf.albedo);
	if (g_mat_enabled != 0u && cls < 11u && (surf.flags & kGeomTerrain) == 0u)
		m.rough = rt_rough_adjust(m.rough, cls, rt_tex_tweak_row(surf.tex), surf.gloss);
	return rt_apply_metal(m, cls, rt_metal_mask(surf.flags, surf.tex, surf.gloss, surf.albedo_srgb), surf.albedo, rt_tex_metal_bright(surf.tex));
}
void rt_gi_material(inout HitSurface surf)
{
	if (g_mat_enabled != 0u && surf.valid)
		surf.albedo *= 1.0f - saturate(rt_hit_material(surf).metal);
}

RTReflSurf rt_screen_refl_surf(uint2 xy, float gloss, float gb_w, bool hud, float ws, float hs)
{
	RTReflSurf s = rt_eval_refl_surf(gloss, gb_w, hud, ws, hs);
	if (g_mat_enabled != 0u && g_mat_screen_srv != 0xFFFFFFFFu && !s.is_hud && !s.skip) {
		Texture2D<float2> tex = ResourceDescriptorHeap[g_mat_screen_srv];
		const float2 m = tex[xy];
		if (m.x > 0.f) {
			s.rough = clamp(ws >= 0.f ? lerp(m.x,0.f,ws) : lerp(m.x,1.f,-ws),.004f,1.f);
		}
	}
	else if (g_mat_enabled != 0u && g_mat_screen_srv != 0xFFFFFFFFu && s.is_hud && g_prim_hits_srv != 0xFFFFFFFFu) {
		// RTX: the weapon's texture roughness from the F8 editor; the weapon smoothness slider stays on top
		Texture2D<uint4> prim = ResourceDescriptorHeap[g_prim_hits_srv];
		if ((prim[xy].w & (1u << 30u)) != 0u) {
			Texture2D<float2> tex = ResourceDescriptorHeap[g_mat_screen_srv];
			const float r = tex[xy].x;
			if (r > 0.f) s.rough = clamp(hs >= 0.f ? lerp(r,0.f,hs) : lerp(r,1.f,-hs),.004f,1.f);
		}
	}
	return s;
}

// Karis 2014 analytic split-sum (env BRDF scale/bias): the share of uniform incoming light reflected specularly
float3 rt_env_brdf(float3 f0, float rough, float nv)
{
	const float4 c0 = float4(-1.0f, -0.0275f, -0.572f, 0.022f);
	const float4 c1 = float4(1.0f, 0.0425f, 1.04f, -0.04f);
	const float4 r = rough * c0 + c1;
	const float a004 = min(r.x * r.x, exp2(-9.28f * nv)) * r.x + r.y;
	const float2 ab = float2(-1.04f, 1.04f) * a004 + r.zw;
	return f0 * ab.x + ab.y;
}

// GGX sun highlight times N.L, in the raster's units (Lit_BRDF adds the specular term to diffuse * PI unscaled)
float3 rt_ggx_spec(float3 N, float3 V, float3 L, float rough, float3 f0)
{
	const float nl = saturate(dot(N, L));
	if (nl <= 0.0f)
		return 0.0f;
	const float3 H = normalize(V + L);
	const float nv = max(dot(N, V), 1e-4f);
	const float nh = saturate(dot(N, H));
	const float vh = saturate(dot(V, H));
	const float a = max(rough * rough, 0.002f);
	const float a2 = a * a;
	const float d = nh * nh * (a2 - 1.0f) + 1.0f;
	const float D = a2 / (3.14159265f * d * d);
	const float vis = 0.5f / (nl * sqrt(nv * nv * (1.0f - a2) + a2) + nv * sqrt(nl * nl * (1.0f - a2) + a2) + 1e-5f);
	const float3 F = f0 + (1.0f - f0) * pow(1.0f - vh, 5.0f);
	// one reflection ray per pixel: an unbounded peak of a near-mirror highlight would be a firefly the filters smear
	return min(D * vis, 4.0f) * F * nl;
}

// Reflection hit shading: the single switchable indirect light (DDGI probes with rt_gi_probes 1, otherwise the
// sky hemisphere + weather ambient, x1.8 to match the raster hmodel + SSFX IL brightness) and the local lights
// light the diffuse; the sun adds a GGX highlight, and the same indirect light is reflected by the split-sum env BRDF, so
// metals stay dark-diffuse with a tinted reflection as in the raster, without a sky lookup that would leak into rooms.
float3 rt_shade_reflection_hit(HitSurface surf, float3 world_pos, float3 ray_dir, RaytracingAccelerationStructure scene, uint mask)
{
	const bool use_probes = (g_gi_enabled != 0u);
	const float3 N = surf.normal;
	const float3 V = -ray_dir;
	const RTMaterial m = rt_hit_material(surf);

	const float ndotl = saturate(dot(N, g_to_sun));
	const float vis = (ndotl > 0.0f) ? rt_trace_sun_visibility(scene, mask, world_pos, N, rt_is_foliage(surf.flags)) : 0.0f;
	const float3 sun = g_sun_color_lin * vis;
	float3 direct = sun * ndotl;
	if ((surf.flags & kGeomTwoSided) != 0u && rt_is_foliage(surf.flags))
	{
		const float ndotl_back = saturate(dot(-N, g_to_sun));
		if (ndotl_back > 0.0f)
			direct += g_sun_color_lin * (ndotl_back * (g_foliage_trans != 0u ? rt_foliage_share(true) : kFoliageTransmission) * rt_trace_sun_visibility(scene, mask, world_pos, -N, rt_is_foliage(surf.flags)));
	}
	float3 indirect = use_probes ? rt_gi_irradiance(world_pos, N, V) : rt_sky_irradiance(N, true) * 1.8f;
	float3 loc_spec = 0.0f;
	if ((g_light_grid_active & 1u) != 0u)
	{
		float3 loc_diff = 0.0f;
		rt_local_lights_eval(surf, world_pos, V, scene, mask, rt_hash_float(world_pos, g_env_frame), true, m.rough, m.f0, loc_diff, loc_spec);
		direct += loc_diff;
	}
	else
	{
		indirect += rt_eval_refl_local_lights(surf, world_pos, scene, mask);
	}

	const float nv = max(dot(N, V), 1e-4f);
	const float3 env = rt_env_brdf(m.f0, m.rough, nv);
	// Atmospherics: metals keep 5% of the diffuse (METAL_DIFF_SUPPRESS), the specular share leaves the diffuse (transOut)
	const float3 kd = (1.0f - saturate(m.metal) * (1.0f - (1.0f - surf.albedo) * 0.05f)) * saturate(1.0f - env);
	const float3 spec = rt_ggx_spec(N, V, g_to_sun, m.rough, m.f0) * sun;
	return surf.emission + surf.albedo * kd * (direct + indirect) + spec + loc_spec + env * indirect;
}

// RTX: ray cone width at a reflection hit: the pixel's angle over the whole path plus the lobe of the primary
// surface (alpha = roughness^2 ~ half-angle of the GGX lobe; halved, the temporal filter averages the jittered rays)
float rt_refl_cone_width(float4x4 inv_view_proj, float3 cam_pos, float2 ndc, float full_h, float primary_dist, float hit_t, float primary_rough)
{
	const float4 f0p = mul(float4(ndc, 1.0f, 1.0f), inv_view_proj);
	const float4 f1p = mul(float4(ndc + float2(0.0f, 2.0f / full_h), 1.0f, 1.0f), inv_view_proj);
	const float pix = length(normalize(f1p.xyz / f1p.w - cam_pos) - normalize(f0p.xyz / f0p.w - cam_pos));
	return pix * (primary_dist + hit_t) + hit_t * 0.5f * primary_rough * primary_rough;
}

#endif

// RTX: the pixel's primary hit (camera ray, grass excluded, alpha tested), from the frame's shared buffer
// (rt_primary_hits.hlsl) when it was written, else traced here. True on a hit; ng is the geometric normal (-dir when
// geom_ok is false). The caller applies its own tolerance against the G-buffer depth.
bool rt_primary_hit(RaytracingAccelerationStructure scene, uint mask, uint2 px, float3 origin, float3 dir, float tmax,
                    out float t, out float3 ng, out bool geom_ok, out bool two_sided)
{
	t = 0.0f;
	ng = -dir;
	geom_ok = false;
	two_sided = false;
	if (g_prim_hits_srv != 0xFFFFFFFFu)
	{
		Texture2D<uint4> tex = ResourceDescriptorHeap[g_prim_hits_srv];
		const uint4 v = tex[px];
		if ((v.z & 1u) == 0u)
			return false;
		t = asfloat(v.x);
		geom_ok = (v.z & 2u) != 0u;
		two_sided = (v.z & 4u) != 0u;
		if (geom_ok)
			ng = normalize(rt_oct_decode(float2(float(v.y & 0xFFFFu), float(v.y >> 16)) * (2.0f / 65535.0f) - 1.0f));
		return true;
	}
	RayDesc r;
	r.Origin = origin;
	r.Direction = dir;
	r.TMin = 0.05f;
	r.TMax = tmax;
	RayQuery<RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> p;
	p.TraceRayInline(scene, RAY_FLAG_NONE, mask, r);
	while (p.Proceed())
		if (rt_alpha_pass(p.CandidateInstanceID(), p.CandidateGeometryIndex(), p.CandidatePrimitiveIndex(), p.CandidateTriangleBarycentrics()))
			p.CommitNonOpaqueTriangleHit();
	if (p.CommittedStatus() != COMMITTED_TRIANGLE_HIT)
		return false;
	t = p.CommittedRayT();
	uint hf = 0u;
	float3 n;
	if (rt_hit_geom_normal(p.CommittedInstanceID(), p.CommittedGeometryIndex(), p.CommittedPrimitiveIndex(),
	                       p.CommittedObjectToWorld3x4(), dir, n, hf))
	{
		ng = n;
		geom_ok = true;
		two_sided = (hf & kGeomTwoSided) != 0u;
	}
	return true;
}
