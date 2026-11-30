#include "stdafx.h"
#include "r4_dlss.h"

CDLSS g_DLSS;

// Fallback render scale per quality mode, used when NGX cannot report the optimal settings
static const float s_dlss_scale[] = { 1.f / 3.f, 0.5f, 0.58f, 2.f / 3.f, 1.f };

#ifdef XR_DLSS_SDK

#include <nvsdk_ngx_helpers.h>
#ifdef USE_DX12
#include <nvsdk_ngx_helpers_dlssd.h>
#endif

#pragma comment(lib, "nvsdk_ngx_d.lib")

// Any unique id works for custom engines
static const char* s_ngx_project_id = "7c1d5d0e-3b4a-4f0c-9d55-6a1e2f4b8c31";

static NVSDK_NGX_PerfQuality_Value to_ngx_quality(u32 quality)
{
	switch (quality)
	{
	case upscaler_quality_ultra_performance: return NVSDK_NGX_PerfQuality_Value_UltraPerformance;
	case upscaler_quality_performance: return NVSDK_NGX_PerfQuality_Value_MaxPerf;
	case upscaler_quality_balanced: return NVSDK_NGX_PerfQuality_Value_Balanced;
	case upscaler_quality_native: return NVSDK_NGX_PerfQuality_Value_DLAA;
	default: return NVSDK_NGX_PerfQuality_Value_MaxQuality;
	}
}

static void NVSDK_CONV ngx_log_callback(const char* message, NVSDK_NGX_Logging_Level, NVSDK_NGX_Feature)
{
	// NGX messages already end with a newline
	string1024 line;
	xr_strcpy(line, message ? message : "");
	const size_t len = xr_strlen(line);
	if (len && line[len - 1] == '\n')
		line[len - 1] = 0;
	Msg("[NGX] %s", line);
}

bool CDLSS::Init()
{
	if (m_initialized)
		return m_available;
	m_initialized = true;
	m_available = false;

	// Feature DLLs (nvngx_dlss.dll) are searched next to the executable
	wchar_t exe_dir[MAX_PATH] = {};
	GetModuleFileNameW(nullptr, exe_dir, MAX_PATH);
	if (wchar_t* slash = wcsrchr(exe_dir, L'\\'))
		*slash = 0;
	const wchar_t* search_paths[] = { exe_dir };

	string_path log_dir;
	FS.update_path(log_dir, "$logs$", "");
	wchar_t log_dir_w[MAX_PATH] = {};
	MultiByteToWideChar(CP_ACP, 0, log_dir, -1, log_dir_w, MAX_PATH);

	NVSDK_NGX_FeatureCommonInfo info = {};
	info.PathListInfo.Path = search_paths;
	info.PathListInfo.Length = 1;
	if (ps_r4_dlss_log)
	{
		info.LoggingInfo.LoggingCallback = ngx_log_callback;
		info.LoggingInfo.MinimumLoggingLevel = ps_r4_dlss_log > 1 ? NVSDK_NGX_LOGGING_LEVEL_VERBOSE : NVSDK_NGX_LOGGING_LEVEL_ON;
	}

#ifdef USE_DX12
	NVSDK_NGX_Result res = NVSDK_NGX_D3D12_Init_with_ProjectID(s_ngx_project_id, NVSDK_NGX_ENGINE_TYPE_CUSTOM, "1.0",
	                                                            log_dir_w, HW.pDevice->Native(), &info);
#else
	NVSDK_NGX_Result res = NVSDK_NGX_D3D11_Init_with_ProjectID(s_ngx_project_id, NVSDK_NGX_ENGINE_TYPE_CUSTOM, "1.0",
	                                                            log_dir_w, HW.pDevice, &info);
#endif
	if (NVSDK_NGX_FAILED(res))
	{
		Msg("! DLSS: NGX init failed (0x%08x). NVIDIA GPU/driver required (under Wine/Proton: dxvk-nvapi)", u32(res));
		return false;
	}
	m_ngx_ready = true;

	NVSDK_NGX_Parameter* params = nullptr;
#ifdef USE_DX12
	res = NVSDK_NGX_D3D12_GetCapabilityParameters(&params);
#else
	res = NVSDK_NGX_D3D11_GetCapabilityParameters(&params);
#endif
	if (NVSDK_NGX_FAILED(res) || !params)
	{
		Msg("! DLSS: NGX capability query failed (0x%08x)", u32(res));
		ReleaseNGX();
		return false;
	}
	m_params = params;

	int needs_driver = 0;
	unsigned int min_driver_major = 0, min_driver_minor = 0;
	NVSDK_NGX_Parameter_GetI(params, NVSDK_NGX_Parameter_SuperSampling_NeedsUpdatedDriver, &needs_driver);
	NVSDK_NGX_Parameter_GetUI(params, NVSDK_NGX_Parameter_SuperSampling_MinDriverVersionMajor, &min_driver_major);
	NVSDK_NGX_Parameter_GetUI(params, NVSDK_NGX_Parameter_SuperSampling_MinDriverVersionMinor, &min_driver_minor);
	if (needs_driver)
		Msg("! DLSS: driver update required (minimum %u.%u)", min_driver_major, min_driver_minor);

	int available = 0;
	res = NVSDK_NGX_Parameter_GetI(params, NVSDK_NGX_Parameter_SuperSampling_Available, &available);
	if (NVSDK_NGX_FAILED(res) || !available)
	{
		int init_result = 0;
		NVSDK_NGX_Parameter_GetI(params, NVSDK_NGX_Parameter_SuperSampling_FeatureInitResult, &init_result);
		Msg("! DLSS: Super Resolution not available (init result 0x%08x). Is nvngx_dlss.dll next to the exe?", u32(init_result));
		ReleaseNGX();
		return false;
	}

	Msg("* DLSS: NGX initialized, Super Resolution available");
	m_available = true;
	return true;
}

