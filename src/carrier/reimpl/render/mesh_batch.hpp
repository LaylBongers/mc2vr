// MeshBatch_EmitDepthPrepass (0x00478fd0) — reimplementation.
//
// STATUS: transcribed from the disassembly (0x00478fd0-0x0047932f)
// 2026-12-22; not live-verified yet. Ghidra plate: MeshBatch_EmitDepthPrepass.
// Notes: docs/occluder_boxes.md#depth-pre-pass-culling.
// Original: thiscall(batch, instance), ret 4; slot 2 of the mesh batch
// vtables 0x00bab1c4 / 0x00bab260 (slot 0 is MeshBatch_EmitScene), reached
// from the objects' depth pre-pass emits (RenderObject vtable slot 7).
// Entry: game/scene_objects.hpp's declaration (hooks/reimpl.cpp).
//
// Per sub-mesh whose material allows a depth pre-pass: an optional command
// stream (op 5 morph streams with their weights, at most 6, and their VS
// upload; then, if the technique has it, the sky constant upload), the mesh
// bound into the scratch record, and one Submit per draw range whose
// material allows it, view type 1 (opaque), 2 (alpha-tested) or 10.
//
// Calls (original): Frustum_TestSphere (the fix), RenderShell vtable slot
// 17, PgMaterial_BindScratchAndViewType, PgPrimitiveScratchRecord_Submit.
// Writes directly: the scratch command and constant buffers and their next
// counters, the scratch record's geometryObj, streamDataList, vertexShader,
// cmdStream, techniqueIdx, streamCount and viewType.
//
// Fix (as the original's source would have it): each sub-mesh's bounding
// sphere is frustum-tested first, as MeshBatch_EmitScene does (same instance
// matrix, g_ScratchInstanceMatrixIdx, and the current view's frustum), so the
// depth pre-pass doesn't draw sub-meshes the scene pass culls. Its cull
// counter (DAT_011749d4, written only, never read) is not repeated here.
#pragma once

#include <cstdint>

namespace mc2vr::game {
struct MeshBatch;
struct MeshInstance;
}

namespace mc2vr::reimpl {

void MeshBatch_EmitDepthPrepass(game::MeshBatch *batch, game::MeshInstance *inst);

// Sub-meshes past the material gate, per 10 s window (view_objects.hpp
// reports them); taking resets them.
struct MeshBatchDepthCounts {
    uint32_t drawn, culled;
};
MeshBatchDepthCounts mesh_batch_depth_counts_take();

} // namespace mc2vr::reimpl
