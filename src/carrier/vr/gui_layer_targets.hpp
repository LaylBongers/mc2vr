// The widget layers' render targets (docs/gui_layer_targets.md): one texture
// per gui_layers::Layer (sized per LayerSpec), optionally registered in the
// engine's texture registry under LayerSpec::texture_name so in-world model
// materials can sample it (or sampled directly by vr/ui_compositor for
// overlay-only layers), and the drawing of each layer's published records
// directly into its target (vr/gui_layers.hpp).
//
//   - Registration (once per texture-backed layer, render thread):
//     ResourceRegistry_FindOrCreateResident (state 4: resident, never
//     streamed), listed in the dynamic texture table, clamp sampling, plus a
//     shell-class reference so it is never unloaded.
//   - Draw (our PgPrimitive_SubmitToGPU, pass 1, before the record walk):
//     each layer's records render directly into its native render target
//     (zero scratch target or StretchRect copy):
//       * Hardware letterbox viewport clips to the aspect-preserved root rect.
//       * Pg2D's InvViewport (g_ScreenConstsVS) maps layout pixels directly
//         into that viewport using its scale+offset (xy, zw) terms.
//       * Active ViewportMap lets RenderCmd_ExecuteStream remap Scaleform /
//         Minimap op-8 SetScreenConstants viewports into the same target rect.
//       * Layers with LayerSpec::needs_stencil own a D24S8 depth-stencil.
//     Contents are premultiplied alpha.
//   - The layer records leave the HUD panel and both eye passes.
#pragma once

#include <windows.h>
#include <d3d9.h> // types only

#include <cstdint>

#include "vr/gui_layers.hpp"

namespace mc2vr::gui_layer_targets {

// Active layer viewport mapping during draw() (render thread only).
// reimpl/render/render_cmd.cpp queries this for RenderCmdOp::SetScreenConstants
// (op 8) and Clear (op 15) so FlashWidget / MinimapWidget records inside a
// layer map cleanly into the layer's target rect.
struct ViewportMap {
    float root_x1, root_y1, root_w, root_h;  // mapped rect in 1920x1080 HUD layout space
    int32_t vp_x, vp_y, vp_w, vp_h;          // aspect-preserved letterbox rect in target pixels
    bool has_depth;                          // target has a D24S8 depth-stencil bound
};

// ---- lifecycle (vr/render_outputs, render thread) ----
// Creates the targets if missing and attaches them to registered entries (a
// device restore, present). Never registers: that's on_setup_done.
void ensure(IDirect3DDevice9 *device);
// The end of the engine's render-target setup (vr/render_outputs on_setup_done), after
// its DynamicTextureTable_Init: registers texture-backed layers as the engine registers
// its own targets there (every setup: the table was just emptied), then ensure + attach.
void on_setup_done(IDirect3DDevice9 *device);
// Before Reset: the D3DPOOL_DEFAULT targets out of the entries and released.
void on_reset_before();
// True if surface is one of our layer depth-stencil surfaces (standard depth:
// 2D, its own Clear; exempted by vr/reversed_z.hpp).
bool is_depth_surface(IDirect3DSurface9 *surface);

// ---- draw side (our PgPrimitive_SubmitToGPU, render thread) ----
// Frame start, right after hud::begin_frame: snapshot of the published layer
// ranges, used only if the HUD layer draws this frame (its ranges match the
// drawn list) and each range lies inside the HUD's.
void begin_frame();
// A record of a layer this frame: neither the eye passes nor the HUD panel
// draw it (both passes).
bool is_layer_record(uint32_t index);
// Pass 1, before the walk, with the draw-state caches freshly reset: clears
// every layer target that would otherwise show stale content and draws each
// layer's records directly into its target. enter_view_type runs once before
// the first record; submit draws one record (the walk's submit). Returns
// whether any record was submitted (the caller then leaves the view type and
// resets the caches again for the walk).
bool draw(void (*enter_view_type)(), void (*submit)(uint32_t index));

// Non-null only while draw() is submitting a layer's records (render thread).
const ViewportMap *active_viewport_map();

// Direct read accessors for vr/ui_compositor and vr/satellite_feed (render thread).
IDirect3DTexture9 *texture(gui_layers::Layer layer);
IDirect3DSurface9 *surface(gui_layers::Layer layer);
bool drawn(gui_layers::Layer layer);

// 10 s window report (render_dump.cpp poller); resets counters.
void report_window();

} // namespace mc2vr::gui_layer_targets
