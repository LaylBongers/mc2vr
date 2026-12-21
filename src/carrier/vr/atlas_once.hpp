#pragma once

#include <windows.h>
#include <d3d9.h> // types only

#include <cstdint>

// Stereo: the sun-shadow atlas rendered once per frame (docs/shadows.md,
// docs/stereo.md per-pass rule). The cascade fit runs once per frame, so pass 2
// would re-draw identical shadow maps; it skips them and its receivers sample
// what pass 1 left in the atlas.
//
// The atlas span is found live in pass 1, not by record type: it runs from the
// record whose stream executes the first RenderCmd_BeginSurfacePass (op 16) to
// the record whose stream executes the acting RenderCmd_EndSurfacePass (op 17,
// cascade 3), which rebinds the main targets. Pass 2 skips the records before
// that end record and runs the end record itself normally (its End and
// anything after it, including its draw).
//
// Pass 2 skips only after pass 1 proved the span clean this frame:
//   - exactly one span, closed, at least one record before the end record;
//   - every draw inside it went to the atlas (RT0 = ShadowMapColorSurf,
//     depth = ShadowMapSurf), none in view type 4 (occlusion queries);
//   - its streams (and the end record's up to op 17) hold state commands only:
//     no target binds, clears, copies, viewport/screen constants, clip planes,
//     half-res or VM ops;
//   - the atlas surfaces are bound nowhere else (pass 1 outside the span, or
//     between the passes).
// Otherwise pass 2 replays the span as before (counted per reason).
//
// The state the skipped records would have left: at the end record pass 2
// replays pass 1's view-type transition, restores the render-state, sampler and
// texture caches' values as pass 1 had them at op 17 (through the engine's
// setters, so device and caches agree), g_PassCullMode, RT1 = NULL (as
// BeginSurfacePass leaves it), and resets the draw-state cache (as at pass
// start; view type kept, stencil forced to re-apply) so the end record
// re-uploads everything.
//
// Render thread only (the record walk, the stream executor, the device hooks).
namespace mc2vr::atlas_once {

// submit_pass, before BeginSubmit: 1 = start of pass 1 (resets the frame's
// verdict), 2 = start of pass 2 (decides whether to skip).
void begin_walk(uint32_t pass);
// After the record walk.
void end_walk(uint32_t pass);

// Per record of the walk, before anything else (ordinal = position in the
// walk): true = skip it (pass 2, inside pass 1's atlas span). At the end
// record of a skipped span it restores the state first (and returns false).
bool on_record(uint32_t ordinal, uint16_t idx);

// RenderCmd_ExecuteStream: every executed command; op 16 / op 17 when their
// gate passed, before their effect (a3 = their third operand).
void on_stream_op(uint32_t op);
void on_surface_begin(uint32_t a3);
void on_surface_end(uint32_t a1, uint32_t a2, uint32_t a3);

// submit_record: a record's draw is issued.
void on_draw(uint8_t view_type);

// Device hooks (the game's surfaces, before the MSAA mapping).
void on_set_rt(uint32_t index, IDirect3DSurface9 *surface);
void on_set_depth(IDirect3DSurface9 *surface);

// 10 s report line (poller thread; torn reads only garble a line).
void report_window();

} // namespace mc2vr::atlas_once
