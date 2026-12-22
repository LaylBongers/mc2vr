// ViewObjects_DrawAndEmitOcclusionBoxes (0x00468ea0) and
// ObjectOcclusionQueries_PollAndMarkVisible (0x00468c10) — reimplementation.
//
// STATUS: transcribed from the disassembly (0x00468ea0-0x00468f2b,
// 0x00468c10-0x00468cf9) 2026-12-22; not live-verified yet. Ghidra plates:
// both names. Notes: docs/occluder_boxes.md#depth-pre-pass-culling.
// Originals: stdcall(scene, objects, count), ret 0xc; and (scene, objects;
// ECX = cull masks, EAX = count), ret 8. Each has one caller,
// Scene_EmitViewPrimitives, which passes both the same object list and count:
// the first at 0x0046730e (the depth pre-pass, view types 1/2, and the
// occlusion boxes, view type 4), the second at 0x004675da (the scene pass,
// view types 5/6). Entries: game/scene_objects.hpp's declarations
// (hooks/reimpl.cpp).
//
// Calls (original): RenderObject vtable slots 7 (depth pre-pass) and 5
// (scene), OcclusionBox_EmitPrimRecord, FUN_004a3ea0,
// IDirect3DQuery9::GetData on g_OcclusionQueryArray (native here).
// Writes directly: RenderObject::lastVisibleFrame, RenderObject::flags14 bit 3.
//
// Fix (as the original's source would have it): the occlusion poll, which
// stamps lastVisibleFrame, moves from the scene pass to the start of the
// depth pre-pass loop, and the pre-pass draws only the objects the scene pass
// will draw (frame - lastVisibleFrame <= 3). The original polled only in the
// scene pass, which runs after the pre-pass, so the pre-pass had no
// visibility answer and drew every frustum object: occluded objects (~65% of
// them in dense views) still cost their depth draws. The scene pass now only
// tests the stamp. Polling earlier in the frame can only find a query less
// ready, which counts as visible, so no object is hidden that the original
// would draw. The boxes and the boxObjects loop are unchanged.
// debug_occlusion_off (debug/occlusion_off.hpp) leaves the boxes out.
#pragma once

#include <cstdint>

namespace mc2vr::game {
struct RenderObject;
struct Scene;
}

namespace mc2vr::reimpl {

void ViewObjects_DrawAndEmitOcclusionBoxes(game::Scene *scene, game::RenderObject **objects, int32_t count);
void ObjectOcclusionQueries_PollAndMarkVisible(game::Scene *scene, game::RenderObject **objects,
                                               const uint32_t *masks, int32_t count);

// "depth prepass:" log line per 10 s window (with mesh_batch.hpp's counters).
void view_objects_report_window();

} // namespace mc2vr::reimpl
