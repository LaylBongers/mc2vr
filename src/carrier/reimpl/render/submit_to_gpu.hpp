// PgPrimitive_SubmitToGPU (0x00855690) — reimplementation.
//
// STATUS: live; verified against the original (paired passes, docs/reimpl.md).
// Ghidra plate: PgPrimitive_SubmitToGPU.
// Note: docs/reverse_engineering/submit_to_gpu.md.
// Original: void(void), called from RenderShell_RenderFrameTimed (0x0085abd0)
// Ours renders the stereo frame: the original's body runs as two passes,
// LEFT then RIGHT (vr/eye_replay.hpp marks the boundaries), bracketed by one
// OpenXR frame (vr/xr_session.hpp: begin_frame before pass 1, end_frame with
// the eye pair after pass 2).
//
// One frame's GPU submission: BeginSubmit, then the sorted draw-record walk
// (per record: view type, shader constants, pass pick, RT/stencil state,
// command stream, stream/index binding, draw), then EndSubmit and the
// view-type epilogue. Calls: game/render_shell.hpp, game/dx9.hpp,
// game/lti.hpp; the device directly for shader/index/query calls.
//
// VR behavior inside it, as direct calls:
//   - the per-eye view record (view_rewrite::eye_view_record): the VS and PS
//     viewContextData and the PS cameraPos are uploaded from this pass's eye
//     copy of the record on the main pass.
//   - the HUD layer (vr/hud.hpp): on headset frames the HUD records leave the
//     walk; pass 1 draws them once into the HUD target, pass 2 skips them, and
//     each pass ends by compositing the layer into its eye image.
//   - world markers (vr/world_markers.hpp): each marker quad is moved and
//     scaled for the pass's eye around its draw.
//   - occlusion queries (vr/occlusion_queries.hpp): the engine's query ring
//     is wrapped in per-eye pairs at frame start; each pass's box draws issue
//     its own eye's query.
//   - the shadow atlas (vr/atlas_once.hpp): pass 1 finds and checks its span
//     (op 16 .. the acting op 17); pass 2 skips the span's records, then
//     restores pass 1's state at the end record (new 2026-12-21, not yet
//     seen live).
//
// Writes directly: g_InRenderFrame, g_NameHash_PgPrimitiveSubmitToGPU, the
// precache globals, g_SuppressPresent, g_CurPassObject, g_LastRecViewFlags,
// g_LastMaterialBlendMode, DAT_01163764/011697c8/0116376c/011697c0/00ff36fc, the
// draw-state cache (game/pg_primitive.hpp), g_CurViewType, g_HalfResPassActive.
#pragma once

#include <cstdint>

namespace mc2vr::reimpl {

void PgPrimitive_SubmitToGPU();

// RenderShell_SetViewType (0x00856820, cdecl(view_type)) — reimplementation,
// called from ours only (its one caller), so it has no entry. The per-record
// view/pass transition: the previous type's teardown (as the frame end's),
// the new type's targets and states, then the draw-state cache reset and
// g_CurViewType. Deviation: entering view type 1 clears DepthBufferCopy to
// R = 0 (far under reversed-Z, docs/depth_precision.md), not 1; G stays 1.
void RenderShell_SetViewType(uint32_t view_type);

// Logs the stream-dedupe fix's reruns of this window (render_dump's report).
void submit_report_window();

} // namespace mc2vr::reimpl