// Releases NGX but keeps m_initialized, so a failed Init() is not retried on every vid_restart
void CDLSS::ReleaseNGX()
{
	ReleaseFeature();
	if (m_params)
	{
#ifdef USE_DX12
		NVSDK_NGX_D3D12_DestroyParameters((NVSDK_NGX_Parameter*)m_params);
#else
		NVSDK_NGX_D3D11_DestroyParameters((NVSDK_NGX_Parameter*)m_params);
#endif
		m_params = nullptr;
	}
	if (m_ngx_ready)
	{
#ifdef USE_DX12
		NVSDK_NGX_D3D12_Shutdown1(HW.pDevice->Native());
#else
		NVSDK_NGX_D3D11_Shutdown1(HW.pDevice);
#endif
	}
	m_ngx_ready = false;
	m_available = false;
}

void CDLSS::Shutdown()
{
	ReleaseNGX();
	m_initialized = false;
}

void CDLSS::GetRenderSize(u32 out_w, u32 out_h, u32 quality, u32& render_w, u32& render_h)
{
	quality = _min(quality, u32(upscaler_quality_native));
	render_w = u32(iFloor(float(out_w) * s_dlss_scale[quality] + 0.5f));
	render_h = u32(iFloor(float(out_h) * s_dlss_scale[quality] + 0.5f));

	if (m_available && m_params && quality != upscaler_quality_native)
	{
		unsigned int opt_w = 0, opt_h = 0, max_w = 0, max_h = 0, min_w = 0, min_h = 0;
		float sharpness = 0.f;
		NVSDK_NGX_Result res = NGX_DLSS_GET_OPTIMAL_SETTINGS((NVSDK_NGX_Parameter*)m_params, out_w, out_h,
		                                                     to_ngx_quality(quality), &opt_w, &opt_h, &max_w, &max_h,
		                                                     &min_w, &min_h, &sharpness);
		if (NVSDK_NGX_SUCCEED(res) && opt_w && opt_h)
		{
			render_w = opt_w;
			render_h = opt_h;
		}
	}

	render_w = _max(render_w, 1u);
	render_h = _max(render_h, 1u);
}

void CDLSS::ClampRenderSize(u32 out_w, u32 out_h, u32 quality, u32& render_w, u32& render_h)
{
	if (!m_available || !m_params || quality == upscaler_quality_native)
		return;
	unsigned int opt_w = 0, opt_h = 0, max_w = 0, max_h = 0, min_w = 0, min_h = 0;
	float sharpness = 0.f;
	NVSDK_NGX_Result res = NGX_DLSS_GET_OPTIMAL_SETTINGS((NVSDK_NGX_Parameter*)m_params, out_w, out_h,
	                                                     to_ngx_quality(quality), &opt_w, &opt_h, &max_w, &max_h,
	                                                     &min_w, &min_h, &sharpness);
	if (!NVSDK_NGX_SUCCEED(res))
		return;
	if (min_w && min_h)
	{
		render_w = _max(render_w, u32(min_w));
		render_h = _max(render_h, u32(min_h));
	}
	if (max_w && max_h)
	{
		render_w = _min(render_w, u32(max_w));
		render_h = _min(render_h, u32(max_h));
	}
}

