// RTX: SHaRC resolve (cs_6_6, -enable-16bit-types): merges this frame's accumulation into the resolved cache,
// ages and evicts stale entries. g_aux0 = 1 clears all three buffers instead (level load / resize).

#define SHARC_UPDATE 0
#define SHARC_QUERY 0
#include "rt_gip_common.hlsli"

[numthreads(64, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	const uint i = id.x + id.y * (32768u * 64u); // 2D dispatch, 2^22 entries need 65536 groups (max 65535 per axis)
	if (i >= g_capacity)
		return;
	if (g_aux0 != 0u)
	{
		RWStructuredBuffer<uint64_t> hashes = ResourceDescriptorHeap[g_hash_idx];
		RWStructuredBuffer<SharcAccumulationData> acc = ResourceDescriptorHeap[g_accum_idx];
		RWStructuredBuffer<SharcPackedData> res = ResourceDescriptorHeap[g_resolved_idx];
		hashes[i] = 0;
		acc[i] = SharcZeroAccumulationData();
		res[i] = SharcZeroPackedData();
		return;
	}
	SharcResolveParameters rp;
	rp.cameraPositionPrev = g_cam_prev;
	rp.accumulationFrameNum = g_accum_frames;
	rp.responsiveFrameNum = 4u;
	rp.staleFrameNumMax = g_stale_frames;
	rp.frameIndex = g_frame;
	SharcResolveEntry(i, gip_sharc_params(), rp);
}
