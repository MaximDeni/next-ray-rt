// NVIDIA DLSS frame generation for the DX12 exe (see r4_dlssg.h), on Streamline's manual hooking mode
// (Streamline SDK docs: ProgrammingGuideDLSS_G.md, ProgrammingGuideManualHooking.md, ProgrammingGuideReflex.md).
// sl.interposer.dll is loaded at run time after its NVIDIA signature is checked; nothing of it is linked, so D3D12 and
// DXGI stay the system's. The tagging, the constants, the frame generation switch and the present markers are recorded
// through ExecuteNative, so they run in order with the frame's commands and on the thread that presents (the context's
// recording thread when threaded); Reflex's sleep and the simulation/render markers come from the main thread. All carry
// the same frame token.
#include "stdafx.h"

#ifdef USE_DX12
#include "r4_dlssg.h"

int ps_r4_dlssg_frames = 1;
int ps_r4_dlssg_dynamic = 0;
u32 ps_r4_reflex = 1; // 0 off, 1 on, 2 on + boost

extern int ps_framelimiter;         // r__framelimit (xrEngine)
extern bool g_framelimit_external;  // xrEngine's busy-wait limiter steps aside (device.cpp)

#ifdef XR_SL_SDK
#include <DirectXMath.h>
#include <sl.h>
#include <sl_consts.h>
#include <sl_hooks.h>
#include <sl_dlss_g.h>
#include <sl_reflex.h>
#include <sl_pcl.h>
// sl_security.h uses WinTrust's signature settings (Windows 8+ declarations); the engine targets an older NTDDI
#pragma push_macro("NTDDI_VERSION")
#pragma push_macro("_WIN32_WINNT")
#undef NTDDI_VERSION
#undef _WIN32_WINNT
#define NTDDI_VERSION 0x06020000 // NTDDI_WIN8
#define _WIN32_WINNT 0x0602
#include <Softpub.h>
#include <wintrust.h>
#include <sl_security.h>
#pragma pop_macro("_WIN32_WINNT")
#pragma pop_macro("NTDDI_VERSION")

namespace
{
HMODULE s_mod = nullptr;
PFun_slInit* p_slInit = nullptr;
PFun_slShutdown* p_slShutdown = nullptr;
PFun_slIsFeatureSupported* p_slIsFeatureSupported = nullptr;
PFun_slSetFeatureLoaded* p_slSetFeatureLoaded = nullptr;
PFun_slSetTagForFrame* p_slSetTagForFrame = nullptr;
PFun_slUpgradeInterface* p_slUpgradeInterface = nullptr;
PFun_slSetConstants* p_slSetConstants = nullptr;
PFun_slGetNativeInterface* p_slGetNativeInterface = nullptr;
PFun_slGetFeatureFunction* p_slGetFeatureFunction = nullptr;
PFun_slGetNewFrameToken* p_slGetNewFrameToken = nullptr;
PFun_slSetD3DDevice* p_slSetD3DDevice = nullptr;
} // namespace

// The feature helpers of sl_dlss_g.h / sl_reflex.h / sl_pcl.h resolve their functions through this one (normally exported
// by sl.interposer.lib, which is not linked here)
extern "C" sl::Result slGetFeatureFunction(sl::Feature feature, const char* functionName, void*& function)
{
	return p_slGetFeatureFunction ? p_slGetFeatureFunction(feature, functionName, function) : sl::Result::eErrorNotInitialized;
}

