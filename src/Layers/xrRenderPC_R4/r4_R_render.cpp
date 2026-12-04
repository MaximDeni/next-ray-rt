#include "stdafx.h"
#ifdef USE_DX12
#include "r4_rtx.h"
#endif
#include "r4_hiz.h"
#include "r4_tex_stream.h"
#include "../../xrEngine/igame_persistent.h"
#include "../xrRender/FBasicVisual.h"
#include "../../xrEngine/customhud.h"
#include "../../xrEngine/xr_object.h"
#include "../xrRender/SkeletonCustom.h"
#include "../../xrParticles/ParticlesAsyncManager.h"

#include "../xrRender/QueryHelper.h"

void CRender::render_menu()
{
	PIX_EVENT(render_menu);
	//	Globals
	RCache.set_CullMode(CULL_CCW);
	RCache.set_Stencil(FALSE);
	RCache.set_ColorWriteEnable();

	// Upscaler: rt_Generic_0/1 are at render resolution, draw the menu UI straight to the
	// output (without the distortion effect) instead of squeezing it into the smaller targets
	if (Target->upscale_enabled())
	{
		Target->u_setrt(Device.dwRenderWidth, Device.dwRenderHeight, HW.pBaseRT, NULL, NULL, HW.pBaseZB);
		rmNormal();
		g_pGamePersistent->OnRenderPPUI_main(); // PP-UI
		return;
	}

	// Main Render
	{
		Target->u_setrt(Target->rt_Generic_0, 0, 0, HW.pBaseZB); // LDR RT
		g_pGamePersistent->OnRenderPPUI_main(); // PP-UI
	}

	// Distort
	{
		FLOAT ColorRGBA[4] = {127.0f / 255.0f, 127.0f / 255.0f, 0.0f, 127.0f / 255.0f};
		Target->u_setrt(Target->rt_Generic_1, 0, 0, HW.pBaseZB); // Now RT is a distortion mask
		HW.pContext->ClearRenderTargetView(Target->rt_Generic_1->pRT, ColorRGBA);
		g_pGamePersistent->OnRenderPPUI_PP(); // PP-UI
	}

	// Actual Display
	Target->u_setrt(Device.dwRenderWidth, Device.dwRenderHeight, HW.pBaseRT,NULL,NULL, HW.pBaseZB);
	RCache.set_Shader(Target->s_menu);
	RCache.set_Geometry(Target->g_menu);

	Fvector2 p0, p1;
	u32 Offset;
	auto C = color_rgba(255, 255, 255, 255);
	float _w = float(Device.dwRenderWidth);
	float _h = float(Device.dwRenderHeight);
	float d_Z = EPS_S;
	float d_W = 1.f;
	p0.set(.5f / _w, .5f / _h);
	p1.set((_w + .5f) / _w, (_h + .5f) / _h);

	FVF::TL* pv = (FVF::TL*)RCache.Vertex.Lock(4, Target->g_menu->vb_stride, Offset);
	pv->set(EPS, float(_h + EPS), d_Z, d_W, C, p0.x, p1.y);
	pv++;
	pv->set(EPS, EPS, d_Z, d_W, C, p0.x, p0.y);
	pv++;
	pv->set(float(_w + EPS), float(_h + EPS), d_Z, d_W, C, p1.x, p1.y);
	pv++;
	pv->set(float(_w + EPS), EPS, d_Z, d_W, C, p1.x, p0.y);
	pv++;
	RCache.Vertex.Unlock(4, Target->g_menu->vb_stride);
	RCache.Render(D3DPT_TRIANGLELIST, Offset, 0, 4, 0, 2);
}

extern u32 g_r;

// r4_cull_freeze 1: the main view keeps culling (frustum, sectors, occlusion, screen size) from where the camera was when
// it was turned on, while the frame is drawn from wherever the camera is now: fly out and see what is drawn. Not saved
int ps_r4_cull_freeze = 0;
extern const Fvector* r_cull_view_pos;
namespace
{
	bool s_freeze_have = false;
	Fmatrix s_freeze_full;
	Fvector s_freeze_pos;
	CSector* s_freeze_sector = nullptr;
}

