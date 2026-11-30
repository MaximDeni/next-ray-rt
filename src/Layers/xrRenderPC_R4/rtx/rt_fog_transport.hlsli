// RTX: metric single-scattering transport, shared by injection and the GPU reference tests.
#ifndef RT_FOG_TRANSPORT_HLSLI
#define RT_FOG_TRANSPORT_HLSLI
#include "rt_fog_math.hlsli"
// An otherwise unused DWORD of EnvCB; no enlargement of its 256-byte CPU/GPU ABI.
// g: Q0.10, torch: Q1.8, diagnostic: 5 bits, independently reversible fixes: 8 bits.
float fog_medium_g() { return float(g_env_pad0 & 1023u)/1024.f; }
float fog_torch_scale() { return float((g_env_pad0 >> 10u) & 511u)/256.f; }
uint fog_debug() { return (g_env_pad0 >> 19u) & 31u; }
bool fog_fix(uint bit) { return (g_env_pad0 & (1u << (24u+bit))) != 0u; }
#endif