namespace dlssg
{
namespace
{
bool s_up = false;                        // Streamline initialized on the device
bool s_fg_ok = false;                     // DLSS-G supported (slIsFeatureSupported)
bool s_reflex_ok = false;                 // Reflex supported
bool s_fg = false;                        // the swap chain runs DLSS-G (else Reflex alone)
int s_reflex_mode = -1;                   // the Reflex options last set
u32 s_reflex_limit = u32(-1);
ID3D12Device* s_proxy_device = nullptr;   // Streamline's proxy of the device (only for the queue)
ID3D12CommandQueue* s_proxy_queue = nullptr; // the direct queue's proxy: the swap chain is created on it
bool s_swap = false;                      // the proxy swap chain exists (the engine holds it)
const sl::ViewportHandle s_vp(0);
u32 s_frame_id = 1;                       // main thread: the frame being simulated and rendered
sl::FrameToken* s_token = nullptr;        // its token
u32 s_token_id = 0;                       // the id s_token was taken for (and Reflex slept for)
bool s_rendering = false;
bool s_had_inputs = false;
bool s_enabled = false;                   // frame generation switched on (as recorded)
int s_set_frames = -1, s_set_dynamic = -1; // the options last set
u32 s_max_frames = 1;                     // DLSSGState::numFramesToGenerateMax
bool s_dynamic_ok = false;                // DLSSGState::bIsDynamicMFGSupported
u32 s_status_check = 0;
bool s_have_prev = false;
DirectX::XMFLOAT4X4 s_prev_view, s_prev_proj;
std::atomic<u32> s_logged{ 0 };

void sl_log(sl::LogType type, const char* msg)
{
	if (type == sl::LogType::eInfo && s_logged > 200)
		return;
	s_logged++;
	xr_string m = msg ? msg : "";
	while (!m.empty() && (m.back() == '\n' || m.back() == '\r'))
		m.pop_back();
	Msg("%s[Streamline] %s", type == sl::LogType::eInfo ? "" : "! ", m.c_str());
}

void log_result(const char* what, sl::Result r)
{
	if (r != sl::Result::eOk && s_logged++ < 64)
		Msg("! DLSS frame generation: %s failed (%d)", what, int(r));
}

template <typename T> bool get_proc(T*& p, const char* name)
{
	p = reinterpret_cast<T*>(GetProcAddress(s_mod, name));
	return p != nullptr;
}

bool load_interposer()
{
	wchar_t path[MAX_PATH] = {};
	GetModuleFileNameW(nullptr, path, MAX_PATH);
	if (wchar_t* slash = wcsrchr(path, L'\\'))
		slash[1] = 0;
	wcscat_s(path, L"sl.interposer.dll");
	if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES)
	{
		Msg("! DLSS frame generation: sl.interposer.dll not found next to the exe");
		return false;
	}
	// Streamline programming guide 2.1.1: only a library signed by NVIDIA is loaded
	if (!sl::security::verifyEmbeddedSignature(path))
	{
		Msg("! DLSS frame generation: sl.interposer.dll carries no valid NVIDIA signature, not loaded");
		return false;
	}
	s_mod = LoadLibraryW(path);
	if (!s_mod)
	{
		Msg("! DLSS frame generation: sl.interposer.dll could not be loaded (%u)", GetLastError());
		return false;
	}
	if (!get_proc(p_slInit, "slInit") || !get_proc(p_slShutdown, "slShutdown") ||
	    !get_proc(p_slIsFeatureSupported, "slIsFeatureSupported") || !get_proc(p_slSetFeatureLoaded, "slSetFeatureLoaded") ||
	    !get_proc(p_slSetTagForFrame, "slSetTagForFrame") || !get_proc(p_slUpgradeInterface, "slUpgradeInterface") ||
	    !get_proc(p_slSetConstants, "slSetConstants") || !get_proc(p_slGetNativeInterface, "slGetNativeInterface") ||
	    !get_proc(p_slGetFeatureFunction, "slGetFeatureFunction") || !get_proc(p_slGetNewFrameToken, "slGetNewFrameToken") ||
	    !get_proc(p_slSetD3DDevice, "slSetD3DDevice"))
	{
		Msg("! DLSS frame generation: sl.interposer.dll lacks the Streamline API");
		FreeLibrary(s_mod);
		s_mod = nullptr;
		return false;
	}
	return true;
}

void unload()
{
	if (s_up && p_slShutdown)
		p_slShutdown();
	s_up = false;
	_RELEASE(s_proxy_queue);
	_RELEASE(s_proxy_device);
	p_slGetFeatureFunction = nullptr;
	if (s_mod)
		FreeLibrary(s_mod);
	s_mod = nullptr;
}

// The frame's token (once per frame id): Streamline matches the constants, the tags and the Reflex markers by it
void take_token(u32 id)
{
	if (s_token_id == id && s_token)
		return;
	const uint32_t index = id;
	sl::FrameToken* t = nullptr;
	const sl::Result r = p_slGetNewFrameToken(t, &index);
	if (r != sl::Result::eOk || !t)
	{
		log_result("slGetNewFrameToken", r);
		return;
	}
	s_token = t;
	s_token_id = id;
}

void marker(sl::PCLMarker m, sl::FrameToken* t)
{
	if (t)
		slPCLSetMarker(m, *t);
}

void query_state()
{
	sl::DLSSGState st = {};
	const sl::Result r = slDLSSGGetState(s_vp, st, nullptr);
	if (r != sl::Result::eOk)
	{
		log_result("slDLSSGGetState", r);
		return;
	}
	s_max_frames = _max(st.numFramesToGenerateMax, 1u);
	s_dynamic_ok = st.bIsDynamicMFGSupported == sl::Boolean::eTrue;
}

// Reflex mode and frame limit (ProgrammingGuideReflex 4.0): set when they change. With DLSS-G Reflex stays on at least
// (frame generation is not offered without it). r__framelimit goes to Reflex's limiter, the engine's busy-wait steps aside
void apply_reflex()
{
	int mode = int(_min(ps_r4_reflex, 2u));
	if (s_fg && mode == 0)
		mode = 1;
	const u32 limit = ps_framelimiter > 0 ? u32(1000000 / ps_framelimiter) : 0u;
	g_framelimit_external = limit != 0;
	if (mode == s_reflex_mode && limit == s_reflex_limit)
		return;
	s_reflex_mode = mode;
	s_reflex_limit = limit;
	sl::ReflexOptions ro = {};
	ro.mode = mode == 2 ? sl::ReflexMode::eLowLatencyWithBoost : (mode == 1 ? sl::ReflexMode::eLowLatency : sl::ReflexMode::eOff);
	ro.frameLimitUs = limit;
	log_result("slReflexSetOptions", slReflexSetOptions(ro));
	Msg("* NVIDIA Reflex: %s, frame limit %d fps (0: none)", mode == 2 ? "on + boost" : (mode == 1 ? "on" : "off"),
	    limit ? ps_framelimiter : 0);
}

DirectX::XMMATRIX load(const DirectX::XMFLOAT4X4& m) { return DirectX::XMLoadFloat4x4(&m); }
DirectX::XMFLOAT4X4 to_xm(const Fmatrix& m)
{
	DirectX::XMFLOAT4X4 r;
	CopyMemory(&r, &m, sizeof(r));
	return r;
}
void store(sl::float4x4& dst, DirectX::FXMMATRIX m)
{
	DirectX::XMFLOAT4X4 f;
	DirectX::XMStoreFloat4x4(&f, m);
	CopyMemory(&dst, &f, sizeof(dst));
}
} // namespace

