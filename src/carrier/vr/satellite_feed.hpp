// Offscreen overhead satellite camera render pass (Step 3 of VR Satellite
// Designator).
//
// Build side (reimpl/render/build_scene_records.cpp):
//   When satellite_designator::slot1_entry_ready() is true, emits views[2]
//   from g_CameraTable slot 1 (CamPda, 640x360, 16:9, postChain = 0) into
//   [first, end) while skipping shadows, occlusion queries, depth prepass,
//   sky, clouds, and water reflection. Published with the frame's record list
//   via on_publish() in reimpl/render/publish_frame.cpp.
//
// Render side (reimpl/render/submit_to_gpu.cpp):
//   Pass 1, before gui_layer_targets::draw(): renders the satellite records
//   into a 640x360 A16B16G16R16F HDR RT + 640x360 D24S8 reversed-Z depth
//   surface, then runs vr/SatelliteBlit.hlsl to tonemap and blit the live
//   overhead video feed directly into kPda (mc2vr_pda, 1280x720) beneath the
//   2D "Satellite overlay" widgets. Both main eye passes skip satellite
//   records.
#pragma once

#include <windows.h>
#include <d3d9.h>  // types only

#include <cstdint>

namespace mc2vr::satellite_feed {

inline constexpr uint32_t kWidth = 640;
inline constexpr uint32_t kHeight = 360;

// ---- lifecycle (vr/render_outputs, render thread) ----
void ensure(IDirect3DDevice9 *device);
void on_reset_before();
// True if surface is our 640x360 HDR color surface (hooks/linear_scene.cpp
// treats it as a linear scene buffer under shading=modern).
bool is_hdr_surface(IDirect3DSurface9 *surface);

// ---- build side (render-task build thread) ----
void set_building(bool active);
bool is_building();
void on_built(uint32_t first, uint32_t end);
void on_publish();

// ---- submit side (render thread) ----
void begin_frame();
bool has_records();
bool is_satellite_record(uint32_t index);
// True only while draw() is submitting 3D records to our HDR target (guards
// RenderShell_SetViewType and RenderCmd_ExecuteStream against rebinding main
// eye targets or running shadow/half-res/blit ops).
bool is_submitting();
// True when pass 1 drew and blitted the live satellite feed into kPda this
// frame (vr/gui_layer_targets preserves kPda's color buffer underneath 2D
// "Satellite overlay" widgets).
bool drew_to_pda();
// Pass 1, before gui_layer_targets::draw(): submits satellite records into the
// 640x360 HDR target and tonemaps/blits into kPda's surface. Returns true if
// any record was submitted (caller then calls end_view_type() + frame_start()).
bool draw(void (*submit)(uint32_t index));

// 10 s window report (debug/render_dump.cpp poller); resets window counters.
void report_window();

}  // namespace mc2vr::satellite_feed