bool CDLSS::CreateFeature(u32 render_w, u32 render_h, u32 out_w, u32 out_h, u32 quality)
{
	ReleaseFeature();
	if (!m_available)
		return false;

	NVSDK_NGX_DLSS_Create_Params create = {};
	create.Feature.InWidth = render_w;
	create.Feature.InHeight = render_h;
	create.Feature.InTargetWidth = out_w;
	create.Feature.InTargetHeight = out_h;
	create.Feature.InPerfQualityValue = to_ngx_quality(quality);
	// Input is the tonemapped LDR scene; motion vectors come from SSS at render resolution, without jitter
	create.InFeatureCreateFlags = NVSDK_NGX_DLSS_Feature_Flags_MVLowRes;

	// The model (r4_dlss_preset): 0 leaves NVIDIA's default per quality mode
	{
		extern u32 ps_r4_dlss_preset;
		NVSDK_NGX_Parameter* p = (NVSDK_NGX_Parameter*)m_params;
		const unsigned int preset = ps_r4_dlss_preset;
		NVSDK_NGX_Parameter_SetUI(p, NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_DLAA, preset);
		NVSDK_NGX_Parameter_SetUI(p, NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_UltraQuality, preset);
		NVSDK_NGX_Parameter_SetUI(p, NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_Quality, preset);
		NVSDK_NGX_Parameter_SetUI(p, NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_Balanced, preset);
		NVSDK_NGX_Parameter_SetUI(p, NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_Performance, preset);
		NVSDK_NGX_Parameter_SetUI(p, NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_UltraPerformance, preset);
		if (preset)
			Msg("* DLSS: render preset %c", char('A' + preset - 1));
	}

	NVSDK_NGX_Handle* handle = nullptr;
#ifdef USE_DX12
	// RTX: DLSS Ray Reconstruction in place of DLSS SR (rt_rr 1, ray tracing on): one network denoises the RT signals
	// and upscales; the RT passes then hand it raw signals (g_rtx_rr_live). Same place in the frame as SR: after the
	// post-processing of SSS/Atmospherics, on the tonemapped scene. nvngx_dlssd.dll next to the exe
	{
		extern int ps_rtx_rr;
		extern int ps_rtx_enable;
		extern bool g_rtx_rr_live;
		g_rtx_rr_live = false;
		m_rr = false;
		int rr_available = 0;
		NVSDK_NGX_Parameter_GetI((NVSDK_NGX_Parameter*)m_params, NVSDK_NGX_Parameter_SuperSamplingDenoising_Available, &rr_available);
		if (ps_rtx_rr && ps_rtx_enable)
		{
			NVSDK_NGX_DLSSD_Create_Params rc = {};
			rc.InDenoiseMode = NVSDK_NGX_DLSS_Denoise_Mode_DLUnified;
			rc.InRoughnessMode = NVSDK_NGX_DLSS_Roughness_Mode_Packed;
			rc.InUseHWDepth = NVSDK_NGX_DLSS_Depth_Type_HW;
			rc.InWidth = render_w; rc.InHeight = render_h;
			rc.InTargetWidth = out_w; rc.InTargetHeight = out_h;
			rc.InPerfQualityValue = to_ngx_quality(quality);
			rc.InFeatureCreateFlags = NVSDK_NGX_DLSS_Feature_Flags_MVLowRes;
			NVSDK_NGX_Result rr_res = NVSDK_NGX_Result_Fail;
			NVSDK_NGX_Parameter* rp = (NVSDK_NGX_Parameter*)m_params;
			HW.pContext->ExecuteNative([&](dx12::Context::NativeRecorder& r) {
				rr_res = NGX_D3D12_CREATE_DLSSD_EXT(r.List(), 1, 1, &handle, rp, &rc);
			});
			HW.pContext->Synchronize();
			if (NVSDK_NGX_SUCCEED(rr_res) && handle)
			{
				m_rr = true;
				g_rtx_rr_live = true;
				m_handle = handle;
				m_eval_failures = 0;
				m_eval_failed = false;
				Msg("* DLSS: Ray Reconstruction created, %ux%u -> %ux%u, quality %u", render_w, render_h, out_w, out_h, quality);
				return true;
			}
			Msg("! DLSS: Ray Reconstruction not created (0x%08x, available %d): DLSS SR instead (nvngx_dlssd.dll next to the exe?)",
			    u32(rr_res), rr_available);
			handle = nullptr;
		}
	}
	// Recorded on the frame's command list (node masks 1: single GPU), submitted right away; the context's recording
	// thread runs it, this one waits for it
	NVSDK_NGX_Result res = NVSDK_NGX_Result_Fail;
	NVSDK_NGX_Parameter* params = (NVSDK_NGX_Parameter*)m_params;
	HW.pContext->ExecuteNative([&](dx12::Context::NativeRecorder& r) {
		res = NGX_D3D12_CREATE_DLSS_EXT(r.List(), 1, 1, &handle, params, &create);
	});
	HW.pContext->Synchronize();
#else
	NVSDK_NGX_Result res = NGX_D3D11_CREATE_DLSS_EXT(HW.pContext, &handle, (NVSDK_NGX_Parameter*)m_params, &create);
#endif
	if (NVSDK_NGX_FAILED(res) || !handle)
	{
		Msg("! DLSS: feature creation failed (0x%08x) for %ux%u -> %ux%u", u32(res), render_w, render_h, out_w, out_h);
		return false;
	}

	m_handle = handle;
	m_eval_failures = 0;
	m_eval_failed = false;
	Msg("* DLSS: feature created, %ux%u -> %ux%u, quality %u", render_w, render_h, out_w, out_h, quality);
	return true;
}