bool device_created(ID3D12Device* device, IDXGIAdapter1* adapter, const D3D12_COMMAND_QUEUE_DESC& desc, ID3D12CommandQueue** queue)
{
	// DLSS-G (r4_framegen dlss), or Reflex alone (frame generation off, r4_reflex on/boost), on an NVIDIA GPU. FSR's and
	// XeSS's frame generation present through their own swap chains: no Streamline then
	const bool want_fg = ps_r4_framegen == 3;
	const bool want_reflex = ps_r4_framegen == 0 && ps_r4_reflex != 0;
	if ((!want_fg && !want_reflex) || !device || !queue || !adapter)
		return false;
	{
		DXGI_ADAPTER_DESC vd = {};
		if (FAILED(adapter->GetDesc(&vd)) || vd.VendorId != 0x10DE)
			return false;
	}
	if (!load_interposer())
		return false;

	// Manual hooking: the engine keeps the system's D3D12/DXGI, Streamline sees only what it is handed
	const sl::Feature features[] = { sl::kFeatureDLSS_G, sl::kFeatureReflex, sl::kFeaturePCL };
	sl::Preferences pref = {};
	pref.showConsole = false;
	pref.logLevel = sl::LogLevel::eDefault;
	pref.logMessageCallback = sl_log;
	pref.flags = sl::PreferenceFlags::eDisableCLStateTracking | sl::PreferenceFlags::eUseManualHooking |
	             sl::PreferenceFlags::eUseFrameBasedResourceTagging;
	pref.featuresToLoad = features;
	pref.numFeaturesToLoad = _countof(features);
	pref.engine = sl::EngineType::eCustom;
	pref.engineVersion = "1.0";
	pref.projectId = "7c1d5d0e-3b4a-4f0c-9d55-6a1e2f4b8c31"; // as the engine's NGX (r4_dlss.cpp)
	pref.renderAPI = sl::RenderAPI::eD3D12;
	sl::Result r = p_slInit(pref, sl::kSDKVersion);
	if (r != sl::Result::eOk)
	{
		Msg("! DLSS frame generation: slInit failed (%d)", int(r));
		unload();
		return false;
	}
	s_up = true;

	DXGI_ADAPTER_DESC ad = {};
	adapter->GetDesc(&ad);
	sl::AdapterInfo ai = {};
	ai.deviceLUID = reinterpret_cast<uint8_t*>(&ad.AdapterLuid);
	ai.deviceLUIDSizeInBytes = sizeof(LUID);
	r = p_slIsFeatureSupported(sl::kFeatureDLSS_G, ai);
	s_fg_ok = r == sl::Result::eOk;
	if (!s_fg_ok && want_fg)
		// eErrorOSOutOfDate, eErrorDriverOutOfDate, eErrorNoSupportedAdapterFound, HWS off (the log says which)
		Msg("! DLSS frame generation: not supported on this system (%d)", int(r));
	r = p_slIsFeatureSupported(sl::kFeatureReflex, ai);
	s_reflex_ok = r == sl::Result::eOk;
	if (!s_reflex_ok)
		Msg("! NVIDIA Reflex: not supported on this system (%d)", int(r));
	if (!s_reflex_ok || (want_fg && !s_fg_ok && ps_r4_reflex == 0))
	{
		unload();
		return false;
	}
	r = p_slSetD3DDevice(device);
	if (r != sl::Result::eOk)
	{
		Msg("! DLSS frame generation: slSetD3DDevice failed (%d)", int(r));
		unload();
		return false;
	}

	// DLSS-G hooks ID3D12Device::CreateCommandQueue (sl.dlss_g's hook list): the queue comes from the proxy device; the
	// engine records on the native queue, the swap chain is created on the proxy
	s_proxy_device = device;
	s_proxy_device->AddRef();
	r = p_slUpgradeInterface(reinterpret_cast<void**>(&s_proxy_device));
	ID3D12CommandQueue* native = nullptr;
	if (r != sl::Result::eOk || FAILED(s_proxy_device->CreateCommandQueue(&desc, IID_PPV_ARGS(&s_proxy_queue))) ||
	    p_slGetNativeInterface(s_proxy_queue, reinterpret_cast<void**>(&native)) != sl::Result::eOk || !native)
	{
		Msg("! DLSS frame generation: the command queue could not be created through Streamline");
		unload();
		return false;
	}
	*queue = native;
	Msg("* Streamline %u.%u.%u up (manual hooking, sl.interposer.dll signed by NVIDIA): DLSS frame generation %s, Reflex",
	    u32(SL_VERSION_MAJOR), u32(SL_VERSION_MINOR), u32(SL_VERSION_PATCH), s_fg_ok ? "supported" : "not supported");
	return true;
}

