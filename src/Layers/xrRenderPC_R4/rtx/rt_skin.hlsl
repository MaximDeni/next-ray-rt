// RTX GPU skinning (cs_6_6): transforms packed hardware-skinned vertices (vertHW_1W..4W in FSkinned.cpp)
// into float3 model-space positions for DXR BLAS build/refit.

cbuffer SkinConstants : register(b0)
{
	uint g_vcount;
	uint g_vb_offset; // bytes to vertex 0 (vBase * stride)
	uint g_stride;    // 36 (1B), 44 (2B/3B), 40 (4B)
	uint g_mode;      // 1..4 bone weights
	uint g_out_offset;  // bytes in g_out for this mesh
	uint g_bone_offset; // float4 offset in g_bones (3 float4 per bone)
};

ByteAddressBuffer g_vb : register(t0);
StructuredBuffer<float4> g_bones : register(t1);
RWByteAddressBuffer g_out : register(u0);

float3 skin_pos(float4 pos, float4 m0, float4 m1, float4 m2)
{
	const float4 p = float4(pos.xyz, 1.0);
	return float3(dot(m0, p), dot(m1, p), dot(m2, p));
}

[numthreads(64, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	const uint idx = id.x;
	if (idx >= g_vcount)
		return;

	const uint voff = g_vb_offset + idx * g_stride;
	const float4 pos = asfloat(g_vb.Load4(voff));
	float3 out_p = pos.xyz;

	if (g_mode == 1)
	{
		// vertHW_1W (36 B): offset 16 = D3DCOLOR (N.xyz, bone * 3 in alpha byte)
		const uint n_i = g_vb.Load(voff + 16);
		const uint mid = g_bone_offset + ((n_i >> 24) & 0xFFu);
		out_p = skin_pos(pos, g_bones[mid + 0], g_bones[mid + 1], g_bones[mid + 2]);
	}
	else if (g_mode == 2)
	{
		// vertHW_2W (44 B): offset 16 = N_w (weight in alpha byte), offset 36 = float2(bone0 * 3, bone1 * 3)
		const uint n_w = g_vb.Load(voff + 16);
		const float w = float((n_w >> 24) & 0xFFu) / 255.0;
		const uint2 idx_f = g_vb.Load2(voff + 36);
		const uint id0 = g_bone_offset + uint(max(0, int(asfloat(idx_f.x))));
		const uint id1 = g_bone_offset + uint(max(0, int(asfloat(idx_f.y))));
		const float4 m0 = lerp(g_bones[id0 + 0], g_bones[id1 + 0], w);
		const float4 m1 = lerp(g_bones[id0 + 1], g_bones[id1 + 1], w);
		const float4 m2 = lerp(g_bones[id0 + 2], g_bones[id1 + 2], w);
		out_p = skin_pos(pos, m0, m1, m2);
	}
	else if (g_mode == 3)
	{
		// vertHW_3W (44 B): 16=N_w0, 20=T_w1, 24=B_i2 (bone2 * 3 in alpha byte), 36=float2(bone0 * 3, bone1 * 3)
		const uint3 ntb = g_vb.Load3(voff + 16);
		const float w0 = float((ntb.x >> 24) & 0xFFu) / 255.0;
		const float w1 = float((ntb.y >> 24) & 0xFFu) / 255.0;
		const float w2 = 1.0 - w0 - w1;
		const uint id2 = g_bone_offset + ((ntb.z >> 24) & 0xFFu);
		const uint2 idx_f = g_vb.Load2(voff + 36);
		const uint id0 = g_bone_offset + uint(max(0, int(asfloat(idx_f.x))));
		const uint id1 = g_bone_offset + uint(max(0, int(asfloat(idx_f.y))));
		const float4 m0 = g_bones[id0 + 0] * w0 + g_bones[id1 + 0] * w1 + g_bones[id2 + 0] * w2;
		const float4 m1 = g_bones[id0 + 1] * w0 + g_bones[id1 + 1] * w1 + g_bones[id2 + 1] * w2;
		const float4 m2 = g_bones[id0 + 2] * w0 + g_bones[id1 + 2] * w1 + g_bones[id2 + 2] * w2;
		out_p = skin_pos(pos, m0, m1, m2);
	}
	else if (g_mode == 4)
	{
		// vertHW_4W (40 B): 16=N_w0, 20=T_w1, 24=B_w2, 36=D3DCOLOR(i0 in R, i1 in G, i2 in B, i3 in A)
		const uint3 ntb = g_vb.Load3(voff + 16);
		const float w0 = float((ntb.x >> 24) & 0xFFu) / 255.0;
		const float w1 = float((ntb.y >> 24) & 0xFFu) / 255.0;
		const float w2 = float((ntb.z >> 24) & 0xFFu) / 255.0;
		const float w3 = 1.0 - w0 - w1 - w2;
		const uint ind = g_vb.Load(voff + 36);
		const uint id0 = g_bone_offset + ((ind >> 16) & 0xFFu);
		const uint id1 = g_bone_offset + ((ind >> 8) & 0xFFu);
		const uint id2 = g_bone_offset + (ind & 0xFFu);
		const uint id3 = g_bone_offset + ((ind >> 24) & 0xFFu);
		const float4 m0 = g_bones[id0 + 0] * w0 + g_bones[id1 + 0] * w1 + g_bones[id2 + 0] * w2 + g_bones[id3 + 0] * w3;
		const float4 m1 = g_bones[id0 + 1] * w0 + g_bones[id1 + 1] * w1 + g_bones[id2 + 1] * w2 + g_bones[id3 + 1] * w3;
		const float4 m2 = g_bones[id0 + 2] * w0 + g_bones[id1 + 2] * w1 + g_bones[id2 + 2] * w2 + g_bones[id3 + 2] * w3;
		out_p = skin_pos(pos, m0, m1, m2);
	}

	g_out.Store3(g_out_offset + idx * 12u, asuint(out_p));
}
