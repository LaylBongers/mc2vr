// The view render-ctx (a render-shell view block + 0x10) as far as
// ViewContext_BuildCameraConstants writes it, the builder's callees, and the
// globals it touches. Source of truth: the Ghidra plates on
// ViewContext_BuildCameraConstants (0x008591ac), Frustum_Build,
// ViewContext_BuildCascadeFrusta, ViewCtx_GetViewport
// (docs/reverse_engineering/view_frustum.md, draw_camera_chain.md).
// rNNN = role unknown. Change both together.
#pragma once

#include <cstddef>
#include <cstdint>

#include "game/camera.hpp"
#include "game/function.hpp"
#include "game/global.hpp"
#include "game/pg_primitive.hpp"

namespace mc2vr::game {

// Frustum_Build's output (0x218 bytes): near, far, 1/near, then the 8
// world-space corners at +0x0c (near 0..3 = (+H,+V)(+H,-V)(-H,-V)(-H,+V),
// then far), side-plane normals at +0x6c, plane D's at +0xb4, ...
struct Frustum {
    float nearZ;              // +0x00
    float farZ;               // +0x04
    float invNear;            // +0x08
    float corners[8][3];      // +0x0c world space: near 0..3, then far 4..7
    uint8_t r06c[0x218 - 0x6c];
};
static_assert(sizeof(Frustum) == 0x218 && offsetof(Frustum, corners) == 0x0c);

// ViewContext_BuildCascadeFrusta's per-cascade slices (ctx+0x46c, 4 of them):
// the same head as Frustum in a 0x114-byte stride.
struct CascadeFrustum {
    float nearZ;              // +0x00
    float farZ;               // +0x04
    float invNear;            // +0x08
    float corners[8][3];      // +0x0c world space: near 0..3, then far 4..7
    uint8_t r06c[0x114 - 0x6c];
};
static_assert(sizeof(CascadeFrustum) == 0x114 && offsetof(CascadeFrustum, corners) == 0x0c);

// A camera object (ctx+0x28; also each g_CameraTable slot): self-indexed,
// active entry = cam + [cam] * 0x70. Offsets are from that entry. In gameplay
// the builder's camera objects are stack copies of g_CameraTable entries.
//   +0x10 4x4 rows: rotation rows +0x10/+0x20/+0x30, position +0x40 (w = 1).
//         The rendered camera's axes are the ROWS: R = -row0, U = row1,
//         F = row2; the builder inverts the entry into the view, so writing
//         E' = E*M renders axes' = M^-1 * axes (docs/camera.md for the
//         measured row signs and the closed form the carrier writes).
//   +0x50 near, +0x54 far, +0x58 fov (radians, 4:3-normalized; the builder
//         takes halfH = fov * 0.375 * aspect), +0x5c..+0x68 the composite's
//         dofParams, +0x6c a DOF strength (filterParams.w = 1 - it).
// Left-handed pipeline: clip.w = +z_view.
// The entry's settings are a CamSettings record (game/camera.hpp): matrix =
// the world rows, lens.dof[0..3] = the composite's dofParams, lens.dof[4] =
// the DOF strength, lens.x64 (+0x74) copied to ctx+0xe74.
constexpr uintptr_t kCamEntryStride = 0x70;
constexpr uintptr_t kCamEntryWorld = 0x10;  // the active entry's CamSettings
static_assert(kCamEntryWorld + offsetof(CamSettings, lens.near_z) == 0x50 &&
              kCamEntryWorld + offsetof(CamSettings, lens.fov) == 0x58 &&
              kCamEntryWorld + offsetof(CamSettings, lens.dof) == 0x5c &&
              kCamEntryWorld + offsetof(CamSettings, lens.x64) == 0x74);

// A camera object's active entry: cam + 0x10 + [cam] * 0x70.
inline const CamSettings &camera_entry(const uint32_t *cam)
{
    return *reinterpret_cast<const CamSettings *>(reinterpret_cast<const uint8_t *>(cam) + kCamEntryWorld +
                                                  cam[0] * kCamEntryStride);
}

struct ViewContext {
    uint8_t r000[0x10];
    int32_t vpX, vpY, vpW, vpH;  // +0x10 viewport (ViewCtx_GetViewport)
    uint8_t vpUnscaled;          // +0x20 0 = ViewCtx_GetViewport scales by the render scale
    uint8_t r021[0x24 - 0x21];
    float uiScale;               // +0x24 vpH / 480 (GUI readers only, view_blocks.md)
    uint32_t *camera;            // +0x28 camera object, null = identity defaults
    uint8_t postChain;           // +0x2c run the post chain for this sub-view (RenderShell_EndSubView)
    uint8_t r02d[0x30 - 0x2d];
    float tanH, tanV;            // +0x30 frustum half-extents (render constants)
    Frustum frustum;             // +0x38 the view
    Frustum frustumShadow;       // +0x250 near .. near + sum of the cascade splits
    uint32_t r468;               // +0x468
    CascadeFrustum cascades[4];  // +0x46c four shadow cascades (ViewContext_BuildCascadeFrusta)
    uint8_t r8bc[0x8c0 - 0x8bc];
    uint8_t cascadesB[0x900 - 0x8c0]; // +0x8c0
    uint8_t cascadesC[0x940 - 0x900]; // +0x900
    float cascadeSplits[4];      // +0x940 split distances, base * 3^i
    uint32_t objectMaskIdx;      // +0x950 selects objectMasks[] (0 from the builder)
    uint8_t whole[0xa70 - 0x954];     // +0x954 whole view (ViewContext_BuildCascadeFrusta, count 1)
    uint8_t wholeB[0xa80 - 0xa70];    // +0xa70
    uint8_t wholeC[0xa90 - 0xa80];    // +0xa80
    // Bits an object's cull mask must share with objectMasks[objectMaskIdx]
    // for the scene pass to draw it (ObjectOcclusionQueries_PollAndMarkVisible).
    // The builder sets [0] = 0xf.
    uint32_t objectMasks[4];     // +0xa90
    float view[16];              // +0xaa0 world -> view (the camera entry, inverted)
    float cameraWorld[16];       // +0xae0 the camera entry (rows; position at +0x30)
    float proj[16];              // +0xb20
    float viewProj[16];          // +0xb60 view * proj -> the g_ViewContextTable record
    float prevViewProj[16];      // +0xba0 last build's viewProj
    uint8_t rbe0[0xbf0 - 0xbe0];
    // ViewContext_FitShadowCascades' outputs (docs/shadows.md):
    float cascadeViewProj[4][16];   // +0xbf0 world -> cascade clip (the shadow pass's record)
    float cascadeAtlas[4][16];      // +0xcf0 world -> atlas UV + depth (globalLightData[11..26])
    float cascadeScaleBias[4][4];   // +0xdf0 base NDC -> atlas (sx/2, -sy/8, (ox+1)/2, i/4 - oy/8 + 1/8)
    float shadowBase[16];           // +0xe30 world -> whole-shadow-range ortho
    float re70;                  // +0xe70 0.672015 with a camera, 1.0 without (role unknown)
    float re74;                  // +0xe74 camera entry +0x74 (role unknown)
};
static_assert(offsetof(ViewContext, vpX) == 0x10 && offsetof(ViewContext, vpUnscaled) == 0x20);
static_assert(offsetof(ViewContext, uiScale) == 0x24 && offsetof(ViewContext, postChain) == 0x2c);
static_assert(offsetof(ViewContext, camera) == 0x28 && offsetof(ViewContext, tanH) == 0x30);
static_assert(offsetof(ViewContext, frustum) == 0x38 && offsetof(ViewContext, frustumShadow) == 0x250);
static_assert(offsetof(ViewContext, r468) == 0x468 && offsetof(ViewContext, cascadeSplits) == 0x940);
static_assert(offsetof(ViewContext, whole) == 0x954 && offsetof(ViewContext, objectMasks) == 0xa90);
static_assert(offsetof(ViewContext, view) == 0xaa0 && offsetof(ViewContext, cameraWorld) == 0xae0);
static_assert(offsetof(ViewContext, proj) == 0xb20 && offsetof(ViewContext, viewProj) == 0xb60);
static_assert(offsetof(ViewContext, prevViewProj) == 0xba0 && offsetof(ViewContext, re70) == 0xe70);
static_assert(offsetof(ViewContext, cascadeViewProj) == 0xbf0 && offsetof(ViewContext, cascadeAtlas) == 0xcf0);
static_assert(offsetof(ViewContext, cascadeScaleBias) == 0xdf0 && offsetof(ViewContext, shadowBase) == 0xe30);
static_assert(offsetof(ViewContext, cascades) == 0x46c && offsetof(ViewContext, cascadesB) == 0x8c0);
static_assert(sizeof(ViewContext) == 0xe78);

// ---- globals ----------------------------------------------------------------------
using g_SineTable = GlobalArray<float, 0x00cf1900u, 0x2000>;  // sin over one turn, filled at boot
using g_TwoPi = Global<float, 0x00d2ea5cu>;                   // 2*pi (writable data)
using g_CascadeSplitSum = Global<float, 0x019c579cu>;         // the sum of the cascade splits
using g_ViewContextRecordNext = Global<uint8_t, 0x00ed9d42u>; // next g_ViewContextRecords entry this frame
// Write side of g_ViewContextTable: record (bufIdx * 32 + idx); the read side
// is the g_ViewContextTable pointer.
using g_ViewContextRecords = GlobalArray<ViewContextRecord, 0x018c45e0u, 64>;
constexpr uintptr_t g_AtmosphereDataBuffers = 0x017e41e0u;   // + bufIdx * 0x700 -> record +0x60
constexpr uintptr_t g_GlobalLightDataBuffers = 0x018c0fe0u;  // + bufIdx * 0x1b00 -> record +0x64
// The scratch draw record PgPrimitiveScratchRecord_Submit copies into the
// queue (PgPrimitive layout; the primitive parameters are Submit's args).
using g_ScratchPrimitive = Global<PgPrimitive, 0x01163708u>;
// The scratch command buffer: base pointer and next free dword.
using g_ScratchCmdBase = Global<uint32_t *, 0x00ff36c0u>;
using g_ScratchCmdNext = Global<uint32_t, 0x00ff36d4u>;

// ---- callees ------------------------------------------------------------------------
// ViewCtx_GetViewport(ctx, &x, &y, &w (EDX), &h (ECX)), stdcall.
inline constexpr Function<void(ViewContext *ctx, int32_t *x, int32_t *y, int32_t *w, int32_t *h)>
    ViewCtx_GetViewport{"ViewCtx_GetViewport", 0x0085a7e0u, {STK, STK, STK, EDX, ECX}};
inline constexpr Function<void(const float *src, float *dst)> Matrix_Inverse4x4{"Matrix_Inverse4x4", 0x008225c0u,
                                                                                 {ESI, EDI}};
// The game's static D3DX: out = a * b (row vectors), stdcall.
inline constexpr Function<float *(float *out, const float *a, const float *b)> D3DXMatrixMultiply{
    "D3DXMatrixMultiply", 0x0096bd94u, {STK, STK, STK}};
// Frustum_Build(frustum, cameraWorld, the four corner directions), stdcall.
inline constexpr Function<void(Frustum *f, const float *cam, const float *c0, const float *c1, const float *c2,
                               const float *c3)>
    Frustum_Build{"Frustum_Build", 0x00857140u, {STK, STK, STK, STK, STK, STK}};
// ViewContext_BuildCascadeFrusta(splits (EAX, count entries), ctx, frustum,
// outA, outB, outC, count, the four corner directions), stdcall.
inline constexpr Function<void(const float *splits, ViewContext *ctx, const Frustum *f, void *a, void *b, void *c,
                               uint32_t count, const float *c0, const float *c1, const float *c2, const float *c3)>
    ViewContext_BuildCascadeFrusta{"ViewContext_BuildCascadeFrusta",
                                   0x0085a3f0u,
                                   {EAX, STK, STK, STK, STK, STK, STK, STK, STK, STK, STK}};
// The cascade fit, stdcall(ctx), `ret 4`. Reimplemented
// (reimpl/render/fit_shadow_cascades.hpp); its only caller is the builder
// reimplementation, which calls ours directly (no entry).
inline constexpr Function<void(ViewContext *ctx)> ViewContext_FitShadowCascades{
    "ViewContext_FitShadowCascades", 0x00859ad0u, {STK}};
// Light/camera world matrix from eye and target: rows right, up, forward =
// normalize(target - eye), position = eye (up from world Y; near-vertical
// forward falls back). (EAX target, out, eye), `ret 8`.
inline constexpr Function<void(const float *target, float *out, const float *eye)> Matrix_LookAtToWorld{
    "Matrix_LookAtToWorld", 0x008257c0u, {EAX, STK, STK}};
// The game's static D3DX (import thunk): out = (v, 1) * m, divided by w; stdcall.
inline constexpr Function<float *(float *out, const float *v, const float *m)> D3DXVec3TransformCoord{
    "D3DXVec3TransformCoord", 0x0096bd70u, {STK, STK, STK}};
// PgMaterial_BindScratchAndViewType (0x00854740; file-image slot -> 0x02537cb0,
// patched at runtime to plaintext 0x00500476 -> 0x00854749;
// docs/reverse_engineering/data/vm_thunks_runtime.csv).
// Called before a scratch-record Submit with ECX = a material object: gives it
// a scratch index if it has none (+0x180 == 0xffff; table 0x01163770, counter
// 0x01163704), then sets the scratch record's materialIdx (+0x3c) and type
// (+0x44, from the material's +0xa0 / +0x5c). Reads only ECX (EAX/EDX are
// overwritten before use, ESI is saved).
inline constexpr Function<void(const void *material)> PgMaterial_BindScratchAndViewType{
    "PgMaterial_BindScratchAndViewType", 0x00854740u, {ECX}};
// Plaintext cdecl(float) (0x008547e0..0x0085483b): clamps depth to
// [1.0f, 16383.0f] and writes trunc((1.0 / depth) * 16383.0) to
// g_ScratchPrimitive.r34 (0x0116373c).
inline constexpr Function<void(float depth)> PgPrimitive_SetDepthKey{"PgPrimitive_SetDepthKey", 0x008547e0u, {STK}};
// PgPrimitiveScratchRecord_Submit(EAX primCount, EDX minIndex, primType,
// maxIndex, startIndex, vertexCount, p5, materialIdx), cdecl. Copies the scratch
// record into the queue with those draw fields (PgPrimitive +0x20, +0x14,
// +0x10, +0x18, +0x1c, +0x24); with geometry bound, numVertices becomes
// min(maxIndex - minIndex + 1, the vertex buffer's count) instead of vertexCount.
// RenderShell_DrawRecordPrimitives: DrawIndexedPrimitive(primType, 0,
// minIndex, numVertices, startIndex, primCount), or DrawPrimitive(primType,
// +0x1c, primCount) without geometry.
inline constexpr Function<void(uint32_t count, uint32_t first, uint32_t p1, uint32_t p2, uint32_t p3, uint32_t p4,
                               uint32_t p5, uint32_t p6)>
    PgPrimitiveScratchRecord_Submit{"PgPrimitiveScratchRecord_Submit",
                                    0x00854910u,
                                    {EAX, EDX, STK, STK, STK, STK, STK, STK}};

// The builder itself: its real entry is the plaintext prologue 0x008591a0
// (Ghidra: ViewContext_BuildCameraConstants_Gate; push ebp; mov ebp,esp;
// and esp,-16), which jumps through the call gate
// [0x024cd494] -> 0x00506a26 (sub esp,0xa4) -> the body 0x008591ac; stdcall.
// Reimplemented (reimpl/render/build_camera_constants.hpp); this declares its entry.
inline constexpr Function<void(ViewContext *ctx)> ViewContext_BuildCameraConstants{
    "ViewContext_BuildCameraConstants", 0x008591a0u, {STK}, Pops{4}};

} // namespace mc2vr::game