void device_destroyed()
{
	if (!s_mod)
		return;
	unload();
}

bool reflex_wanted() { return s_up && s_reflex_ok && ps_r4_reflex != 0; }

bool create_swap_chain(IDXGIFactory* factory, ID3D12CommandQueue* queue, HWND hwnd, const DXGI_SWAP_CHAIN_DESC1* desc,
                       const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* fullscreen, IDXGISwapChain1** out, bool fg)
{
	if (!s_up || !s_proxy_queue)
	{
		if (fg)
			Msg("! DLSS frame generation: Streamline is not up (r4_framegen dlss takes effect after a restart of the game)");
		return false;
	}
	if (fg && !s_fg_ok)
	{
		Msg("! DLSS frame generation: not supported on this system, the swap chain is DXGI's");
		return false;
	}
	(void)queue;
	if (desc && desc->Format == DXGI_FORMAT_R16G16B16A16_FLOAT)
	{
		Msg("! DLSS frame generation: no FP16 swap chain support (ProgrammingGuideDLSS_G 11.0)");
		return false;
	}
	// Without frame generation sl.dlss_g is unloaded: no off-screen copy and extra queue (ProgrammingGuideDLSS_G 18.0)
	log_result("slSetFeatureLoaded", p_slSetFeatureLoaded(sl::kFeatureDLSS_G, fg));

	IDXGIFactory* proxy = factory;
	proxy->AddRef();
	sl::Result r = p_slUpgradeInterface(reinterpret_cast<void**>(&proxy));
	IDXGIFactory2* proxy2 = nullptr;
	IDXGISwapChain1* swap = nullptr;
	HRESULT hr = E_FAIL;
	if (r == sl::Result::eOk && SUCCEEDED(proxy->QueryInterface(IID_PPV_ARGS(&proxy2))))
		hr = proxy2->CreateSwapChainForHwnd(s_proxy_queue, hwnd, desc, fullscreen, nullptr, &swap);
	_RELEASE(proxy2);
	_RELEASE(proxy);
	if (FAILED(hr) || !swap)
	{
		Msg("! Streamline: the swap chain could not be created through it (%d, 0x%08x), DXGI's is used", int(r), u32(hr));
		_RELEASE(swap);
		return false;
	}
	*out = swap; // Streamline's proxy: the engine's swap chain pointer holds it

	s_swap = true;
	s_fg = fg;
	s_reflex_mode = -1;
	s_reflex_limit = u32(-1);
	apply_reflex(); // required by DLSS-G (ProgrammingGuideDLSS_G 8.0)
	s_enabled = false;
	s_had_inputs = false;
	s_set_frames = s_set_dynamic = -1;
	s_have_prev = false;
	if (!fg)
	{
		Msg("* NVIDIA Reflex: Streamline's proxy swap chain without frame generation");
		return true;
	}
	query_state();
	Msg("* DLSS frame generation: proxy swap chain, up to %u generated frames per rendered one (x%u)%s; r4_dlssg_frames %d%s",
	    s_max_frames, s_max_frames + 1, s_dynamic_ok ? ", dynamic MFG supported" : "", ps_r4_dlssg_frames,
	    ps_r4_dlssg_dynamic ? ", dynamic" : "");
	return true;
}

