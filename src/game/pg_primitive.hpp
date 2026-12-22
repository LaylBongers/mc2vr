// PgPrimitive draw records and the published record list.
//
// Source of truth: the Ghidra struct PgPrimitive (/RenderPath) and the plates
// on g_PrimitiveBase / PgPrimitive_PublishFrame
// (docs/reverse_engineering/render_data_model.md, scene_record_build.md).
// Field names follow Ghidra; rNN = role unknown. Change both together.
#pragma once

#include <cstddef>
#include <cstdint>

#include "game/dx9.hpp"
#include "game/global.hpp"

namespace mc2vr::game {

struct PgGeometry;

struct PgPrimitive {
    PgGeometry *geometryObj;  // +0x00
    void *streamDataList;     // +0x04
    uint32_t r08;             // +0x08
    IDirect3DVertexShader9 *vertexShader; // +0x0c
    uint32_t primType;        // +0x10
    uint32_t minIndex;        // +0x14
    uint32_t maxIndex;        // +0x18  (Submit derives numVertices from it)
    uint32_t startVertexIndex;// +0x1c  DrawIndexedPrimitive StartIndex (DrawPrimitive StartVertex)
    uint32_t primCount;       // +0x20
    uint32_t numVertices;     // +0x24
    uint32_t streamSetId;     // +0x28
    uint32_t *cmdStream;      // +0x2c  RenderCmd dword stream (RenderCmd_ExecuteStream)
    uint8_t stencilMode;      // +0x30
    uint8_t r31[3];           // +0x31
    uint32_t r34;             // +0x34
    uint16_t envIdx;          // +0x38
    uint16_t viewIdx;         // +0x3a
    uint16_t materialIdx;     // +0x3c
    uint16_t r3e;             // +0x3e
    uint16_t techniqueIdx;    // +0x40
    uint16_t streamCount;     // +0x42
    uint8_t viewType;         // +0x44
    uint8_t r45;              // +0x45
    uint16_t viewId;          // +0x46
    uint8_t rtWriteMask;      // +0x48
    uint8_t viewContextIdx;   // +0x49
    uint16_t screenIdx;       // +0x4a
    uint16_t objIdx;          // +0x4c
    uint16_t r4e;             // +0x4e
    float *vsConstData;       // +0x50
    uint32_t vsConstCount;    // +0x54
};

static_assert(sizeof(void *) == 4, "game structs assume the i386 build");
static_assert(sizeof(PgPrimitive) == 0x58);
static_assert(offsetof(PgPrimitive, cmdStream) == 0x2c);
static_assert(offsetof(PgPrimitive, stencilMode) == 0x30);
static_assert(offsetof(PgPrimitive, envIdx) == 0x38);
static_assert(offsetof(PgPrimitive, techniqueIdx) == 0x40);
static_assert(offsetof(PgPrimitive, viewType) == 0x44);
static_assert(offsetof(PgPrimitive, rtWriteMask) == 0x48);
static_assert(offsetof(PgPrimitive, viewContextIdx) == 0x49);
static_assert(offsetof(PgPrimitive, screenIdx) == 0x4a);
static_assert(offsetof(PgPrimitive, vsConstData) == 0x50);
static_assert(offsetof(PgPrimitive, vsConstCount) == 0x54);

// Sort-key/next table entry (g_PrimitiveSortKeys): 6-byte sort key, then the
// next record index of the sorted list (0xffff terminates).
struct PrimSortEntry {
    uint16_t key[3];
    uint16_t next;
};
static_assert(sizeof(PrimSortEntry) == 8);

constexpr uint32_t kPrimitivesPerBuffer = 0x2000;  // per double-buffer half
constexpr uint16_t kPrimListEnd = 0xffff;

// Published (read-side) list, valid from PgPrimitive_PublishFrame to the next one.
using g_PrimitiveBase = Global<PgPrimitive *, 0x0116977cu>;
using g_PrimitiveHead = Global<uint16_t, 0x01169780u>;
using g_PrimitiveSortKeys = GlobalArray<PrimSortEntry, 0x01153700u, kPrimitivesPerBuffer>;
// Write side: double-buffer index (ping-pong 0/1) and records written this frame.
using g_PrimBufferIndex = Global<uint32_t, 0x00ff364cu>;
using g_PrimWriteCount = Global<uint32_t, 0x00ff36f0u>;
// Per-record instance matrices (the record's envIdx selects one; the read
// side is g_EnvTable40): write side entry (g_PrimBufferIndex * 0x1400 + idx),
// 16 floats each; g_InstanceMatrixCount = the next free index this frame.
constexpr uintptr_t g_PerViewInstanceMatrices = 0x018c61e0u;
constexpr uint32_t kInstanceMatricesPerBuffer = 0x1400;
using g_InstanceMatrixCount = Global<uint16_t, 0x00ff36ccu>;
// Current scratch record's instance matrix index (DAT_01163740), set by object
// emitters before calling their mesh batches (MeshBatch_EmitScene /
// MeshBatch_EmitDepthPrepass, which cull sub-meshes with it).
using g_ScratchInstanceMatrixIdx = Global<uint16_t, 0x01163740u>;
// 6-plane frustum sphere test (FUN_00857740): EAX = world matrix (4x4),
// ECX = local bounding sphere {x, y, z, radius}, stack = frustum (viewBlock + 0x48).
// Returns 0 = outside, 1 = intersecting, 2 = inside (callers test all of EAX).
inline constexpr Function<uint32_t(const void *, const void *, const void *)> Frustum_TestSphere{
    "Frustum_TestSphere", 0x00857740u, {EAX, ECX, STK}};
// A sequence some emitters (the sky, cloud render 2, ViewObject_DrawSubmeshes)
// increment and pass as Submit's last argument (record +0x3e).
using g_PrimSortSequence = Global<uint16_t, 0x01169770u>;

// ---- what a record refers to ---------------------------------------------------
// Partial layouts: only what PgPrimitive_SubmitToGPU reads. rNNN = unknown.
// Shader-constant parameter names say what the submit uploads into them.

// Both start with the shader header PgShader_Register writes: +0x00 vtable,
// +0x04 name hash, +0x08 tableIdx, +0x0b the .sho path, +0x8c variant.
// Subclasses append their own constant params (e.g. game/clouds.hpp).

// Technique (vertex side), g_TechniqueTable[record.techniqueIdx]. Ghidra
// PgTechnique; base ctor 0x0085b050, vtable 0x00be88e4.
struct Technique {
    uint8_t r000[0x08];
    uint16_t tableIdx;                   // +0x08  its g_TechniqueTable index (0xffff until registered)
    uint8_t r00a[0x94 - 0x0a];
    ShaderConstParam envConsts;          // +0x94  <- the record's env entry
    uint8_t r09c[0xac - 0x9c];
    ShaderConstParam recordConsts;       // +0xac  <- record.vsConstData (count*3 vec4s, direct device call)
    ShaderConstParam screenConsts;       // +0xb4  <- g_ScreenConstsVS
    ShaderConstParam materialConsts;     // +0xbc  <- material + 0x80
    ShaderConstParam morphWeights;       // +0xc4  <- MeshBatch_EmitDepthPrepass' morph weights (x of each vec4, max 6)
    ShaderConstParam globalLight;        // +0xcc  <- viewContext.globalLightData
    ShaderConstParam viewContextData;    // +0xd4  <- the viewContext record (the camera block)
    uint8_t r0dc[0xe4 - 0xdc];
    ShaderConstParam atmosphere;         // +0xe4  <- viewContext.atmosphereData
    ShaderConstParam atmosphereVec;      // +0xec  <- atmosphereData + 0x60 (one vec4, direct device call)
    ShaderConstParam materialExtra;      // +0xf4  <- material.vsConst170
    uint8_t r0fc[0x104 - 0xfc];
    ShaderConstParam skyConsts;          // +0x104 <- g_GlobalCamCtx->sky->r178 + 0x20 (max 4; start_reg < 0 = none)
    void *shader;                        // +0x10c the shader object its constant names resolve against
    IDirect3DVertexShader9 *vertexShader;// +0x110
};
static_assert(offsetof(Technique, tableIdx) == 0x08 && offsetof(Technique, envConsts) == 0x94 &&
              offsetof(Technique, recordConsts) == 0xac && offsetof(Technique, viewContextData) == 0xd4 &&
              offsetof(Technique, morphWeights) == 0xc4 && offsetof(Technique, skyConsts) == 0x104 &&
              offsetof(Technique, materialExtra) == 0xf4 && offsetof(Technique, shader) == 0x10c &&
              offsetof(Technique, vertexShader) == 0x110);
static_assert(sizeof(Technique) == 0x114);

// Effect pass (pixel side): g_EffectPassTable entry or a RenderShell_PickPass_* result.
// Base ctor 0x0085af50, vtable 0x00be88cc.
// Register fields filled by EffectPass_ResolveConstantRegisters (0x0085b50a)
// from the pixel shader's constant names (in quotes); field names are the
// roles SubmitToGPU uploads them in.
struct EffectPass {
    uint8_t r000[0x08];
    uint16_t tableIdx;                   // +0x08  (0xffff until registered)
    uint8_t r00a[0x94 - 0x0a];
    ShaderConstParam screenBoolsA;       // +0x94 "numPointLights" (B) <- screenView + 0x280
    ShaderConstParam screenBoolsB;       // +0x9c "numSpotLights" (B) <- screenView + 0x290
    ShaderConstParam screenConstsA;      // +0xa4 "pointLights" <- screenView + 0x000
    ShaderConstParam screenConstsB;      // +0xac "spotLights" <- screenView + 0x180
    ShaderConstParam globalLight;        // +0xb4 "globalLightData" <- viewContext.globalLightData
    ShaderConstParam materialMatrix;     // +0xbc "materialData" <- 6 vec4: material rows x view scale/offset (or the material)
    ShaderConstParam cameraPos;          // +0xc4 "cameraPos" <- viewContext + 0x40
    ShaderConstParam materialExtra;      // +0xcc "user" <- material.psConst178
    ShaderConstParam screenConsts;       // +0xd4 "viewport" <- g_ScreenConstsPS
    ShaderConstParam viewContextData;    // +0xdc "depthXform" <- the viewContext record
    ShaderConstParam dxt1NormalMap;      // +0xe4 "dxt1NormalMap" (not uploaded by SubmitToGPU)
    ShaderConstParam blurAndTint;        // +0xec "blurAndTint" <- {g_RenderCfg_MotionBlur && stencilMode != 2, 0, 0, 0} (direct device call)
    void *shader;                        // +0xf4  the shader object its constant names resolve against
    uint32_t r0f8;                       // +0xf8
};
static_assert(sizeof(EffectPass) == 0xfc && offsetof(EffectPass, shader) == 0xf4);
static_assert(offsetof(EffectPass, screenBoolsA) == 0x94 && offsetof(EffectPass, materialMatrix) == 0xbc &&
              offsetof(EffectPass, viewContextData) == 0xdc && offsetof(EffectPass, blurAndTint) == 0xec);

// 0x190 bytes: the stride of the materials embedded in the bloom, sky and
// clouds objects.
struct PgMaterial {
    float rows[6][4];                    // +0x00  scaled by the view entry into EffectPass.materialMatrix
    uint8_t r060[0x68 - 0x60];
    float r068[2];                       // +0x68  (the bloom composite: the film grain offset)
    float r070[2];                       // +0x70  (the bloom composite: the grain scale)
    float r078;                          // +0x78  (the bloom composite: the grain angle, radians)
    uint8_t r07c[4];
    float vsConsts[2][4];                // +0x80  -> Technique.materialConsts
    uint16_t flagsA0;                    // +0xa0  0x02: scale rows 0-4 by row5.w; 0x0e: zero atmosphereVec.y;
                                         //        mesh emitters: game/scene_objects.hpp
    uint8_t r0a2[0x170 - 0xa2];
    const void *vsConst170;              // +0x170
    uint8_t r174[4];
    const void *psConst178;              // +0x178
    uint8_t r17c[0x182 - 0x17c];
    uint16_t effectPass;                 // +0x182 base index into g_EffectPassTable
    uint8_t r184[0x190 - 0x184];
};
static_assert(offsetof(PgMaterial, r068) == 0x68 && offsetof(PgMaterial, r070) == 0x70 &&
              offsetof(PgMaterial, r078) == 0x78 && offsetof(PgMaterial, vsConsts) == 0x80 &&
              offsetof(PgMaterial, flagsA0) == 0xa0 && offsetof(PgMaterial, vsConst170) == 0x170 &&
              offsetof(PgMaterial, psConst178) == 0x178 && offsetof(PgMaterial, effectPass) == 0x182 &&
              sizeof(PgMaterial) == 0x190);

// g_ViewContextTable entries (0x70; layout: docs/reverse_engineering/view_context_records.md).
struct ViewContextRecord {
    float viewProj[16];                  // +0x00 the view's VP (viewContextData rows 0..3)
    float cameraPos[4];                  // +0x40 xyz + 1
    uint8_t r50[0x60 - 0x50];
    const uint8_t *atmosphereData;       // +0x60 (its +0x60 vec4 -> Technique.atmosphereVec)
    const void *globalLightData;         // +0x64
    uint8_t r68[0x70 - 0x68];
};
static_assert(sizeof(ViewContextRecord) == 0x70 && offsetof(ViewContextRecord, atmosphereData) == 0x60);

struct ScreenView {                      // g_ScreenViewTable entries
    uint8_t constsA[0x180];              // +0x000
    uint8_t constsB[0x100];              // +0x180
    uint8_t boolsA[0x10];                // +0x280
    uint8_t boolsB[0x10];                // +0x290
    uint32_t effectPassOffset;           // +0x2a0 added to PgMaterial.effectPass (0 when screen effects are off)
    uint8_t r2a4[0x2b0 - 0x2a4];
};
static_assert(sizeof(ScreenView) == 0x2b0 && offsetof(ScreenView, effectPassOffset) == 0x2a0);

struct ViewEntry {                       // g_ViewTable entries
    float scale[4];
    float offset[4];
};
static_assert(sizeof(ViewEntry) == 0x20);

struct PgGeometry {                      // PgPrimitive.geometryObj
    void *r00;
    IDirect3DIndexBuffer9 *indices;      // +0x04
};

using g_ScreenViewTable = Global<ScreenView *, 0x01163760u>;
using g_ViewTable = Global<ViewEntry *, 0x01169778u>;
using g_ViewContextTable = Global<ViewContextRecord *, 0x01169774u>;
using g_EnvTable40 = Global<uint8_t *, 0x00ff36f8u>;          // 0x40-byte entries
using g_MaterialTable = Global<PgMaterial **, 0x00ff36f4u>;
using g_EffectPassTable = GlobalArray<EffectPass *, 0x0197aa40u, 0x10000>;  // indexed by int16
using g_TechniqueTable = GlobalArray<Technique *, 0x0197d248u, 0x100>;
using g_ScreenConstsVS = Global<const uint8_t, 0x017d2aa0u>;  // address only
using g_ScreenConstsPS = Global<const uint8_t, 0x017d2ab0u>;  // address only
using g_ScreenEffectsEnabled = Global<uint8_t, 0x00dfb345u>;
// The occlusion-query ring: RenderShell+0x2e8c, kOcclusionQueryCount entries,
// set by RenderShell_InitDrawRecordTables only while LtiRenderer flags bit 4 is
// on (NULL otherwise). FUN_0074a180 (from SetupRenderTargets) fills it with
// CreateQuery(D3DQUERYTYPE_OCCLUSION); LtiRenderer_ReleaseRenderTargets
// releases every entry and NULLs it. Ring ids come from OcclusionBox_EmitPrimRecord
// only. GetData readers: the object poll (reimpl/render/view_objects.cpp, stock in
// ObjectOcclusionQueries_PollAndMarkVisible), FUN_004a6730 (both: visible unless S_OK with 0 pixels) and
// OcclusionQuery_GetPixelCount (S_OK ? pixels : 0xffffffff; its callers want
// >= 64 / != 0). None of them waits for a result. Each object keeps its ids in
// a 3-slot history (obj+0x1c4, write index obj+0x1c2, read index obj+0x1c0,
// both advanced mod 3 per frame in RenderObject_BeginFrame, read = write + 1): its poll
// reads the id issued two frames earlier. mc2vr points g_OcclusionQueryArray at
// its own larger ring (vr/occlusion_queries.hpp).
using g_OcclusionQueryArray = Global<IDirect3DQuery9 **, 0x01163768u>;
constexpr uint32_t kOcclusionQueryCount = 0x400;

// ---- draw-state cache (block at 0x01169788, reset by RenderShell_ResetDrawStateCache) ----
// Each submit compares a record against these to skip redundant state.
using g_LastEnvIdx = Global<uint16_t, 0x01169788u>;
using g_LastScreenIdx = Global<uint16_t, 0x0116978au>;
using g_LastMaterialIdx = Global<uint16_t, 0x0116978cu>;
using g_LastViewContextIdx = Global<uint16_t, 0x0116978eu>;
using g_LastViewIdx = Global<uint16_t, 0x01169790u>;
// 0x01169792 g_CurViewType (u8): game/render_shell.hpp
using g_LastViewId = Global<uint16_t, 0x01169794u>;
using g_LastTechnique = Global<Technique *, 0x01169798u>;
using g_LastPass = Global<EffectPass *, 0x0116979cu>;
using g_LastGeometry = Global<PgGeometry *, 0x011697b0u>;
using g_LastVertexShader = Global<IDirect3DVertexShader9 *, 0x011697b4u>;
using g_CurRTWriteMask = Global<uint8_t, 0x011697bcu>;   // 4 = "unknown"
using g_CurStencilMode = Global<uint8_t, 0x011697bdu>;
constexpr uintptr_t kDrawStateCacheBlock = 0x01169788u;

} // namespace mc2vr::game
