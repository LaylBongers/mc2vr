// The post chain's bloom object (PgLtiBloom): the fields, globals and callees
// PgLtiBloom_EmitPasses (0x0074fae0, bloom vtable 0x00bd4a14 slot 1) reads.
// Note: docs/motion_blur.md; Ghidra plate of PgLtiBloom_EmitPasses.
//
// "Material" fields are the per-pass materials RenderShell_EmitScreenQuad
// draws with.
#pragma once

#include <cstddef>
#include <cstdint>

#include "game/dx9.hpp"
#include "game/function.hpp"
#include "game/global.hpp"
#include "game/pg_primitive.hpp"

namespace mc2vr::game {

// ---- the PgLtiBloom object (partial) ----------------------------------------------------
// The composite material's film grain transform is written per frame: an
// offset (r068), scale (r070) and angle (r078) and the two rows built from
// them (vsConsts; .z untouched).
struct PgLtiBloom {
    uint8_t x0000[4];
    float radius;                     // +0x04: the blur radius of downsample levels 0 and 1 (x0.4, x0.8)
    float imageParams[2];             // +0x08 -> composite imageParams.xy
    float adaptRate[2];               // +0x10 -> adaptation constant .yz (and pow(.y, .z * dt))
    float adaptParams[4];             // +0x18 -> the adaptation pass's second constant
    float filterParams[3];            // +0x28 -> composite filterParams.xyz
    float motionBlurScale;            // +0x34 -> composite MotionBlurVelocityScale.x
    uint8_t x0038[0x460 - 0x38];
    PgMaterial downsampleMat[4];      // +0x0460: per level
    PgMaterial blurAMat[4];           // +0x0aa0: per level, a blur pair's first pass
    PgMaterial blurBMat[4];           // +0x10e0: per level, its second pass
    PgMaterial lum64Mat;              // +0x1720
    PgMaterial lumMat[2];             // +0x18b0: the 16x16 and 4x4 steps
    PgMaterial lum1Mat;               // +0x1bd0
    PgMaterial adaptMat;              // +0x1d60
    PgMaterial compositeMat;          // +0x1ef0
    PgMaterial combinerMat;           // +0x2080: the half-size pass, the bloom combiner (inferred, docs/bloom.md)
    uint8_t x2210[0x22a0 - 0x2210];
    IDirect3DSurface9 *downsampleRT[4];  // +0x22a0
    IDirect3DSurface9 *blurRT[4];     // +0x22b0: the blur pairs' temporaries
    uint8_t x22c0[4];
    IDirect3DSurface9 *adaptRT;       // +0x22c4: the adaptation draw's target: the persistent adapted value
                                      // ("_pPrevAdaptiveLuminanceSurface", texture PrevAdaptiveLumTex)
    IDirect3DSurface9 *combinerRT;    // +0x22c8: its target, the composite's blurMap
    uint8_t x22cc[0x22d4 - 0x22cc];
    IDirect3DSurface9 *lum64RT;       // +0x22d4
    IDirect3DSurface9 *lumRT[2];      // +0x22d8: 16x16, 4x4
    IDirect3DSurface9 *lum1RT;        // +0x22e0
    IDirect3DSurface9 *adaptPrevRT;   // +0x22e4: op 22's copy of it before the step ("AdaptiveLuminance"): the
                                      // adaptation's previousLuminanceMap and the composite's luminanceMap
};
static_assert(offsetof(PgLtiBloom, radius) == 0x04 && offsetof(PgLtiBloom, imageParams) == 0x08 &&
              offsetof(PgLtiBloom, adaptRate) == 0x10 && offsetof(PgLtiBloom, adaptParams) == 0x18 &&
              offsetof(PgLtiBloom, filterParams) == 0x28 && offsetof(PgLtiBloom, motionBlurScale) == 0x34);
static_assert(offsetof(PgLtiBloom, downsampleMat) == 0x460 && offsetof(PgLtiBloom, blurAMat) == 0xaa0 &&
              offsetof(PgLtiBloom, blurBMat) == 0x10e0 && offsetof(PgLtiBloom, lum64Mat) == 0x1720 &&
              offsetof(PgLtiBloom, lumMat) == 0x18b0 && offsetof(PgLtiBloom, lum1Mat) == 0x1bd0 &&
              offsetof(PgLtiBloom, adaptMat) == 0x1d60 && offsetof(PgLtiBloom, compositeMat) == 0x1ef0 &&
              offsetof(PgLtiBloom, combinerMat) == 0x2080);
static_assert(offsetof(PgLtiBloom, downsampleRT) == 0x22a0 && offsetof(PgLtiBloom, blurRT) == 0x22b0 &&
              offsetof(PgLtiBloom, adaptRT) == 0x22c4 && offsetof(PgLtiBloom, combinerRT) == 0x22c8 &&
              offsetof(PgLtiBloom, lum64RT) == 0x22d4 && offsetof(PgLtiBloom, lumRT) == 0x22d8 &&
              offsetof(PgLtiBloom, lum1RT) == 0x22e0 && offsetof(PgLtiBloom, adaptPrevRT) == 0x22e4);
// Offsets for the code that addresses the object bytewise (vr/adaptation).
constexpr uintptr_t kBloomLum64RT = offsetof(PgLtiBloom, lum64RT);
constexpr uintptr_t kBloomLumRT = offsetof(PgLtiBloom, lumRT);
constexpr uintptr_t kBloomLum1RT = offsetof(PgLtiBloom, lum1RT);
constexpr uintptr_t kBloomAdaptRT = offsetof(PgLtiBloom, adaptRT);
constexpr uintptr_t kBloomAdaptPrevRT = offsetof(PgLtiBloom, adaptPrevRT);

// ---- PgLtiBloom_CreateSurfaces ---------------------------------------------------------
// Its code range: it creates the bloom surfaces with direct device CreateTexture
// calls, the BlurH/BlurV pyramid and the combiner as A16B16G16R16 (16-bit
// integer) render targets, the luminance chain as A16B16G16R16F
// (docs/bloom.md, hooks/bloom_targets.hpp).
constexpr uintptr_t kBloomCreateSurfacesBegin = 0x0074dea0;
constexpr uintptr_t kBloomCreateSurfacesEnd = 0x0074eb21;

// ---- globals ---------------------------------------------------------------------------
// The scratch constant buffer the emitters allocate vec4 constants from:
// base pointer and next free byte offset.
using g_ScratchConstBase = Global<uint8_t *, 0x00ff36d0u>;
// The current environment (0x00dcc420, blended towards the target at 0x00dccfb0
// by FUN_004edcc0; applied into the bloom object by FUN_004eb450): its
// authored bloom threshold and multiplier, which nothing applies, and its
// grain opacity, which the apply step skips (static, docs/bloom.md).
using g_EnvBloomThreshold = Global<float, 0x00dcc550u>;
using g_EnvBloomMultiplier = Global<float, 0x00dcc554u>;
using g_EnvBloomGrainyOpacity = Global<float, 0x00dcc580u>;
using g_ScratchConstNext = Global<uint32_t, 0x00ff36c8u>;
// The post-FX grain LCG state (x * 0x19660d + 0x3c6ef35f).
using g_PostFxGrainRng = Global<uint32_t, 0x017d2f5cu>;
// The float 0.95 (a shared constant in .data; the level-3 blur radius here).
using g_Const_0_95 = Global<float, 0x00dfcdc4u>;
// FUN_0074efe0's buffer and count: static locals of PgLtiBloom_EmitPasses,
// zeroed on first use (guard bit 0).
using DAT_019947d0 = GlobalArray<uint32_t, 0x019947d0u, 0x100>;
using DAT_01994bd0 = Global<uint32_t, 0x01994bd0u>;
using DAT_019c5144 = Global<uint32_t, 0x019c5144u>;
// Technique objects the passes draw with: every pass but the composite, and
// the composite (shader3.bin 0x24e990).
using g_PostFxQuadTechnique = Global<uint8_t, 0x0196eef8u>;
using g_PostFxCompositeTechnique = Global<uint8_t, 0x0127b6b0u>;
// PS constant registers of the passes' static effect-pass objects, resolved by
// shader constant name at load (each class's *_ResolveConstants, vtable slot 4):
// the blur pairs' g_PostFxBlurPassA/B ("blurScale"), the luminance steps'
// g_PostFxLumPass / g_PostFxLumFinalPass ("texSize"), g_PostFxAdaptiveLumPass,
// and the composite's g_PostFxCompositePass (0x0127b470, +0xfc..+0x134).
using g_BlurPassA_BlurScale = Global<ShaderConstParam, 0x01971e4cu>;
using g_BlurPassB_BlurScale = Global<ShaderConstParam, 0x0196f82cu>;
using g_LumPass_TexSize = Global<ShaderConstParam, 0x0127b154u>;       // the 16x16 and 4x4 steps
using g_LumFinalPass_TexSize = Global<ShaderConstParam, 0x0127b04cu>;  // the 1x1 step
using g_AdaptiveLum_AdaptiveParams = Global<ShaderConstParam, 0x0127b45cu>;        // dt, rate, pow
using g_AdaptiveLum_MinmaxAdaptiveParams = Global<ShaderConstParam, 0x0127b464u>;  // bloom+0x18..+0x24
using g_CompositeImageParams = Global<ShaderConstParam, 0x0127b56cu>;
using g_CompositeFilterParams = Global<ShaderConstParam, 0x0127b574u>;
using g_CompositeDofParams = Global<ShaderConstParam, 0x0127b57cu>;
using g_CompositeProjectParams = Global<ShaderConstParam, 0x0127b584u>;
using g_CompositeMotionBlurX = Global<ShaderConstParam, 0x0127b58cu>;
using g_CompositeMotionBlurY = Global<ShaderConstParam, 0x0127b594u>;
using g_CompositeMotionBlurW = Global<ShaderConstParam, 0x0127b59cu>;
using g_CompositeMotionBlurScale = Global<ShaderConstParam, 0x0127b5a4u>;

// ---- functions -------------------------------------------------------------------------
// thiscall, no stack arguments, plain ret.
inline constexpr Function<void(PgLtiBloom *bloom)> PgLtiBloom_EmitPasses{"PgLtiBloom_EmitPasses", 0x0074fae0u, {ECX}};
// Submits the scratch record (its cmdStream / viewId) as a w x h screen quad
// drawn with the technique and material; stdcall, ret 0x14.
inline constexpr Function<void(int32_t w, int32_t h, uintptr_t technique, PgMaterial *material, uint32_t a5)>
    RenderShell_EmitScreenQuad{"RenderShell_EmitScreenQuad", 0x00853980u, {STK, STK, STK, STK, STK}};
// The sun/lens-flare quads into main (inferred); returns the count drawn. cdecl.
inline constexpr Function<int32_t(uint32_t *quads, uint32_t count)> FUN_0074efe0{"FUN_0074efe0", 0x0074efe0u,
                                                                                 {STK, STK}};

} // namespace mc2vr::game