bool active() { return s_swap && s_fg; }
bool reflex_active() { return s_swap; }

void frame_begin()
{
	if (!s_swap || s_token_id == s_frame_id)
		return;
	apply_reflex();
	take_token(s_frame_id);
	if (s_token)
	{
		// Called in every Reflex mode, Off included (ProgrammingGuideReflex 4.0)
		log_result("slReflexSleep", slReflexSleep(*s_token));
		marker(sl::PCLMarker::eSimulationStart, s_token);
	}
}

void render_begin()
{
	if (!s_swap || s_token_id != s_frame_id || s_rendering)
		return;
	s_rendering = true;
	marker(sl::PCLMarker::eSimulationEnd, s_token);
	marker(sl::PCLMarker::eRenderSubmitStart, s_token);
}

void frame(const framegen::FrameParams& p)
{
	using namespace DirectX;
	if (!s_swap || !s_fg || !p.depth || !p.motion || !p.hudless || !p.render_w || !p.render_h)
		return;
	take_token(s_frame_id);
	if (!s_token)
		return;
	s_had_inputs = true;

	// Common constants (ProgrammingGuideDLSS_G 7.0): row-major, without the jitter. clipToPrevClip goes through
	// camera-centred views (the current camera at the origin) to keep the large world translation out of the floats
	const XMFLOAT4X4 view = to_xm(p.view), proj = to_xm(p.project);
	if (!s_have_prev || p.reset)
	{
		s_prev_view = view;
		s_prev_proj = proj;
	}
	const XMMATRIX tc = XMMatrixTranslation(p.camera_position.x, p.camera_position.y, p.camera_position.z);
	const XMMATRIX vp_cc = XMMatrixMultiply(XMMatrixMultiply(tc, load(view)), load(proj));
	const XMMATRIX vp_prev_cc = XMMatrixMultiply(XMMatrixMultiply(tc, load(s_prev_view)), load(s_prev_proj));
	const XMMATRIX clip_to_prev = XMMatrixMultiply(XMMatrixInverse(nullptr, vp_cc), vp_prev_cc);
	s_prev_view = view;
	s_prev_proj = proj;
	s_have_prev = true;

	sl::Constants c = {};
	store(c.cameraViewToClip, load(proj));
	store(c.clipToCameraView, XMMatrixInverse(nullptr, load(proj)));
	store(c.clipToLensClip, XMMatrixIdentity());
	store(c.clipToPrevClip, clip_to_prev);
	store(c.prevClipToClip, XMMatrixInverse(nullptr, clip_to_prev));
	c.jitterOffset = { p.jitter_x, p.jitter_y };
	// SSS motion vectors are UV units (current - previous); mv_scale is the upscalers' (previous - current) in pixels
	c.mvecScale = { p.mv_scale_x / float(p.render_w), p.mv_scale_y / float(p.render_h) };
	c.cameraPinholeOffset = { 0.f, 0.f };
	c.cameraPos = { p.camera_position.x, p.camera_position.y, p.camera_position.z };
	c.cameraUp = { p.camera_up.x, p.camera_up.y, p.camera_up.z };
	c.cameraRight = { p.camera_right.x, p.camera_right.y, p.camera_right.z };
	c.cameraFwd = { p.camera_forward.x, p.camera_forward.y, p.camera_forward.z };
	c.cameraNear = p.camera_near;
	c.cameraFar = p.camera_far;
	c.cameraFOV = p.camera_fov_y;
	c.cameraAspectRatio = float(p.render_w) / float(p.render_h);
	c.depthInverted = sl::Boolean::eFalse;
	c.cameraMotionIncluded = sl::Boolean::eTrue;
	c.motionVectors3D = sl::Boolean::eFalse;
	c.reset = p.reset ? sl::Boolean::eTrue : sl::Boolean::eFalse;
	c.motionVectorsJittered = sl::Boolean::eFalse;

	sl::FrameToken* token = s_token;
	const framegen::FrameParams q = p;
	HW.pContext->ExecuteNative([q, c, token](dx12::Context::NativeRecorder& r) {
		// Copied by Streamline on this command list now (eOnlyValidNow): the engine may change them before the Present
		const D3D12_RESOURCE_STATES read = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
		r.Transition(q.depth, read);
		r.Transition(q.motion, read);
		r.Transition(q.hudless, read);
		sl::Resource depth(sl::ResourceType::eTex2d, q.depth->Native(), nullptr, nullptr, u32(read));
		sl::Resource mvec(sl::ResourceType::eTex2d, q.motion->Native(), nullptr, nullptr, u32(read));
		sl::Resource hudless(sl::ResourceType::eTex2d, q.hudless->Native(), nullptr, nullptr, u32(read));
		const sl::Extent er = { 0, 0, q.render_w, q.render_h };
		const sl::Extent ed = { 0, 0, q.display_w, q.display_h };
		const sl::ResourceTag tags[] = {
			sl::ResourceTag(&depth, sl::kBufferTypeDepth, sl::ResourceLifecycle::eOnlyValidNow, &er),
			sl::ResourceTag(&mvec, sl::kBufferTypeMotionVectors, sl::ResourceLifecycle::eOnlyValidNow, &er),
			sl::ResourceTag(&hudless, sl::kBufferTypeHUDLessColor, sl::ResourceLifecycle::eOnlyValidNow, &ed),
		};
		log_result("slSetTagForFrame", p_slSetTagForFrame(*token, s_vp, tags, _countof(tags), r.List()));
		log_result("slSetConstants", p_slSetConstants(c, *token, s_vp));
	});
}

