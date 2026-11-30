#pragma once
// NVIDIA DLSS frame generation (DX12 exe, r4_framegen dlss), on NVIDIA Streamline in its manual hooking mode: the engine
// keeps its native D3D12/DXGI objects; Streamline gets the device, a proxy of the direct queue (DLSS-G hooks the queue's
// creation) and the swap chain it presents through, paced by Reflex (required by DLSS-G). Up to 5 generated frames per
// rendered one on GPUs that allow it (r4_dlssg_frames, sl_dlss_g.h: numFramesToGenerateMax). Behind framegen's functions
// (r4_framegen.h), like XeSS (r4_xefg.h). Streamline goes up with the device, so turning it on needs a restart of the game.
#ifdef USE_DX12

#include "r4_framegen.h"

extern int ps_r4_dlssg_frames;  // generated frames per rendered frame, 1..5 (x2..x6), within the GPU's maximum
extern int ps_r4_dlssg_dynamic; // 1: dynamic multi frame generation up to the display's refresh rate (where supported)
extern u32 ps_r4_reflex;        // NVIDIA Reflex 0 off, 1 on, 2 on + boost (also without frame generation)

namespace dlssg
{
// dx12::Device::Create, right after the device: with r4_framegen dlss Streamline goes up on it and the direct queue is
// created through Streamline's proxy device. True: *queue is the native queue for the engine; false: create it as usual
bool device_created(ID3D12Device* device, IDXGIAdapter1* adapter, const D3D12_COMMAND_QUEUE_DESC& desc, ID3D12CommandQueue** queue);
// Before the device goes: slShutdown
void device_destroyed();
// The swap chain for CHW through Streamline's DXGI factory proxy, with DLSS-G (fg) or for Reflex alone; false: not
// available, framegen falls back to DXGI's
bool create_swap_chain(IDXGIFactory* factory, ID3D12CommandQueue* queue, HWND hwnd, const DXGI_SWAP_CHAIN_DESC1* desc,
                       const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* fullscreen, IDXGISwapChain1** out, bool fg);
bool reflex_wanted(); // Streamline is up with Reflex and r4_reflex is on: the swap chain goes through it without frame generation
bool active();        // DLSS-G runs
bool reflex_active(); // Streamline's swap chain (Reflex's sleep paces the frame start)
// Frame start, before input (in place of the swap chain's latency wait): the frame token, Reflex's sleep, simulation start
void frame_begin();
// Rendering starts: simulation end, render submit start
void render_begin();
// This frame's inputs and camera constants (after the post-processing, before the UI)
void frame(const framegen::FrameParams& p);
// Around the engine's Present: frame generation on for frames with inputs (off in menus and loading), the markers
void before_present();
void after_present();
// Before the swap chain goes (frame generation off), and after the engine released it
void shutdown();
void release();
} // namespace dlssg

#endif
