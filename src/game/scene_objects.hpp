// The scene build's render objects: the per-view object list
// Scene_EmitViewPrimitives gathers, each object's occlusion-query history and
// visibility stamp, and the mesh batches their emitters draw
// (docs/occluder_boxes.md, docs/reverse_engineering/scene_record_build.md).
// Partial layouts: only what the reimplemented emitters read. Field names are
// roles; rNNN = unknown.
#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>

#include "game/function.hpp"
#include "game/pg_primitive.hpp"

namespace mc2vr::game {

struct Scene;

// A drawable in the scene's object list. Base of several classes (no RTTI);
// the emitters reach it only through the fields below and two vtable slots.
struct RenderObject {
    const void *vftable;         // +0x000
    uint8_t r004[0x12 - 0x04];
    uint8_t flags12;             // +0x012: bit 2 = gets an occlusion box
    uint8_t r013;
    uint16_t flags14;            // +0x014: bit 3 = drawn this frame (set by PollAndMarkVisible)
    uint8_t r016[0x19c - 0x16];
    float alpha;                 // +0x19c: the depth pre-pass draws it above kDepthPrepassAlpha
    uint8_t r1a0[0x1c0 - 0x1a0];
    // Occlusion-query ring ids, a 3-slot history advanced mod 3 per frame by
    // RenderObject_BeginFrame with read = write + 1: the poll reads the id
    // issued two frames earlier. kNoQueryId = none (counts as visible).
    uint16_t queryRead;          // +0x1c0
    uint16_t queryWrite;         // +0x1c2
    uint32_t queryIds[3];        // +0x1c4
    uint32_t lastVisibleFrame;   // +0x1d0: RenderShell::frame when a poll last saw it (or had no answer)
};
static_assert(offsetof(RenderObject, flags12) == 0x12 && offsetof(RenderObject, flags14) == 0x14 &&
              offsetof(RenderObject, alpha) == 0x19c && offsetof(RenderObject, queryRead) == 0x1c0 &&
              offsetof(RenderObject, queryWrite) == 0x1c2 && offsetof(RenderObject, queryIds) == 0x1c4 &&
              offsetof(RenderObject, lastVisibleFrame) == 0x1d0);

constexpr uint32_t kNoQueryId = 0xffff;
// An object counts as visible while frame - lastVisibleFrame <= this.
constexpr uint32_t kOcclusionHysteresisFrames = 3;
// [0x00beab50]: the depth pre-pass skips objects at or below this alpha (fading).
constexpr float kDepthPrepassAlpha = 0.999f;
static_assert(std::bit_cast<uint32_t>(kDepthPrepassAlpha) == 0x3f7fbe77u);

// Scene_EmitViewPrimitives' argument (the per-view scene build state).
struct Scene {
    uint8_t r0000[0x1430];
    RenderObject *boxObjects[0x400];  // +0x1430: objects that get a box without a draw (count below)
    uint8_t r2430[0x2434 - 0x2430];
    int32_t boxObjectCount;           // +0x2434
};
static_assert(offsetof(Scene, boxObjects) == 0x1430 && offsetof(Scene, boxObjectCount) == 0x2434);

// thiscall(object, scene): the scene-pass emit (view types 5/6, slot 5) and
// the depth pre-pass emit (view types 1/2, slot 7).
inline constexpr Method<void(RenderObject *obj, Scene *scene)> RenderObject_EmitScene{
    "RenderObject vtbl slot 5", 0x14, {ECX, STK}};
inline constexpr Method<void(RenderObject *obj, Scene *scene)> RenderObject_EmitDepthPrepass{
    "RenderObject vtbl slot 7", 0x1c, {ECX, STK}};

// Emits one occlusion box for EDI = object, and takes its next ring id
// (docs/occluder_boxes.md). Reads nothing else from the caller.
inline constexpr Function<void(RenderObject *obj)> OcclusionBox_EmitPrimRecord{"OcclusionBox_EmitPrimRecord",
                                                                               0x0046edf0u, {EDI}};
// Called between the two box loops; reads only globals (role unknown).
inline constexpr Function<void()> FUN_004a3ea0{"FUN_004a3ea0", 0x004a3ea0u};

// The two object passes of Scene_EmitViewPrimitives, called with the same
// object list (and count): the depth pre-pass with the occlusion boxes
// (0x0046730e), later the scene pass (0x004675da). Reimplemented
// (reimpl/render/view_objects.hpp); these declare their entries.
// stdcall(scene, objects, count).
inline constexpr Function<void(Scene *scene, RenderObject **objects, int32_t count)>
    ViewObjects_DrawAndEmitOcclusionBoxes{"ViewObjects_DrawAndEmitOcclusionBoxes",
                                          0x00468ea0u,
                                          {STK, STK, STK},
                                          Pops{12}};
// (scene, objects; ECX = the objects' cull masks, EAX = count), `ret 8`.
inline constexpr Function<void(Scene *scene, RenderObject **objects, const uint32_t *masks, int32_t count)>
    ObjectOcclusionQueries_PollAndMarkVisible{"ObjectOcclusionQueries_PollAndMarkVisible",
                                              0x00468c10u,
                                              {STK, STK, ECX, EAX},
                                              Pops{8}};

// ---- mesh batches (vtables 0x00bab1c4 / 0x00bab260: slot 0 MeshBatch_EmitScene,
// slot 2 MeshBatch_EmitDepthPrepass) ---------------------------------------------

// A draw range of a sub-mesh: one indexed Submit with its material. The
// DrawIndexedPrimitive arguments (via PgPrimitiveScratchRecord_Submit).
struct MeshDrawRange {
    int32_t material;            // +0x0: index into MeshInstance::materials
    uint32_t startIndex;         // +0x4
    uint16_t primCount;          // +0x8
    uint16_t minIndex;           // +0xa: the lowest vertex index used
    uint16_t maxIndex;           // +0xc: the highest (NumVertices = max - min + 1)
    uint16_t vertexCount;        // +0xe: NumVertices without geometry (unused here: the mesh is bound)
};
static_assert(sizeof(MeshDrawRange) == 0x10);

struct MeshSubmesh {
    uint8_t r000[0x04];
    Technique *technique;        // +0x004
    uint8_t r008[0x110 - 0x008];
    uint8_t streamData[0x140 - 0x110];  // +0x110: the scratch record's streamDataList
    uint8_t geometry[0x160 - 0x140];    // +0x140: the scratch record's geometryObj
    float boundingSphere[4];     // +0x160: local centre, radius (Frustum_TestSphere)
    uint8_t r170[0x1a8 - 0x170];
    int32_t morphCount;          // +0x1a8
    const uint16_t *morphWeightIdx;  // +0x1ac: per morph target, index into MeshInstance::morphWeights
    uint8_t *morphStreams;       // +0x1b0: per morph target, a 0x18-byte stream (op 5)
    int32_t rangeCount;          // +0x1b4
    MeshDrawRange *ranges;       // +0x1b8
    uint8_t r1bc[0x1c0 - 0x1bc];
    const int32_t *material;     // +0x1c0: the sub-mesh's material index (gates the whole sub-mesh)
};
static_assert(offsetof(MeshSubmesh, technique) == 0x04 && offsetof(MeshSubmesh, streamData) == 0x110 &&
              offsetof(MeshSubmesh, geometry) == 0x140 && offsetof(MeshSubmesh, boundingSphere) == 0x160 &&
              offsetof(MeshSubmesh, morphCount) == 0x1a8 && offsetof(MeshSubmesh, rangeCount) == 0x1b4 &&
              offsetof(MeshSubmesh, ranges) == 0x1b8 && offsetof(MeshSubmesh, material) == 0x1c0);
static_assert(sizeof(MeshSubmesh) == 0x1c4);
constexpr uint32_t kMorphStreamStride = 0x18;
constexpr uint32_t kMaxMorphStreams = 6;

struct MeshBatch {
    const void *vftable;         // +0x0
    int32_t submeshCount;        // +0x4
    MeshSubmesh *submeshes;      // +0x8
};
static_assert(offsetof(MeshBatch, submeshes) == 0x8);

// The mesh batch emitters' argument: the instance's materials and morph weights.
struct MeshInstance {
    uint8_t r000[0x27c];
    PgMaterial **materials;      // +0x27c
    uint8_t r280[0x2bc - 0x280];
    const float *morphWeights;   // +0x2bc
};
static_assert(offsetof(MeshInstance, materials) == 0x27c && offsetof(MeshInstance, morphWeights) == 0x2bc);

// PgMaterial::flagsA0 bits the mesh emitters read.
constexpr uint16_t kMaterialSkipDepthPrepass = 0x60f;  // any set: no depth pre-pass draw
constexpr uint16_t kMaterialAlphaTest = 0x0040;         // view type 2 instead of 1
constexpr uint16_t kMaterialViewType10 = 0x4000;        // view type 10

// thiscall(batch, instance), `ret 4`. Reimplemented (reimpl/render/mesh_batch.hpp);
// this declares its entry.
inline constexpr Function<void(MeshBatch *batch, MeshInstance *inst)> MeshBatch_EmitDepthPrepass{
    "MeshBatch_EmitDepthPrepass", 0x00478fd0u, {ECX, STK}, Pops{4}};

} // namespace mc2vr::game