void CRender::Render()
{
	RCache.constants_epoch++; // per-frame constant handlers run once per render (R_constant_setup::per_frame)
	PIX_EVENT(CRender_Render);

	rmNormal();

	bool _menu_pp = g_pGamePersistent ? g_pGamePersistent->OnRenderPPUI_query() : false;
	if (_menu_pp)
	{
		render_menu();
		return;
	};

	IMainMenu* pMainMenu = g_pGamePersistent ? g_pGamePersistent->m_pMainMenu : 0;
	bool bMenu = pMainMenu ? pMainMenu->CanSkipSceneRendering() : false;

	if (!(g_pGameLevel && g_hud)
		|| bMenu)
	{
		Target->u_setrt(Device.dwRenderWidth, Device.dwRenderHeight, HW.pBaseRT,NULL,NULL, HW.pBaseZB);
		return;
	}

	if (m_bFirstFrameAfterReset)
	{
		for (light* L : v_all_lights)//critical!!!
			L->m_moving_frames = 0;

		m_bFirstFrameAfterReset = false;
		return;
	}

	// Upscaler: render the scene at the internal resolution until Target->phase_upscale() upscales it.
	// The guard restores the output resolution if the frame leaves early.
	Target->upscale_begin_scene();
	struct upscale_scene_guard
	{
		CRenderTarget* T;
		~upscale_scene_guard() { T->upscale_end_scene(); }
	} upscale_guard = { Target };

	//.	VERIFY					(g_pGameLevel && g_pGameLevel->pHUD);

	// Configure
	RImplementation.o.distortion = FALSE; // disable distorion
	Fcolor sun_color = ((light*)Lights.sun_adapted._get())->color;
	BOOL bSUN = ps_r2_ls_flags.test(R2FLAG_SUN) && (u_diffuse2s(sun_color.r, sun_color.g, sun_color.b)>EPS) && !Core.ParamsData.test(ECoreParams::r4_dev);
	if (o.sunstatic) bSUN = FALSE;
	// Msg						("sstatic: %s, sun: %s",o.sunstatic?;"true":"false", bSUN?"true":"false");

	// The culling view: the camera's, or the frozen one (r4_cull_freeze)
	const bool freeze = ps_r4_cull_freeze && !Device.m_SecondViewport.IsSVPFrame() && RImplementation.pLastSector;
	if (freeze && !s_freeze_have)
	{
		s_freeze_have = true;
		s_freeze_full.set(Device.mFullTransform);
		s_freeze_pos.set(Device.vCameraPosition);
		s_freeze_sector = RImplementation.pLastSector;
	}
	if (!ps_r4_cull_freeze)
		s_freeze_have = false;
	hiz::set_frozen(s_freeze_have);
	r_cull_view_pos = freeze ? &s_freeze_pos : nullptr;
	Fmatrix cull_full = freeze ? s_freeze_full : Device.mFullTransform;
	Fvector cull_pos = freeze ? s_freeze_pos : Device.vCameraPosition;
	CSector* cull_sector = freeze ? s_freeze_sector : RImplementation.pLastSector;

	// HOM
	ViewBase.CreateFromMatrix(cull_full, FRUSTUM_P_LRTB + FRUSTUM_P_FAR);
	if (!freeze)
		HOM.MT_RENDER();

	Target->phase_scene_prepare();


	//******* Main calc - DEFERRER RENDERER
	phase = PHASE_NORMAL;
	
	/*if (RImplementation.o.ssfx_core) // SSS23: DEPRECATED
	{
		// HUD Masking rendering
		FLOAT ColorRGBA[4] = { 1.0f, 0.0f, 0.0f, 1.0f };
		HW.pContext->ClearRenderTargetView(Target->rt_ssfx_hud->pRT, ColorRGBA);

		Target->u_setrt(Target->rt_ssfx_hud, NULL, NULL, HW.pBaseZB);
		r_dsgraph_render_hud(true);

		// Reset Depth
		HW.pContext->ClearDepthStencilView(HW.pBaseZB, D3D_CLEAR_DEPTH, 1.0f, 0);
	}*/

    // Occlusion culling: the 3D scope's view isn't tested against the main view's depth
    const bool hiz_frame = !Device.m_SecondViewport.IsSVPFrame() && !RImplementation.o.dx10_msaa;
    hiz::frame_begin(hiz_frame);
    if (hiz_frame)
        tex_stream::frame_begin();
    GMBase.traverse(cull_sector, ViewBase, cull_pos, cull_full);
    GMBase.r_dsgraph_capture_static();
    GMBase.r_dsgraph_capture_dynamic();

    if (RImplementation.o.ssfx_motionvectors)
    {
        PIX_EVENT(SSFX_MOTION_VECTORS);
        Target->u_setrt(Device.dwRenderWidth, Device.dwRenderHeight, 0, 0, Target->rt_ssfx_motion_vectors->pRT, 0);

        FLOAT ColorRGBA[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        HW.pContext->ClearRenderTargetView(Target->rt_ssfx_motion_vectors->pRT, ColorRGBA);

        RCache.set_Stencil(FALSE);
        g_pGamePersistent->Environment().RenderSky(true);

        RCache.Index.Flush();
        RCache.Vertex.Flush();

        RCache.set_xform_world(Fidentity);
    }

	if (ps_r2_ls_flags.test(R2FLAG_TERRAIN_PREPASS))
	{
		Target->u_setrt(Device.dwRenderWidth, Device.dwRenderHeight, NULL, NULL, NULL, !RImplementation.o.dx10_msaa ? HW.pBaseZB : Target->rt_MSAADepth->pZRT);
	}

	//******* Main render :: PART-0	-- first
	{
		PIX_EVENT(DEFER_PART0_SPLIT);
		// level, SPLIT
		Target->phase_scene_begin();
		{ PIX_EVENT(STATIC_GEOMETRY); GMBase.r_dsgraph_render_static(0); }
		{ PIX_EVENT(DYNAMIC_OBJECTS); GMBase.r_dsgraph_render_dynamic(0); }
		Target->disable_aniso();
		// Scene depth without HUD, for the occlusion culling of a later frame
		if (hiz_frame)
			hiz::capture(HW.pBaseZB, Device.mFullTransform);
	}

	//  Redotix99: for 3D Shader Based Scopes 	
	if (scope_3D_fake_enabled)
	{
		ID3DResource* zbuffer_res;
		HW.pBaseZB->GetResource(&zbuffer_res);
		HW.pContext->CopyResource(RImplementation.Target->rt_tempzb->pSurface, zbuffer_res);
#ifdef USE_DX12
		_RELEASE(zbuffer_res);
#endif
	}

	if (RImplementation.o.dx10_msaa)
		RCache.set_ZB(RImplementation.Target->rt_MSAADepth->pZRT);

	{
		PIX_EVENT(DEFER_TEST_LIGHT_VIS);
		//******* Occlusion testing of volume-limited light-sources
		Target->phase_occq();
		LP_normal.clear();
		LP_pending.clear();
		GMBase.r_dsgraph_capture_lights();
	}

	//******* Main render :: PART-1 (second)
	{
		PIX_EVENT(DEFER_PART1_SPLIT);
		// level
		Target->phase_scene_begin();
		GMBase.r_dsgraph_capture_hud();
		{ PIX_EVENT(HUD_WEAPON); GMBase.r_dsgraph_render_hud(); }
		{ PIX_EVENT(LODS); GMBase.r_dsgraph_render_lods(true,true); }
		if (Details) { PIX_EVENT(GRASS); Details->Render(); }
		Target->phase_scene_end();
	}

	// Wall marks
	if (Wallmarks)
	{
		PIX_EVENT(DEFER_WALLMARKS);
		Target->phase_wallmarks();

		Wallmarks->Render(); // wallmarks has priority as normal geometry
	}

	// full screen pass to mark msaa-edge pixels in highest stencil bit
	if (RImplementation.o.dx10_msaa)
	{
		PIX_EVENT(MARK_MSAA_EDGES);
		Target->mark_msaa_edges();
	}

	//	TODO: DX10: Implement DX10 rain.
	if (ps_r2_ls_flags.test(R3FLAG_DYN_WET_SURF))
	{
		PIX_EVENT(DEFER_RAIN);
		render_rain();
	}

	{
		// Save previus and current matrices
		{
			static Fmatrix mm_saved_viewproj;

			if (!Device.m_SecondViewport.IsSVPFrame())
			{
				Target->Matrix_previous.mul(mm_saved_viewproj, Device.mInvView);
				Target->Matrix_current.set(Device.mProject);
				mm_saved_viewproj.set(Device.mFullTransform);
			}
		}

		if (RImplementation.o.ssfx_sss && !Device.m_SecondViewport.IsSVPFrame())
		{
			static bool sss_rendered, sss_extended_rendered;

			// SSS Shadows
#ifdef USE_DX12
			const bool rt_sun_sss = rtx::sun_will_run(); // RT shadows replace the SSFX screen space shadows
			const bool rt_lights_sss = rtx::lights_will_run();
#else
			const bool rt_sun_sss = false, rt_lights_sss = false;
#endif
			if (ps_ssfx_sss_quality.z > 0 && !rt_sun_sss)
			{
				PIX_EVENT(SSFX_SSS_SHADOWS);
				Target->phase_ssfx_sss();
				sss_rendered = true;
			}
			else
			{
				if (sss_rendered) // Clear buffer
				{
					sss_rendered = false;
					FLOAT ColorRGBA[4] = { 1,1,1,1 };
					HW.pContext->ClearRenderTargetView(Target->rt_ssfx_sss->pRT, ColorRGBA);
				}
			}

			if (ps_ssfx_sss_quality.w > 0 && !rt_lights_sss)
			{
				// Extra lights
				PIX_EVENT(SSFX_SSS_EXTRA_LIGHTS);
				Target->phase_ssfx_sss_ext(RImplementation.LP_normal);
				sss_extended_rendered = true;
			}
			else
			{
				if (sss_extended_rendered) // Clear buffer
				{
					sss_extended_rendered = false;
					FLOAT ColorRGBA[4] = { 1,1,1,1 };
					HW.pContext->ClearRenderTargetView(Target->rt_ssfx_sss_tmp->pRT, ColorRGBA);
				}
			}
		}
	}

#ifdef USE_DX12
	// RTX: build the medium even at night, before either sun or local-light accumulation.
	// each RT pass has a GPU scope of its own (stat_gpu_passes)
	{ PIX_EVENT(rtx_scene_update); rtx::scene_update(Target); }
	{ PIX_EVENT(rtx_lights_prepare); rtx::prepare_lights(); }
	{ PIX_EVENT(rtx_primary_hits); rtx::primary_hits(Target); }
	{ PIX_EVENT(rtx_materials); rtx::materials(Target); }
	if (bSUN) { PIX_EVENT(rtx_sun_shadows); rtx::sun_shadows(Target); }
	{ PIX_EVENT(rtx_sun_volume); rtx::sun_volume(Target); }
	{ PIX_EVENT(rtx_fog_volume); rtx::fog_volume(Target); }
	{ PIX_EVENT(rtx_part_lights); rtx::part_lights(Target); }
	{ PIX_EVENT(rtx_restir_di); rtx::restir_di(Target); }
#endif
	// Directional light - fucking sun
	if (bSUN) //bSUN && Device.dwFrame & 1 --Delayed sun update. Worth to check it in future
	{
		PIX_EVENT(DEFER_SUN);
		RImplementation.stats.l_visible ++;
		render_sun_cascades();
		Target->increment_light_marker();
		Target->accum_direct_blend();
	}


	phase = PHASE_NORMAL;

	{
		PIX_EVENT(DEFER_SELF_ILLUM);
		Target->phase_accumulator();
		// Render emissive geometry, stencil - write 0x0 at pixel pos
		RCache.set_xform_project(Device.mProject);
		RCache.set_xform_view(Device.mView);
		// Stencil - write 0x1 at pixel pos - 
		if (!RImplementation.o.dx10_msaa)
			RCache.set_Stencil(TRUE, D3DCMP_ALWAYS, 0x01, 0xff, 0xff, D3DSTENCILOP_KEEP, D3DSTENCILOP_REPLACE,
			                   D3DSTENCILOP_KEEP);
		else
			RCache.set_Stencil(TRUE, D3DCMP_ALWAYS, 0x01, 0xff, 0x7f, D3DSTENCILOP_KEEP, D3DSTENCILOP_REPLACE,
			                   D3DSTENCILOP_KEEP);
		//RCache.set_Stencil				(TRUE,D3DCMP_ALWAYS,0x00,0xff,0xff,D3DSTENCILOP_KEEP,D3DSTENCILOP_REPLACE,D3DSTENCILOP_KEEP);
		RCache.set_CullMode(CULL_CCW);
		RCache.set_ColorWriteEnable();
		GMBase.r_dsgraph_render_emissive(RImplementation.o.ssfx_bloom ? false : true);
	}

	if (RImplementation.o.ssfx_bloom)
	{
		// Render Emissive on `rt_ssfx_bloom_emissive`
		PIX_EVENT(SSFX_BLOOM_EMISSIVE);
		FLOAT ColorRGBA[4] = { 0,0,0,0 };
		HW.pContext->ClearRenderTargetView(Target->rt_ssfx_bloom_emissive->pRT, ColorRGBA);
		Target->u_setrt(Target->rt_ssfx_bloom_emissive, NULL, NULL, !RImplementation.o.dx10_msaa ? HW.pBaseZB : Target->rt_MSAADepth->pZRT);
		GMBase.r_dsgraph_render_emissive(true, true);
	}

	// Lighting, non dependant on OCCQ
	{
		PIX_EVENT(DEFER_LIGHT_NO_OCCQ);
		Target->phase_accumulator();
		render_lights(LP_normal);
	}

	// Lighting, dependant on OCCQ
	{
		PIX_EVENT(DEFER_LIGHT_OCCQ);
		render_lights(LP_pending);
	}
#ifdef USE_DX12
	{ PIX_EVENT(rtx_restir_apply); rtx::restir_apply(Target); }
#endif

	{
		PIX_EVENT(SSFX_VOLUMETRIC_BLUR);
		if (RImplementation.o.ssfx_volumetric)
			Target->phase_ssfx_volumetric_blur();
	}

	phase = PHASE_NORMAL;

	// Postprocess
	{
		PIX_EVENT(DEFER_LIGHT_COMBINE);
		Target->phase_combine();
	}

	if (Details)
		Details->details_clear();

	if (g_hud)
	{
        PROF_EVENT("render_hud");
		PIX_EVENT(HUD_UI);
		if (g_hud->RenderActiveItemUIQuery())
		{
			Target->upscale_hud_ui_depth();
			GMBase.r_dsgraph_render_hud_ui();
		}
		if (g_hud->RenderCamAttachedUIQuery())
		{
			Target->upscale_hud_ui_depth();
			GMBase.r_dsgraph_render_cam_ui();
		}
	}

}
#include "../xrRender/CHudInitializer.h"

void CRender::render_forward()
{
	RImplementation.o.distortion = RImplementation.o.distortion_enabled; // enable distorion

	//******* Main render - second order geometry (the one, that doesn't support deffering)
	//.todo: should be done inside "combine" with estimation of of luminance, tone-mapping, etc.
	{
		// level
		phase = PHASE_NORMAL;
		//	Igor: we don't want to render old lods on next frame.
		GMBase.r_dsgraph_render_static(1); // normal level, secondary priority
		CParticlesAsync::Wait();
		GMBase.r_dsgraph_render_dynamic(1);
		GMBase.fade_render(); // faded-portals
		GMBase.r_dsgraph_render_sorted(false); // strict-sorted geoms
		g_pGamePersistent->Environment().RenderLast(); // rain/thunder-bolts
		GMBase.r_dsgraph_render_sorted_hud();
	}

	RImplementation.o.distortion = FALSE; // disable distorion
}

// Redotix99: for 3D Shader Based Scopes
void CRender::render_Reticle()
{
	VERIFY(0 == GMBase.RGraph.mapHUDSorted.Distort.size() + GMBase.RGraph.mapStaticSorted.Distort.size() + GMBase.RGraph.mapDynamicSorted.Distort.size());
	RImplementation.o.distortion = RImplementation.o.distortion_enabled;

	GMBase.r_dsgraph_render_ScopeSorted();

	RImplementation.o.distortion = FALSE;
}

void CRender::RenderToTarget(RRT target)
{
	ref_rt* RT = nullptr;

	switch (target)
	{
	case rtPDA:
		RT = &Target->rt_ui_pda;
		break;
	case rtSVP:
		RT = &Target->rt_secondVP;
		break;
	default:
		Debug.fatal(DEBUG_INFO, "None or wrong Target specified: %i", target);
		break;
	}

	ID3DTexture2D* pBuffer = nullptr;
#ifdef USE_DX12
	if (FAILED(HW.pDevice->GetBackBuffer(&pBuffer)) || !pBuffer)
		return;
#else
	HW.m_pSwapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), (LPVOID*)&pBuffer);
#endif
	HW.pContext->CopyResource((*RT)->pSurface, pBuffer);
	pBuffer->Release();
}