void before_present()
{
	if (!s_swap)
		return;
	// Frames presented outside the frame loop (the loading screen draws from the loading steps) take their token,
	// sleep and markers here
	if (s_token_id != s_frame_id)
	{
		frame_begin();
		render_begin();
	}
	else if (!s_rendering)
		render_begin();
	marker(sl::PCLMarker::eRenderSubmitEnd, s_token);

	if (!s_fg)
	{
		sl::FrameToken* token = s_token;
		HW.pContext->ExecuteNative([token](dx12::Context::NativeRecorder&) { marker(sl::PCLMarker::ePresentStart, token); });
		return;
	}
	// Frames without inputs (menus, loading, the upscaler off) present as they are
	const bool on = s_had_inputs;
	s_had_inputs = false;
	const int frames = _min(_max(ps_r4_dlssg_frames, 1), int(s_max_frames));
	const int dynamic = (ps_r4_dlssg_dynamic && s_dynamic_ok) ? 1 : 0;
	const bool change = on != s_enabled || (on && (frames != s_set_frames || dynamic != s_set_dynamic));
	s_enabled = on;
	if (on)
	{
		s_set_frames = frames;
		s_set_dynamic = dynamic;
	}
	const bool check = on && (++s_status_check % 300u) == 1u;
	sl::FrameToken* token = s_token;
	HW.pContext->ExecuteNative([on, change, frames, dynamic, check, token](dx12::Context::NativeRecorder&) {
		if (change)
		{
			// Takes effect at the next Present, set on the presenting thread (ProgrammingGuideDLSS_G 6.0)
			sl::DLSSGOptions o = {};
			o.mode = !on ? sl::DLSSGMode::eOff : (dynamic ? sl::DLSSGMode::eDynamic : sl::DLSSGMode::eOn);
			o.numFramesToGenerate = u32(frames);
			o.flags = sl::DLSSGFlags::eRetainResourcesWhenOff;
			o.dynamicTargetFrameRate = 0.f; // the display's refresh rate
			log_result("slDLSSGSetOptions", slDLSSGSetOptions(s_vp, o));
		}
		if (check)
		{
			sl::DLSSGState st = {};
			if (slDLSSGGetState(s_vp, st, nullptr) == sl::Result::eOk && st.status != sl::DLSSGStatus::eOk && s_logged++ < 16)
				Msg("! DLSS frame generation: status %u (sl_dlss_g.h DLSSGStatus)", u32(st.status));
		}
		marker(sl::PCLMarker::ePresentStart, token);
	});
}

