// RenderShell (the render shell object and its per-view helpers): globals and
// the original functions the reimplemented code calls.
#pragma once

#include <cstddef>
#include <cstdint>

#include <windows.h>

#include "game/dx9.hpp"
#include "game/function.hpp"
#include "game/global.hpp"
#include "game/pg_primitive.hpp"
#include "game/texture.hpp"
#include "game/view_context.hpp"

namespace mc2vr::game {

// ---- the render shell object (g_RenderShell) ------------------------------------------
// Partial layout (Ghidra /RenderPath; docs/reverse_engineering/view_blocks.md).
// One sub-view: its view context, in a 0xe80 stride.
struct RenderShellView {
    ViewContext ctx;
    uint8_t xe78[0xe80 - 0xe78];
};
static_assert(sizeof(RenderShellView) == 0xe80);

struct RenderShell {
    uint8_t x0000[0x10];
    RenderShellView views[3];          // +0x0010: 0 = the main view, 1/2 = the split views
    uint16_t viewCount;                // +0x2b90
    uint16_t curView;                  // +0x2b92: the current sub-view
    const uint8_t *reflectionFlag;     // +0x2b94: -> u8, nonzero = the view is the water reflection
    int32_t renderW;                   // +0x2b98
    int32_t renderH;                   // +0x2b9c
    void *listener;                    // +0x2ba0: frame listener (vtbl[1] phase, vtbl[3] publish)
    uint8_t x2ba4[0x2bb0 - 0x2ba4];
    float sunDirNeg[3];                // +0x2bb0: the negated sun direction (FUN_00466be0)
    uint8_t x2bbc[4];
    float cascadeBase;                 // +0x2bc0: the first cascade split
    int32_t aspectMode;                // +0x2bc4: 0 = 4:3, 1 = 16:9, 2/3 = letterbox modes (vr/hud.cpp); split
                                       // views are top/bottom halves at 0, left/right otherwise
    float fovAspect;                   // +0x2bc8: scales the fov by the viewport aspect
    float tanHScale;                   // +0x2bcc: scales tanH
    float uiFactorH;                   // +0x2bd0: the horizontal UI factor
    float renderScale;                 // +0x2bd4
    float saturation;                  // +0x2bd8: -> composite imageParams.z (role inferred)
    uint8_t x2bdc[0x2be4 - 0x2bdc];
    uint32_t frame;                    // +0x2be4: the frame number visibility is stamped with
    uint32_t publishedFrame;           // +0x2be8: last frame published by LtiRenderer_PublishIfNewFrame
    uint8_t x2bec[0x2d28 - 0x2bec];
    IDirect3DDevice9 *device;          // +0x2d28: BeginSubmit's query device
    uint8_t x2d2c[0x3e8c - 0x2d2c];
    PgMaterial *viewportMaterial;      // +0x3e8c: the material of the view builder's viewport record
    IDirect3DSurface9 *rt0Surface;     // +0x3e90: level 0 of mainTexture
    IDirect3DSurface9 *autoDepth;      // +0x3e94: the device's auto depth
    IDirect3DSurface9 *front;          // +0x3e98: the front; the composite's target
    IDirect3DSurface9 *depthCopySurface;  // +0x3e9c: level 0 of depthCopyTexture
    IDirect3DSurface9 *depthSurface;   // +0x3ea0
    uint8_t x3ea4[0x3f88 - 0x3ea4];
    uint32_t r3f88;                    // +0x3f88: cleared to 0 by LtiRenderer_PublishIfNewFrame
    D3DVIEWPORT9 savedViewport;        // +0x3f8c: saved by the first shadow cascade's pass
    IDirect3DTexture9 *colorCopyTexture;  // +0x3fa4: "ColorBufferCopy", fp16 (op 12 destination)
    IDirect3DTexture9 *depthCopyTexture;  // +0x3fa8: "DepthBufferCopy", G32R32F
    uint8_t x3fac[0x43f0 - 0x3fac];
    IDirect3DTexture9 *mainTexture;    // +0x43f0: "ColorBuffer", fp16
    // The sun shadow atlas (PgLtiShadow_CreateSurfaces, RenderCmd_BeginSurfacePass;
    // docs/shadows.md): four square cascades stacked vertically.
    IDirect3DTexture9 *shadowTexture;       // +0x43f4: depth (NULL with the surface fallback)
    IDirect3DSurface9 *shadowSurface;       // +0x43f8: its level 0, or the fallback
    IDirect3DTexture9 *shadowColorTexture;  // +0x43fc: dummy RT0 (colour writes off)
    IDirect3DSurface9 *shadowColorSurface;  // +0x4400: its level 0
    IDirect3DSurface9 *shadowCombined;      // +0x4404: never used after creation
    RECT shadowRects[4];                    // +0x4408: cascade i's quarter of the atlas
    uint32_t skipClear;                // +0x4448: nonzero = BeginSubmit does not clear
};
static_assert(offsetof(RenderShell, views) == 0x10 && offsetof(RenderShell, viewCount) == 0x2b90 &&
              offsetof(RenderShell, curView) == 0x2b92 && offsetof(RenderShell, reflectionFlag) == 0x2b94 &&
              offsetof(RenderShell, renderW) == 0x2b98 && offsetof(RenderShell, renderH) == 0x2b9c &&
              offsetof(RenderShell, listener) == 0x2ba0 && offsetof(RenderShell, sunDirNeg) == 0x2bb0 &&
              offsetof(RenderShell, cascadeBase) == 0x2bc0 && offsetof(RenderShell, aspectMode) == 0x2bc4 &&
              offsetof(RenderShell, fovAspect) == 0x2bc8 && offsetof(RenderShell, tanHScale) == 0x2bcc &&
              offsetof(RenderShell, uiFactorH) == 0x2bd0 && offsetof(RenderShell, renderScale) == 0x2bd4 &&
              offsetof(RenderShell, saturation) == 0x2bd8 && offsetof(RenderShell, frame) == 0x2be4 &&
              offsetof(RenderShell, publishedFrame) == 0x2be8);
static_assert(offsetof(RenderShell, device) == 0x2d28 && offsetof(RenderShell, viewportMaterial) == 0x3e8c &&
              offsetof(RenderShell, rt0Surface) == 0x3e90 && offsetof(RenderShell, autoDepth) == 0x3e94 &&
              offsetof(RenderShell, front) == 0x3e98 && offsetof(RenderShell, depthCopySurface) == 0x3e9c &&
              offsetof(RenderShell, depthSurface) == 0x3ea0 && offsetof(RenderShell, r3f88) == 0x3f88 &&
              offsetof(RenderShell, savedViewport) == 0x3f8c &&
              offsetof(RenderShell, colorCopyTexture) == 0x3fa4 && offsetof(RenderShell, depthCopyTexture) == 0x3fa8 &&
              offsetof(RenderShell, mainTexture) == 0x43f0 && offsetof(RenderShell, shadowTexture) == 0x43f4 &&
              offsetof(RenderShell, shadowSurface) == 0x43f8 && offsetof(RenderShell, shadowColorTexture) == 0x43fc &&
              offsetof(RenderShell, shadowColorSurface) == 0x4400 && offsetof(RenderShell, shadowCombined) == 0x4404 &&
              offsetof(RenderShell, shadowRects) == 0x4408 && offsetof(RenderShell, skipClear) == 0x4448);

// Both pointers hold g_RenderShell (0x017ceaf0).
using g_RenderShellPtr = Global<RenderShell *, 0x00dfb2fcu>;
using g_RenderShellPtrB = Global<uint8_t *, 0x00dfb2f8u>;  // the second render-shell pointer (Ghidra plate)
inline RenderShell *render_shell_b() { return reinterpret_cast<RenderShell *>(g_RenderShellPtrB::get()); }

// Offsets for the code that addresses the shell bytewise.
constexpr uintptr_t kRenderShellViewStride = sizeof(RenderShellView);
constexpr uintptr_t kRenderShellRT0Surface = offsetof(RenderShell, rt0Surface);
constexpr uintptr_t kRenderShellFront = offsetof(RenderShell, front);
constexpr uintptr_t kRenderShellMainTexture = offsetof(RenderShell, mainTexture);
constexpr uintptr_t kRenderShellDepthCopyTexture = offsetof(RenderShell, depthCopyTexture);

// The sky parameters (g_GlobalCamCtx->sky), also the post chain's input
// (PostFx_ChainAndComposite's ESI). Colours c6 / c7 of the clouds blend
// towards colourA / colourB (c6 lights the clouds in FP1; c7 is read by no
// shipped cloud shader).
struct SkyParams {
    uint8_t skyFlag;           // +0x00: 1 skips the clouds' own target, the haze and cloud render 2
    uint8_t x01[0x20 - 0x01];
    float sunDirection[4];     // +0x20: the clouds' c5, the sun quad's placement
    uint8_t x30[0x40 - 0x30];
    float colourA[4];          // +0x40
    uint8_t x50[0x70 - 0x50];
    float colourB[4];          // +0x70
    uint8_t x80[0x178 - 0x80];
    const uint8_t *r178;       // +0x178: its +0x20 -> Technique::skyConsts (MeshBatch_EmitDepthPrepass)
};
static_assert(offsetof(SkyParams, sunDirection) == 0x20 && offsetof(SkyParams, colourA) == 0x40 &&
              offsetof(SkyParams, colourB) == 0x70 &&
              offsetof(SkyParams, r178) == 0x178);

struct GlobalCamCtx {
    uint8_t x000[0x104];
    SkyParams *sky;            // +0x104
    uint8_t postEnabled;       // +0x108: gates the post chain (RenderShell_EndSubView)
};
static_assert(offsetof(GlobalCamCtx, sky) == 0x104 && offsetof(GlobalCamCtx, postEnabled) == 0x108);
using g_GlobalCamCtx = Global<GlobalCamCtx *, 0x00e79dfcu>;

// The engine's device bind caches (Dx9_SetRenderTarget / Dx9_SetDepthStencilSurface
// skip identical binds against them).
using g_CurRenderTarget = GlobalArray<IDirect3DSurface9 *, 0x01175308u, 4>;
using g_DepthStencilCache = Global<IDirect3DSurface9 *, 0x011752b4u>;

// End of a sub-view's build (phase 2): post chain + composite, world markers,
// the HUD and the GUI. Reimplemented (reimpl/render/end_sub_view.hpp); this
// declares its entry.
inline constexpr Function<void(uint32_t phase, uint32_t view)> RenderShell_EndSubView{"RenderShell_EndSubView",
                                                                                      0x0062ee20u, {EAX, EDI}};
// Writes the view blocks from the render size (docs/reverse_engineering/view_blocks.md).
// Reimplemented (reimpl/render/setup_viewports.hpp); this declares its entry.
// AX = view mode (the original reads only AX), ECX = the shell.
inline constexpr Function<void(uint32_t mode, RenderShell *shell)> RenderShell_SetupViewports{
    "RenderShell_SetupViewports", 0x0085a9b0u, {EAX, ECX}};
inline constexpr Function<void(RenderShell *shell, SkyParams *input)> PostFx_ChainAndComposite{
    "PostFx_ChainAndComposite", 0x00468f30u, {ECX, ESI}};
// LtiRenderer vtable slot 14 (+0x38), called between the world markers and the HUD: VirtHook_NoOp
// (0x006b9360, vtable 0x00bd38e8) — it does nothing (Ghidra plate on RenderShell_EndSubView).
inline constexpr Method<void(RenderShell *shell)> LtiRenderer_Slot14{"LtiRenderer vtbl slot 14", 0x38, {ECX}};
using g_CurViewType = Global<uint8_t, 0x01169792u>;
using g_HalfResPassAllowed = Global<uint8_t, 0x01175616u>;
using g_HalfResPassActive = Global<uint8_t, 0x01175617u>;

inline constexpr Function<void(RenderShell *shell, uint32_t slot, uint32_t view)> RenderShell_BindViewTexture{
    "RenderShell_BindViewTexture", 0x00749230u, {EAX, ECX, EDI}};
// The 7 filter/address/LOD-bias sampler states for one bound texture, from
// its samplerFlags (ESI = sampler incl. vertex samplers 257-260, view on the
// stack, ret 4). Reimplemented (reimpl/render/sampler_states.hpp); this
// declares its entry.
inline constexpr Function<void(uint32_t sampler, const TextureView *view)> RenderShell_ApplyViewSamplerStates{
    "RenderShell_ApplyViewSamplerStates", 0x00751240u, {ESI, STK}, Pops{4}};
inline constexpr Function<void()> RenderShell_ViewType9_StretchBlit{"RenderShell_ViewType9_StretchBlit",
                                                                     0x0074adf0u};
inline constexpr Function<void()> RenderShell_BeginHalfResPass{"RenderShell_BeginHalfResPass", 0x0074b3e0u};

// ---- the render shell object and its submit-time vtable slots ----------------------
// At frame time g_RenderShell holds the BASE LtiRenderer_vtbl (0x00bd38e8).
constexpr uintptr_t kRenderShellObject = 0x017ceaf0u;  // g_RenderShell (g_RenderShellPtr points here)
inline RenderShell *render_shell() { return reinterpret_cast<RenderShell *>(kRenderShellObject); }

// Slot 2 LtiRenderer_PublishIfNewFrame (0x0074ada0..0x0074adeb): thiscall
// RenderShell, called by RenderTask_PublishRecords. Reimplemented
// (reimpl/render/publish_frame.hpp); this declares its entry and callees.
inline constexpr Function<void(RenderShell *self)> LtiRenderer_PublishIfNewFrame{
    "LtiRenderer_PublishIfNewFrame", 0x0074ada0u, {ECX}};
inline constexpr Method<void(void *listener, uint32_t phase, int32_t view)> LtiListener_OnViewPhase{
    "LtiListener vtbl slot 1 (OnViewPhase)", 0x04, {ECX, STK, STK}};
inline constexpr Method<void(void *listener)> LtiListener_OnPublish{"LtiListener vtbl slot 3 (OnPublish)", 0x0c,
                                                                    {ECX}};
// Scene -> draw-record build (0x0085ac50..0x0085ad63): ESI = RenderShell *shell,
// called by RenderTask_BuildScene. Reimplemented (reimpl/render/build_scene_records.hpp).
inline constexpr Function<void(RenderShell *shell)> RenderShell_BuildSceneRecords{
    "RenderShell_BuildSceneRecords", 0x0085ac50u, {ESI}};
// Per-view scene primitive emitter (0x00466da0..0x00467820): stdcall(Scene *scene), `ret 4`.
inline constexpr Function<void(void *scene)> Scene_EmitViewPrimitives{"Scene_EmitViewPrimitives", 0x00466da0u, {STK},
                                                                      Pops{4}};
using g_SceneBuildMs = Global<float, 0x01175624u>;
using g_QpcPeriod = Global<float, 0x017d30bcu>;
using g_TimeScale = Global<float, 0x00dfcdc8u>;
using g_ShadowsEnabled = Global<uint8_t, 0x00dfb360u>;
// Unlocks the shell's 3 dynamic buffers (+0x2d64..+0x2e5c) and zeroes their cursors.
inline constexpr Function<void(RenderShell *self)> LtiRenderer_UnlockDynamicBuffers{
    "LtiRenderer_UnlockDynamicBuffers", 0x00852f10u, {ESI}};
// Flips the draw-record ping-pong read globals, sorts g_PrimitiveHead, resets producer state.
inline constexpr Function<void()> PgPrimitive_PublishFrame{"PgPrimitive_PublishFrame", 0x00854da0u};

// One immediate-mode 2D vertex passed to LtiRenderer_Draw2DBatch (stride 0x30).
struct Vertex2D {
    float x, y;          // +0x00, +0x04
    float u, v;          // +0x08, +0x0c
    float rgba[4];       // +0x10..+0x1f
    uint8_t stripBreak;  // +0x20: nonzero (for idx >= 2) duplicates previous index
    uint8_t pad[0x30 - 0x21];
};
static_assert(offsetof(Vertex2D, u) == 0x08 && offsetof(Vertex2D, rgba) == 0x10 &&
              offsetof(Vertex2D, stripBreak) == 0x20 && sizeof(Vertex2D) == 0x30);

// Slot 10 LtiRenderer_Draw2DBatch (0x00853650, +0x28): thiscall(shell, verts,
// count, material, depth, primMode). Copies `count` stride-0x30 Vertex2D
// entries into the dynamic 2D vertex buffer and emits a technique-75 /
// view-type-8 PgPrimitive record (null material defaults to shell->viewportMaterial).
inline constexpr Method<void(RenderShell *shell, const Vertex2D *verts, uint32_t count, const void *material,
                             float depth, uint32_t primMode)>
    LtiRenderer_Draw2DBatch{"LtiRenderer_Draw2DBatch", 0x28, {ECX, STK, STK, STK, STK, STK}};

// Slot 15 LtiRenderer_BeginSubmit (Present prev, BeginScene, GPU sync, clear). AL = go.
// Reimplemented (reimpl/render/begin_submit.hpp); this declares its entry.
inline constexpr Function<bool(RenderShell *self)> LtiRenderer_BeginSubmit{"LtiRenderer_BeginSubmit", 0x0074aaa0u,
                                                                           {ECX}};
// Slot 22 LtiRenderer_EndSubmit 0x0074ac30 (EndScene).
inline constexpr Method<bool(RenderShell *)> LtiRenderer_EndSubmit{"LtiRenderer_EndSubmit", 0x58, {ECX}};

// One frame's GPU submission; called by RenderShell_RenderFrameTimed.
// Reimplemented (reimpl/render/submit_to_gpu.hpp); this declares its entry.
inline constexpr Function<void()> PgPrimitive_SubmitToGPU{"PgPrimitive_SubmitToGPU", 0x00855690u};

// ---- per-frame submit state -----------------------------------------------------------
using g_InRenderFrame = Global<uint8_t, 0x01175615u>;
using g_NameHash_PgPrimitiveSubmitToGPU = Global<uint32_t, 0x0198cf50u>;  // lazy profiler id
using g_PgPrimitiveScratchRecord = Global<uint32_t, 0x01163700u>;        // 0 = nothing built yet
using g_SuppressPresent = Global<uint8_t, 0x011755c3u>;
using g_CurPassObject = Global<uint32_t, 0x0117561cu>;
using g_LastRecViewFlags = Global<uint16_t, 0x00ce7d20u>;  // 0xff = none
using g_LastMaterialBlendMode = Global<uint16_t, 0x00ce7d24u>;  // reset together with g_LastRecViewFlags
using g_RenderCfg_MotionBlur = Global<uint8_t, 0x00dfb363u>;  // Mercs2.ini [Render] MotionBlur -> EffectPass.blurAndTint.x
// Zeroed at each submit start; roles unknown.
using DAT_01163764 = Global<uint32_t, 0x01163764u>;
using DAT_011697c8 = Global<uint32_t, 0x011697c8u>;
using DAT_0116376c = Global<uint32_t, 0x0116376cu>;
using DAT_011697c0 = Global<uint32_t, 0x011697c0u>;
using DAT_00ff36fc = Global<uint32_t, 0x00ff36fcu>;

// Precache rendering (asset warm-up frames at load).
using g_PrecacheRequested = Global<uint8_t, 0x0117560fu>;
using g_PrecacheSmokeDone = Global<uint8_t, 0x0117560cu>;  // precache smoke-test complete / precache allowed
using g_PrecacheStarted = Global<uint8_t, 0x0117560eu>;
using g_PrecacheComplete = Global<uint8_t, 0x0117560du>;
using g_PrecacheDisplayIndex = Global<uint32_t, 0x01175610u>;
inline constexpr Function<bool()> RenderShell_PrecacheLoadStep{"RenderShell_PrecacheLoadStep", 0x007519a0u};
inline constexpr Function<void()> RenderShell_PrecacheFinish{"RenderShell_PrecacheFinish", 0x00751980u};

// Named-texture registry (64-bit name hashes), guarded by a critical section.
using g_TextureRegistry = Global<void *, 0x01175630u>;
constexpr uintptr_t kTextureRegistryLock = 0x01173ffcu;  // g_TextureRegistryLock (CRITICAL_SECTION)
inline CRITICAL_SECTION *texture_registry_lock() { return reinterpret_cast<CRITICAL_SECTION *>(kTextureRegistryLock); }
// Returns the entry or NULL. Callee pops the key pointer.
inline constexpr Function<TextureRegistryEntry *(void *table, const uint64_t *key)> HashTable_FindByHash64{
    "HashTable_FindByHash64", 0x00874370u, {EDI, STK}};

// ---- record walk helpers -----------------------------------------------------------
inline constexpr Function<void(void *cache_block)> RenderShell_ResetDrawStateCache{
    "RenderShell_ResetDrawStateCache", 0x00853e90u, {EAX}};
// Switches the view type (render targets, viewport, states); resets the
// draw-state caches on a change and writes g_CurViewType.
inline constexpr Function<void(uint32_t view_type)> RenderShell_SetViewType{"RenderShell_SetViewType", 0x00856820u,
                                                                            {STK}};
inline constexpr Function<EffectPass *(PgMaterial *material, uint32_t screen_offset)> RenderShell_PickPass_Material{
    "RenderShell_PickPass_Material", 0x00858590u, {STK, STK}};
inline constexpr Function<EffectPass *(PgMaterial *material)> RenderShell_PickPass_0_4{"RenderShell_PickPass_0_4",
                                                                                         0x008587a0u, {EDI}};
inline constexpr Function<EffectPass *(uint8_t view_type, PgMaterial *material)> RenderShell_PickPass_1_3_7{
    "RenderShell_PickPass_1_3_7", 0x00858870u, {AL, EDI}};
inline constexpr Function<void(PgPrimitive *record)> RenderShell_BindRecordStreams{"RenderShell_BindRecordStreams",
                                                                                   0x00856770u, {ESI}};
inline constexpr Function<void(PgPrimitive *record)> RenderShell_DrawRecordPrimitives{
    "RenderShell_DrawRecordPrimitives", 0x008566d0u, {EAX}};
inline constexpr Function<void()> RenderShell_EndHalfResPass{"RenderShell_EndHalfResPass", 0x0074b560u};

// The game's own strings PgPrimitive_SubmitToGPU passes (by address).
using s_PgPrimitive_SubmitToGPU = Global<const char, 0x00be85b0u>;      // "PgPrimitive::SubmitToGPU"
using s_FinishedPrecacheRender = Global<const char, 0x00be85ccu>;       // "- Finished PrecacheRender %i\n"
using s_PrecacheRenderingComplete = Global<const char, 0x00be85ecu>;    // "Precache Rendering Complete.\n"

// The engine's resource registries (by name hash): surfaces and textures.
using g_SurfaceRegistryPtrB = Global<void *, 0x00cfca0cu>;     // surfaces
using g_SurfaceRegistryPtrA = Global<void *, 0x00cfca08u>;     // textures
// Registry vtable slot 7: register(name hash, object, 3), thiscall.
inline constexpr Method<void(void *registry, uint32_t hash, void *object, uint32_t kind)> Registry_Register{
    "Registry_Register", 0x1c, {ECX, STK, STK, STK}};
// The atlas's creation, thiscall(RenderShell); called from RenderSystem_CheckDevice.
// Reimplemented (reimpl/render/shadow_surfaces.hpp); this declares its entry.
inline constexpr Function<void(RenderShell *shell)> PgLtiShadow_CreateSurfaces{"PgLtiShadow_CreateSurfaces",
                                                                             0x00755f80u, {ECX}};

// ---- BeginSubmit -------------------------------------------------------------------
using g_InD3DScene = Global<uint8_t, 0x0117526cu>;  // set after BeginScene succeeds

} // namespace mc2vr::game
