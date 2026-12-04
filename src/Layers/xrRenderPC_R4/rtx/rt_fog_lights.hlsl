// RTX: deterministic analytic source sum with one sampled blocked residual per froxel.
// Non-player RGB visibility ratios and short player visibility history are independent; extinction is shared.
#include "rt_common.hlsli"
#include "rt_fog_transport.hlsli"
RaytracingAccelerationStructure g_scene : register(t0);
RWTexture2D<float4> g_out : register(u0);
cbuffer Constants : register(b0)
{
	row_major float4x4 g_inv_view_proj;
	float3 g_cam_pos; float g_height_density;
	uint g_combined_uav; float g_gain; uint g_frame; uint g_mask;
	float g_fog_offset; float g_fog_invspan; float g_fog_height; uint g_hist_srv;
	row_major float4x4 g_prev_view_proj;
	float3 g_prev_cam; uint g_reset;
};
float slice_dist(float z) { return 0.5f * exp2(z / 64.f * log2(400.f)); }
// RTX: density from rt_fog_math.hlsli (fog_tau_segment), no SSS height fog
float4 source(GILight L, float3 pos, float3 dir, float sigma)
{
	float3 tl; float dl;
	// A medium has no surface cosine. The attenuation and spot cone stay shared with surface lighting.
	float3 delta=L.pos-pos;
	float3 to_l=delta*rsqrt(max(dot(delta,delta),1e-12f)); // finite at a coincident emitter/sample
	float3 irr = rt_local_light_irr(L, pos, to_l, tl, dl);
	float range = rsqrt(L.range_rsq) * L.haze_range;
	float haze_gain = L.haze * (1.f - smoothstep(range * 0.75f, max(range, 0.01f), dl));
	const float g = fog_fix(0u) ? fog_medium_g() : 0.35f;
	// RTX: normalized phase; the active Atmospherics Lambert convention stores E/pi, hence pi below.
	float phase = fog_phase(dot(tl,dir),g);
	// Height-varying approximation outside the view grid: Simpson average of the authored height factor.
	// The radial weather derivative at X supplies the base extinction, rescaled along the finite light path.
	float hX=fog_height_factor(pos.y);
	float hF=fog_height_factor(L.pos.y);
	float hM=fog_height_factor((pos.y+L.pos.y)*0.5f);
	float light_sigma=sigma*(hF+4.f*hM+hX)/(6.f*max(hX,1e-4f))+kFogClearAirSigma;
	float Tlight=fog_fix(1u)?exp(-max(light_sigma,0.f)*dl):1.f;
	float query_distance=max(length(L.pos-g_cam_pos)-rsqrt(L.range_rsq)/0.95f,0.f);
	float query_weight=(fog_fix(4u) && L.player==0u) ? ((g_light_grid_active & 1u) != 0u ? 1.f-smoothstep(104.f,124.f,query_distance) : 1.f-smoothstep(36.f,48.f,query_distance)) : 1.f;
	// RTX: volumetric intensity scales scattering, never creates extra opacity around a lamp.
	return float4(irr * ((sigma*kFogScatteringAlbedo + kFogClearAirSigma * haze_gain) * phase * (fog_fix(0u)?RT_PI:1.f) * g_gain * Tlight * query_weight * (L.player!=0u?fog_torch_scale():1.f)), Tlight);
}
float visibility(GILight L, float3 pos, uint seed)
{
	float3 d = L.pos - pos; float dist = length(d);
	if (dist < 0.04f) return 1.f;
	RayDesc ray; ray.Origin = pos; ray.Direction = d / dist;
	ray.TMin = 0.02f; ray.TMax = max(dist - 0.15f, 0.021f);
	RayQuery<RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> q;
	q.TraceRayInline(g_scene, RAY_FLAG_NONE, g_mask, ray);
	uint passes = 0u;
	while (q.Proceed())
		if (rt_shadow_blocks(q.CandidateInstanceID(), q.CandidateGeometryIndex(), q.CandidatePrimitiveIndex(), q.CandidateTriangleBarycentrics(), seed, passes))
			q.CommitNonOpaqueTriangleHit();
	return q.CommittedStatus() == COMMITTED_TRIANGLE_HIT ? 0.f : 1.f;
}
float4 hist_tap(Texture2D<float4> tex, float2 xy, uint z)
{
	float2 tile = float2(z % 8u, z / 8u) * float2(320,180);
	return tex.SampleLevel(g_smp_linear, (tile + clamp(xy, 0.5f, float2(319.5f,179.5f))) / float2(2560,1440), 0);
}
// RTX: a Bayer-stratified R2 sequence, shared convention with rt_sun_shadow's stbn_sample.
uint fog_bayer(uint2 p)
{
	uint b=0u;
	[unroll] for(int i=2;i>=0;--i) { uint x=(p.x>>i)&1u,y=(p.y>>i)&1u;b=(b<<2)|((x^y)|(y<<1)); }
	return b;
}
float3 fog_jitter(uint3 id)
{
	uint rank=fog_bayer(id.xy&7u);
	float3 shift=float3(rt_pcg((id.x>>3)+131u*(id.y>>3)+719u*id.z)&65535u,
	                   rt_pcg((id.x>>3)+557u*(id.y>>3)+311u*id.z)&65535u,
	                   rt_pcg(id.x+320u*id.y+7919u*id.z)&65535u)/65536.f;
	return frac(float3(float(reversebits(rank)>>26u)/64.f,float(rank)/64.f,float(rank^id.z)/64.f)+shift+
	            float(g_frame&1023u)*float3(0.7548776662f,0.5698402909f,0.4140337400f));
}
float4 history_at(float3 pos, out bool valid)
{
	float4 pc=mul(float4(pos,1),g_prev_view_proj);
	float2 uv=float2(pc.x,-pc.y)/max(pc.w,1e-5f)*0.5f+0.5f;
	float z=max(log2(max(length(pos-g_prev_cam),0.5f)/0.5f)/log2(400.f)*64.f-0.5f,0.f);
	valid=(g_reset&1u)==0u && g_hist_srv!=0xFFFFFFFFu && pc.w>0.f && all(uv>0.f) && all(uv<1.f) && z<=63.f;
	if(!valid) return 0.f;
	Texture2D<float4> h=ResourceDescriptorHeap[g_hist_srv]; uint iz=uint(z);
	return lerp(hist_tap(h,uv*float2(320,180),iz),hist_tap(h,uv*float2(320,180),min(iz+1u,63u)),frac(z));
}
[numthreads(8,8,1)]
void main(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= 320u || id.y >= 180u || id.z >= 64u) return;
	uint seed = rt_pcg(id.x + id.y*320u + id.z*57600u + g_frame*26699u);
	float2 uv = (float2(id.xy)+0.5f)/float2(320,180);
	float4 fp = mul(float4(uv*float2(2,-2)+float2(-1,1),1,1),g_inv_view_proj);
	float3 dir = normalize(fp.xyz/fp.w - g_cam_pos);
	float dm = slice_dist(float(id.z)+0.5f);
	float3 pos = g_cam_pos + dir*dm;
	float d0 = id.z == 0u ? 0.f : slice_dist(float(id.z));
	float d1 = slice_dist(float(id.z)+1.f);
	// RTX: the medium's own density (g_height_density carries rt_fog_density)
	float sigma = fog_tau_segment(d0, d1, g_cam_pos.y+dir.y*d0, g_cam_pos.y+dir.y*d1, g_fog_offset, g_fog_invspan, g_height_density)/max(d1-d0,0.01f);
	sigma = max(sigma, 0.f);
	float3 jitter=fog_jitter(id);
	float2 juv=(float2(id.xy)+jitter.xy)/float2(320,180);
	float4 jp=mul(float4(juv*float2(2,-2)+float2(-1,1),1,1),g_inv_view_proj);
	float3 shadow_pos=fog_fix(2u)?g_cam_pos+normalize(jp.xyz/jp.w-g_cam_pos)*lerp(d0,d1,jitter.z):pos;
	float4 stat = 0.f, player = 0.f;
	bool history_used = false;
	float total = 0.f;
	float3 unshadowed = 0.f, player_unshadowed=0.f, selected_source=0.f;
	uint selected_index=0u;float selected_weight=0.f;
	float tlight_sum=0.f,tlight_weight=0.f;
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
				GILight L = lights[g_gi_lights_base + li];
				if ((L.flags & kLightFlagArea) != 0u) continue;
				float4 s = source(L, pos, dir, sigma);
				float sw = dot(s.rgb, float3(0.2126f, 0.7152f, 0.0722f));
				tlight_sum += sw * s.a; tlight_weight += sw;
				if (L.player != 0u)
				{
					player_unshadowed += s.rgb;
					if (any(s.rgb > 1e-7f)) s.rgb *= visibility(L, shadow_pos, seed);
					player += s;
				}
				else
				{
					float w = sw;
					total += w; unshadowed += s.rgb;
					float random = float(rt_pcg(seed + k * 7919u) & 0xFFFFFFu) / 16777216.f;
					if (w > 0.f && random * total < w) { selected_index = li; selected_source = s.rgb; selected_weight = w; }
				}
			}
		}
	}
	else
	{
		uint n = min(g_gi_lights_count,64u);
		for (uint i=0u; i<n; ++i)
		{
			GILight L = lights[g_gi_lights_base+i];
			float4 s = source(L,pos,dir,sigma);
			float sw=dot(s.rgb,float3(0.2126f,0.7152f,0.0722f));
			tlight_sum+=sw*s.a;tlight_weight+=sw;
			if (L.player != 0u)
			{
				player_unshadowed+=s.rgb;
				if (any(s.rgb > 1e-7f)) s.rgb *= visibility(L,shadow_pos,seed);
				player += s;
			}
			else
			{
				float w=dot(s.rgb,float3(0.2126f,0.7152f,0.0722f));
				total+=w;unshadowed+=s.rgb;
				float random=float(rt_pcg(seed+i*7919u)&0xFFFFFFu)/16777216.f;
				if(w>0.f && random*total<w) {selected_index=i;selected_source=s.rgb;selected_weight=w;}
			}
		}
	}
	if(fog_fix(2u))
	{
		// Control variate: sum all analytic sources, sample only the blocked residual.
		// An unoccluded cell is exact even with many differently coloured lights.
		float3 blocked=0.f;
		if(total>1e-7f && selected_weight>0.f)
			blocked=(selected_source/selected_weight)*total*(1.f-visibility(lights[g_gi_lights_base+selected_index],shadow_pos,seed));
		bool valid;float4 old=history_at(pos,valid);
		float h=valid?0.875f:0.f;
		float3 fraction=1.f-blocked/max(unshadowed,1e-12f);
		// Signed ratios keep the occlusion estimator unbiased in history; only the emitted radiance is nonnegative.
		fraction=lerp(fraction,old.rgb,h);
		float pe=dot(player_unshadowed,float3(0.2126f,0.7152f,0.0722f));
		float player_v=pe>1e-7f?saturate(dot(player.rgb,float3(0.2126f,0.7152f,0.0722f))/pe):1.f;
		float ph=valid && (g_reset&2u)==0u && old.a>=0.f && pe>1e-7f?0.2f:0.f;
		player_v=lerp(player_v,saturate(old.a),ph);
		uint2 at=uint2(id.z%8u,id.z/8u)*uint2(320,180)+id.xy;
		g_out[at]=float4(fraction,pe>1e-7f?player_v:-1.f);
		RWTexture2D<float4> combined=ResourceDescriptorHeap[g_combined_uav];
		float3 result=max(unshadowed*fraction,0.f)+player_unshadowed*player_v;
		if(fog_debug()==4u) result=saturate(fraction);
		if(fog_debug()==5u) result=float3(1.f-h/0.875f,h/0.875f,ph/0.2f);
		if(fog_debug()==6u) result=(tlight_weight>1e-7f?tlight_sum/tlight_weight:1.f).xxx;
		combined[at]=float4(result,0);return;
	}
	if (total > 1e-7f && selected_weight > 0.f)
		stat.rgb = selected_source * (total / selected_weight) * visibility(lights[g_gi_lights_base + selected_index], pos, seed);
	if (g_reset == 0u && g_hist_srv != 0xFFFFFFFFu)
	{
		float4 pc = mul(float4(pos,1),g_prev_view_proj);
		float2 puv = float2(pc.x,-pc.y)/max(pc.w,1e-5f)*0.5f+0.5f;
		float z = log2(max(length(pos-g_prev_cam),0.5f)/0.5f)/log2(400.f)*64.f-0.5f;
		if (pc.w > 0.f && all(puv > 0.f) && all(puv < 1.f) && z >= 0.f && z <= 63.f)
		{
			Texture2D<float4> h = ResourceDescriptorHeap[g_hist_srv];
			uint iz = uint(z);
			float4 old = lerp(hist_tap(h,puv*float2(320,180),iz),hist_tap(h,puv*float2(320,180),min(iz+1u,63u)),frac(z));
			// History alpha stores unoccluded energy, not density. Rescale small flicker changes;
			// reject large lighting changes and clamp to what the current lights can actually supply.
			float ratio = total / max(old.a, 1e-7f);
			if (ratio > 0.5f && ratio < 2.f)
			{
				float3 previous = min(max(old.rgb * ratio, 0.f), unshadowed);
				stat.rgb = lerp(previous,stat.rgb,0.125f);
				history_used = true;
			}
		}
	}
	uint2 at = uint2(id.z%8u,id.z/8u)*uint2(320,180)+id.xy;
	g_out[at] = float4(stat.rgb, total);
	RWTexture2D<float4> combined = ResourceDescriptorHeap[g_combined_uav];
	combined[at] = stat + player;
	if(fog_debug()==4u) combined[at]=saturate(dot(stat.rgb,float3(0.2126f,0.7152f,0.0722f))/max(total,1e-7f));
	if(fog_debug()==6u) combined[at]=float4((tlight_weight>1e-7f?tlight_sum/tlight_weight:1.f).xxx,0);
	if(fog_debug()==5u) combined[at]=float4(history_used?float3(0,1,0):float3(1,0,0),0);
}
