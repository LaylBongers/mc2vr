// The linear pipeline's scene twins (conf shading=modern; docs/post_modern.md,
// step 2).
//
// In the linear pipeline the scene buffer (the render shell's +0x3e90, the
// game's main colour surface) holds linear light. Our receivers' modern
// builds write it (hooks/shader_reimpl.hpp). The game's other shaders drawing into it
// (the sky, clouds, blob shadows, flares, in-world Scaleform, the menus'
// Scaleform and whatever a census didn't catch) write the authored,
// gamma-space colour. While RT0 is the scene buffer, each of them is bound as
// a twin instead: the same bytecode with its colour output decoded (rgb^2.2,
// alpha as written; the oC0 writes go to a spare temp and a short tail decodes
// it). That is exact for opaque, multiply and additive output, and the
// linear-light equivalent for alpha blending. Premultiplied output can't be
// decoded so (the alpha would be decoded with it), so those shaders have
// modern builds (the effects, PgFXFP); so do the shaders that read the scene
// copy (water, refraction).
//
// The game's state caches see only its own objects: the twin is bound
// underneath, at the device, and rebound when RT0 moves on or off the scene
// buffer. ps_3_0 only; a shader the patch can't take (no free temp or
// constant), or a twin the device refuses, is fatal.
//
// The scene buffer holds linear light in every frame, the post chain or not
// (the receivers' builds are fixed at creation). The composite encodes it for
// the display; frames without the post chain (menus, loading screens) reach
// the front through LtiRenderer_EndSubmit's StretchRect(scene -> front)
// instead, and that copy is replaced by an encoding one (on_stretch_rect).
#pragma once

#include <windows.h>
#include <d3d9.h>

namespace mc2vr::hooks::linear_scene {

using CreatePs = IDirect3DPixelShader9 *(*)(const DWORD *code);
using SetPs = HRESULT (*)(IDirect3DPixelShader9 *ps);

// At device creation: the device's own CreatePixelShader (bypassing the
// substitution) for the twins and the encode shader, and its own
// SetPixelShader (bypassing the twin choice) for the encode pass.
void on_device(CreatePs create, SetPs set_direct);
// Before a Reset: the twins and the encode copy are released (the game's
// shaders keep theirs).
void on_reset();

// SetPixelShader(ps) by the game: what to bind instead (ps, or its twin).
IDirect3DPixelShader9 *on_set_ps(IDirect3DPixelShader9 *ps);
// SetRenderTarget(0, surface) by the game (its own surface, before scene
// MSAA's mapping). Returns true when the bound pixel shader must change
// (bound() then gives it).
bool on_set_rt0(IDirect3DSurface9 *surface);
IDirect3DPixelShader9 *bound();

// Whether on_stretch_rect takes this copy (scene MSAA then resolves the real
// source first: the encode reads it).
bool intercepts(IDirect3DSurface9 *src, IDirect3DSurface9 *dst);
// StretchRect(src -> dst) by the game, after scene MSAA's resolve. In the
// linear pipeline a copy of the scene buffer into the front (EndSubmit's
// menu/loading path) is done here instead, display-encoded: true when done
// (skip the original call), false to let the raw copy run.
bool on_stretch_rect(IDirect3DDevice9 *device, IDirect3DSurface9 *src, const RECT *src_rect, IDirect3DSurface9 *dst,
                     const RECT *dst_rect);

// 10 s window report: twins created, binds, present copies encoded.
void report_window();

} // namespace mc2vr::hooks::linear_scene
