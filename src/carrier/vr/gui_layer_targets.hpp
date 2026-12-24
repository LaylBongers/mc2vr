// The widget layers' render targets (docs/gui_layer_targets.md): one texture
// per gui_layers::Layer, registered in the engine's texture registry under
// gui_layers::texture_name(layer) the way the engine registers its own render
// targets (ColorBufferCopy), so a model material naming it samples it; and the
// drawing of each layer's published records into it (vr/gui_layers.hpp).
//
//   - Registration (once, render thread): ResourceRegistry_FindOrCreateResident
//     (state 4: resident, never streamed), listed in the dynamic texture
//     table, clamp sampling, plus a shell-class reference so it is never
//     unloaded. The D3D texture (D3DPOOL_DEFAULT) goes into the entry's
//     TextureView on every (re)creation and out of it before a Reset, like
//     the engine's targets across LtiRenderer_ReleaseRenderTargets / the
//     SetupRenderTargets tail.
//   - Draw (our PgPrimitive_SubmitToGPU, pass 1, before the record walk, so
//     the panels drawn in the walk sample this frame's content): each layer's
//     records, in sort order, into a shared scratch target at up to
//     kScratchScale x the HUD layout (the engine's 2D shaders map pixels from
//     the viewport origin, so the root rect can't be offset onto a small
//     target directly), then the root's rect copied into the layer target,
//     aspect preserved and centered. Contents are premultiplied alpha.
//   - The layer records leave the HUD panel and both eye passes.
#pragma once

#include <windows.h>
#include <d3d9.h> // types only

#include <cstdint>

namespace mc2vr::gui_layer_targets {

// ---- lifecycle (vr/render_outputs, render thread) ----
// Creates the targets if missing and attaches them to registered entries (a
// device restore, present). Never registers: that's on_setup_done.
void ensure(IDirect3DDevice9 *device);
// The end of the engine's render-target setup (vr/render_outputs on_setup_done), after
// its DynamicTextureTable_Init: registers the layer textures as the engine registers its
// own targets there (every setup: the table was just emptied), then ensure + attach.
void on_setup_done(IDirect3DDevice9 *device);
// Before Reset: the D3DPOOL_DEFAULT targets out of the entries and released.
void on_reset_before();
// The scratch target's depth-stencil (standard depth: 2D, its own Clear), or
// nullptr (vr/reversed_z.hpp).
IDirect3DSurface9 *depth_surface();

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
// layer's records into its target. enter_view_type runs once before the first
// record; submit draws one record (the walk's submit). Returns whether any
// record was submitted (the caller then leaves the view type and resets the
// caches again for the walk).
bool draw(void (*enter_view_type)(), void (*submit)(uint32_t index));

// 10 s window report (render_dump.cpp poller); resets counters.
void report_window();

} // namespace mc2vr::gui_layer_targets
