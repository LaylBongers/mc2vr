// The clouds pass (PgClouds, vtable 0x00bab5b0): the object fields, static
// techniques and passes (Ghidra PgCloudRenderVP / PgCloudRenderFP), globals and
// callees PgClouds_EmitCloudRender1 (0x0047ded0, slot 3) and
// PgClouds_EmitCloudRender2 (0x0047e8c0, slot 6) use. Source of truth: their
// Ghidra plates and types (docs/view_rewrite.md "Clouds").
#pragma once

#include <cstddef>
#include <cstdint>

#include "game/dx9.hpp"
#include "game/function.hpp"
#include "game/global.hpp"
#include "game/pg_primitive.hpp"

namespace mc2vr::game {

// ---- the PgClouds object (partial) ----------------------------------------------------
// The constant block (10 vec4, identical in both emitters) is built from the
// parameters; only the sky matrix depends on the camera. Roles from the
// shaders (PgCloudRenderVP1 / FP1, docs/reverse_engineering/sky_clouds.md;
// live values in parentheses). The cloud layer is the clouds' mesh scaled by
// planeExtent around the camera, at altitude above it, thickness thick. The
// sky parameters the block also reads: game/render_shell.hpp (SkyParams).
struct PgClouds {
    uintptr_t vtable;          // +0x00: kPgCloudsVtable (0x00bab5b0)
    uint8_t x004[0x10 - 0x04];
    float texRepeat;           // +0x10: texture repeats per extent (1.25): c2.xz = it / extent
    float planeExtent;         // +0x14: the mesh's scale (7000): c3.x
    float altitude;            // +0x18: the layer's middle above the camera (750): c3.yz = it +- thickness / 2
    float fadeStart;           // +0x1c: radial fade, full opacity inside (world units; x c2 into texture units)
    float fadeEnd;             // +0x20: radial fade, zero outside: c9.xy
    uint8_t x024[0x54 - 0x24];
    float thickness;           // +0x54: (125): c3.w; c9.w factor
    uint8_t x058[4];
    float phaseG;              // +0x5c: Cornette-Shanks anisotropy g: c4.xyz = 3(1-g^2)/(2(g^2+2)), g^2+1, -2g
    float scatter;             // +0x60: the phase function's strength: c4.w
    float extinction;          // +0x64: per 1000 units of density: c9.zw = it / 1000, thickness * it / 1000
    uint8_t x068[4];
    float tint[3];             // +0x6c: c6.xyz / c7.xyz factors
    float blend;               // +0x78: k: c6/c7 = lerp(1, sky colour, k)
    float densityLo;           // +0x7c: density [lo, hi] -> 0..1: c8.xy = 1/(hi - lo), lo/(lo - hi)
    float densityHi;           // +0x80
    float opacityLo;           // +0x84: ... -> opacity [lo, hi]: c8.zw = hi - lo, lo
    float opacityHi;           // +0x88
    uint8_t x08c[0x260 - 0x8c];
    PgMaterial render1Mat;     // +0x260: the record's material (EmitCloudRender1)
    PgMaterial render2Mat;     // +0x3f0: the record's material (EmitCloudRender2)
    uint8_t x580[0x690 - 0x580];
    uint8_t streams[0x6a8 - 0x690];  // +0x690: embedded; its address is the scratch record's streamDataList
    PgGeometry geometry;       // +0x6a8: embedded; the scratch record's geometryObj
    uint8_t x6b0[0x6c4 - 0x6b0];
    IDirect3DSurface9 *outRT;  // +0x6c4: the half-size clouds target (mCloudOutRT)
};
static_assert(offsetof(PgClouds, texRepeat) == 0x10 && offsetof(PgClouds, planeExtent) == 0x14 &&
              offsetof(PgClouds, altitude) == 0x18 && offsetof(PgClouds, fadeStart) == 0x1c &&
              offsetof(PgClouds, fadeEnd) == 0x20 && offsetof(PgClouds, thickness) == 0x54 &&
              offsetof(PgClouds, phaseG) == 0x5c && offsetof(PgClouds, scatter) == 0x60 &&
              offsetof(PgClouds, extinction) == 0x64 && offsetof(PgClouds, tint) == 0x6c &&
              offsetof(PgClouds, blend) == 0x78 && offsetof(PgClouds, densityLo) == 0x7c &&
              offsetof(PgClouds, densityHi) == 0x80 && offsetof(PgClouds, opacityLo) == 0x84 &&
              offsetof(PgClouds, opacityHi) == 0x88);
static_assert(offsetof(PgClouds, render1Mat) == 0x260 && offsetof(PgClouds, render2Mat) == 0x3f0 &&
              offsetof(PgClouds, streams) == 0x690 && offsetof(PgClouds, geometry) == 0x6a8 &&
              offsetof(PgClouds, outRT) == 0x6c4);

// ---- the shader programs the emitters draw with -------------------------------------
// Static objects, each built by its own static initializer; the instance
// names are the ones Pg_RegisterShaders registers them under
// ("PgCloudRenderVP1" ...). The class names are inferred from them:
//   - CloudRenderVP: a Technique subclass (vtable 0x00bab568) whose resolver
//     (PgCloudRenderVP_ResolveConstantRegisters, slot 4) adds "cQuad0".."cQuad9"
//     and "g_ViewProjMtx"; VP1 and VP2;
//   - CloudRenderFP: an EffectPass subclass (vtable 0x00bab580,
//     PgCloudRenderFP_ResolveConstantRegisters) adding "cQuad0".."cQuad9"; FP1.
// FP2 is a plain EffectPass. Each FP follows its VP in .bss (16-byte
// aligned); they are separate objects.
constexpr uint32_t kCloudsConstCount = 10;
struct CloudRenderVP {                          // Ghidra PgCloudRenderVP
    Technique base;
    ShaderConstParam cQuad[kCloudsConstCount];  // +0x114 c0..c9 <- the constant block
    ShaderConstParam viewProjMtx;               // +0x164 "g_ViewProjMtx" <- the sky matrix
};
static_assert(offsetof(CloudRenderVP, cQuad) == 0x114 && offsetof(CloudRenderVP, viewProjMtx) == 0x164 &&
              sizeof(CloudRenderVP) == 0x16c);
struct CloudRenderFP {                          // Ghidra PgCloudRenderFP
    EffectPass base;
    ShaderConstParam cQuad[kCloudsConstCount];  // +0xfc c0..c9 <- the constant block
};
static_assert(offsetof(CloudRenderFP, cQuad) == 0xfc && sizeof(CloudRenderFP) == 0x14c);

using g_PgCloudRenderVP1 = Global<CloudRenderVP, 0x01284120u>;  // PgClouds_EmitCloudRender1
using g_PgCloudRenderFP1 = Global<CloudRenderFP, 0x01284290u>;  // PgClouds_EmitCloudRender1 (PS cQuad0..9)
using g_PgCloudRenderVP2 = Global<CloudRenderVP, 0x012843e0u>;  // PgClouds_EmitCloudRender2
using g_PgCloudRenderFP2 = Global<EffectPass, 0x01284550u>;     // PgClouds_EmitCloudRender2's pass (no emitter constants)

// ---- globals --------------------------------------------------------------------------
// -1.0 in .data (c9.y = it / (b^2 - a^2)).
using g_CloudsNegOne = Global<float, 0x00dfcb5cu>;

// ---- callees --------------------------------------------------------------------------
// Clamps the object's parameters (+0x50..+0x88) to their ranges. EAX = object.
inline constexpr Function<void(PgClouds *clouds)> PgClouds_ClampParams{"PgClouds_ClampParams", 0x0047c810u, {EAX}};
// RenderShell vtable slot 17 (+0x44), thiscall (shell, technique, &streams, 1):
// a no-op (`ret 0xc`, 0x008306c0) on the live base vtable.
inline constexpr Method<uint32_t(void *shell, const Technique *technique, void *const *streams, uint32_t n)>
    RenderShell_Slot17{"RenderShell vtbl slot 17", 0x44, {ECX, STK, STK, STK}};

// The emitters themselves: thiscall (this, the camera's world matrix: inverted,
// translation zeroed, for the sky matrix), ret 4.
// Reimplemented (reimpl/render/clouds_emit.hpp); these declare their entries.
inline constexpr Function<void(PgClouds *clouds, const float *camera)> PgClouds_EmitCloudRender1{
    "PgClouds_EmitCloudRender1", 0x0047ded0u, {ECX, STK}, Pops{4}};
inline constexpr Function<void(PgClouds *clouds, const float *camera)> PgClouds_EmitCloudRender2{
    "PgClouds_EmitCloudRender2", 0x0047e8c0u, {ECX, STK}, Pops{4}};

} // namespace mc2vr::game