void after_present()
{
	if (!s_swap)
		return;
	sl::FrameToken* token = s_token;
	s_frame_id++;
	s_rendering = false;
	// Recorded after the Present, so it runs once the swap chain has presented
	HW.pContext->ExecuteNative([token](dx12::Context::NativeRecorder&) { marker(sl::PCLMarker::ePresentEnd, token); });
}

void shutdown()
{
	if (!s_swap)
		return;
	HW.pContext->Synchronize();
	if (s_fg && s_enabled)
	{
		sl::DLSSGOptions o = {};
		o.mode = sl::DLSSGMode::eOff;
		slDLSSGSetOptions(s_vp, o);
	}
	HW.pDevice->WaitIdle();
	s_enabled = false;
	s_had_inputs = false;
	s_set_frames = s_set_dynamic = -1;
}

void release()
{
	s_swap = false;
	s_fg = false;
	g_framelimit_external = false;
	s_token = nullptr;
	s_token_id = 0;
	s_rendering = false;
}
} // namespace dlssg

#else // XR_SL_SDK

namespace dlssg
{
bool device_created(ID3D12Device*, IDXGIAdapter1*, const D3D12_COMMAND_QUEUE_DESC&, ID3D12CommandQueue**) { return false; }
void device_destroyed() {}
bool reflex_wanted() { return false; }
bool reflex_active() { return false; }
bool create_swap_chain(IDXGIFactory*, ID3D12CommandQueue*, HWND, const DXGI_SWAP_CHAIN_DESC1*, const DXGI_SWAP_CHAIN_FULLSCREEN_DESC*,
                       IDXGISwapChain1**, bool)
{
	Msg("! DLSS frame generation: this build was compiled without the NVIDIA Streamline SDK");
	return false;
}
bool active() { return false; }
void frame_begin() {}
void render_begin() {}
void frame(const framegen::FrameParams&) {}
void before_present() {}
void after_present() {}
void shutdown() {}
void release() {}
} // namespace dlssg

#endif // XR_SL_SDK
#endif // USE_DX12