void CDLSS::ReleaseFeature()
{
	{
		extern bool g_rtx_rr_live;
		g_rtx_rr_live = false;
		m_rr = false;
	}
	if (m_handle)
	{
#ifdef USE_DX12
		// The feature's resources may still be in use by frames in flight
		if (HW.pDevice)
			HW.pDevice->WaitIdle();
		NVSDK_NGX_D3D12_ReleaseFeature((NVSDK_NGX_Handle*)m_handle);
#else
		NVSDK_NGX_D3D11_ReleaseFeature((NVSDK_NGX_Handle*)m_handle);
#endif
		m_handle = nullptr;
	}
}

bool CDLSS::Evaluate(const UpscalerEvalParams& p)
{
	if (!m_handle)
		return false;
#ifdef USE_DX12
	if (m_rr)
	{
		if (!p.rr_diffuse || !p.rr_specular || !p.rr_normals)
			return false;
		const bool failed_before = m_eval_failed.exchange(false);
		struct Mats { float w2v[16]; float v2c[16]; } mats;
		memcpy(mats.w2v, p.world_to_view, sizeof(mats.w2v));
		memcpy(mats.v2c, p.view_to_clip, sizeof(mats.v2c));
		dx12::Resource* color = p.color; dx12::Resource* output = p.output; dx12::Resource* depth = p.depth;
		dx12::Resource* motion = p.motion; dx12::Resource* reactive = p.reactive;
		dx12::Resource* diff = p.rr_diffuse; dx12::Resource* spec = p.rr_specular; dx12::Resource* nrm = p.rr_normals;
		NVSDK_NGX_Handle* handle = (NVSDK_NGX_Handle*)m_handle;
		NVSDK_NGX_Parameter* params = (NVSDK_NGX_Parameter*)m_params;
		const UpscalerEvalParams q = p;
		HW.pContext->ExecuteNative([this, q, mats, color, output, depth, motion, reactive, diff, spec, nrm, handle, params](dx12::Context::NativeRecorder& r) mutable {
			const D3D12_RESOURCE_STATES rd = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
			r.Transition(color, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
			r.Transition(depth, rd);
			r.Transition(motion, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
			if (reactive)
				r.Transition(reactive, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
			r.Transition(diff, rd); r.Transition(spec, rd); r.Transition(nrm, rd);
			r.Transition(output, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
			NVSDK_NGX_D3D12_DLSSD_Eval_Params e = {};
			e.pInColor = color->Native();
			e.pInOutput = output->Native();
			e.pInDepth = depth->Native();
			e.pInMotionVectors = motion->Native();
			e.pInBiasCurrentColorMask = reactive ? reactive->Native() : nullptr;
			e.pInDiffuseAlbedo = diff->Native();
			e.pInSpecularAlbedo = spec->Native();
			e.pInNormals = nrm->Native();
			e.pInRoughness = nrm->Native(); // packed in the normals' w (InRoughnessMode packed)
			e.InJitterOffsetX = q.jitter_x;
			e.InJitterOffsetY = q.jitter_y;
			e.InMVScaleX = q.mv_scale_x;
			e.InMVScaleY = q.mv_scale_y;
			e.InRenderSubrectDimensions.Width = q.render_w;
			e.InRenderSubrectDimensions.Height = q.render_h;
			e.InReset = q.reset ? 1 : 0;
			e.InFrameTimeDeltaInMsec = q.frame_time_ms;
			e.pInWorldToViewMatrix = mats.w2v;
			e.pInViewToClipMatrix = mats.v2c;
			const NVSDK_NGX_Result res = NGX_D3D12_EVALUATE_DLSSD_EXT(r.List(), handle, params, &e);
			if (NVSDK_NGX_FAILED(res))
			{
				if (m_eval_failures++ < 8)
					Msg("! DLSS: Ray Reconstruction evaluate failed (0x%08x)", u32(res));
				m_eval_failed = true;
			}
		});
		return !failed_before;
	}
#endif

#ifdef USE_DX12
	// The resources are set where the evaluation is recorded
	NVSDK_NGX_D3D12_DLSS_Eval_Params eval = {};
#else
	NVSDK_NGX_D3D11_DLSS_Eval_Params eval = {};
	eval.Feature.pInColor = p.color;
	eval.Feature.pInOutput = p.output;
	eval.pInDepth = p.depth;
	eval.pInMotionVectors = p.motion;
	eval.pInBiasCurrentColorMask = p.reactive;
#endif
	eval.InJitterOffsetX = p.jitter_x;
	eval.InJitterOffsetY = p.jitter_y;
	eval.InMVScaleX = p.mv_scale_x;
	eval.InMVScaleY = p.mv_scale_y;
	eval.InRenderSubrectDimensions.Width = p.render_w;
	eval.InRenderSubrectDimensions.Height = p.render_h;
	eval.InReset = p.reset ? 1 : 0;
	eval.InFrameTimeDeltaInMsec = p.frame_time_ms;

#ifdef USE_DX12
	// Recorded in order with the frame's commands (on the context's recording thread when threaded): a failure is
	// known there, and this call reports the one of the frame before
	const bool failed_before = m_eval_failed.exchange(false);
	dx12::Resource* color = p.color;
	dx12::Resource* output = p.output;
	dx12::Resource* depth = p.depth;
	dx12::Resource* motion = p.motion;
	dx12::Resource* reactive = p.reactive;
	NVSDK_NGX_Handle* handle = (NVSDK_NGX_Handle*)m_handle;
	NVSDK_NGX_Parameter* params = (NVSDK_NGX_Parameter*)m_params;
	HW.pContext->ExecuteNative([this, eval, color, output, depth, motion, reactive, handle, params](dx12::Context::NativeRecorder& r) mutable {
		// NGX expects the inputs readable by compute and the output as UAV; the context's tracking follows
		r.Transition(color, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
		r.Transition(depth, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
		r.Transition(motion, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
		if (reactive)
			r.Transition(reactive, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
		r.Transition(output, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		eval.Feature.pInColor = color ? color->Native() : nullptr;
		eval.Feature.pInOutput = output ? output->Native() : nullptr;
		eval.pInDepth = depth ? depth->Native() : nullptr;
		eval.pInMotionVectors = motion ? motion->Native() : nullptr;
		eval.pInBiasCurrentColorMask = reactive ? reactive->Native() : nullptr;
		const NVSDK_NGX_Result res = NGX_D3D12_EVALUATE_DLSS_EXT(r.List(), handle, params, &eval);
		if (NVSDK_NGX_FAILED(res))
		{
			// Don't flood the log if every frame fails
			if (m_eval_failures++ < 8)
				Msg("! DLSS: evaluate failed (0x%08x)", u32(res));
			m_eval_failed = true;
		}
	});
	return !failed_before;
#else
	NVSDK_NGX_Result res = NGX_D3D11_EVALUATE_DLSS_EXT(HW.pContext, (NVSDK_NGX_Handle*)m_handle,
	                                                   (NVSDK_NGX_Parameter*)m_params, &eval);
	if (NVSDK_NGX_FAILED(res))
	{
		// Don't flood the log if every frame fails
		if (m_eval_failures++ < 8)
			Msg("! DLSS: evaluate failed (0x%08x)", u32(res));
		return false;
	}
	return true;
#endif
}

#else // XR_DLSS_SDK

bool CDLSS::Init()
{
	Msg("! DLSS: this build was compiled without the NVIDIA NGX SDK");
	m_initialized = true;
	m_available = false;
	return false;
}

void CDLSS::ReleaseNGX() {}

void CDLSS::Shutdown()
{
	m_initialized = false;
	m_available = false;
}

void CDLSS::GetRenderSize(u32 out_w, u32 out_h, u32, u32& render_w, u32& render_h)
{
	render_w = out_w;
	render_h = out_h;
}

void CDLSS::ClampRenderSize(u32, u32, u32, u32&, u32&) {}
bool CDLSS::CreateFeature(u32, u32, u32, u32, u32) { return false; }
void CDLSS::ReleaseFeature() {}
bool CDLSS::Evaluate(const UpscalerEvalParams&) { return false; }

#endif // XR_DLSS_SDK
