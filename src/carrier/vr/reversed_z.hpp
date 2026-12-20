// Reversed-Z for the scene depth (docs/depth_precision.md): the physical
// depth state of the bound depth surface, translated centrally at the device.
//
// The game's Dx9_* caches and every caller hold the LOGICAL depth state (the
// stock sense: smaller = nearer, clear to 1). While a reversed surface is
// bound, each SetRenderState(ZFUNC / DEPTHBIAS / SLOPESCALEDEPTHBIAS) and each
// Clear(ZBUFFER) reaching the device is translated by the involutions in
// reversed_z_math.hpp; this module tracks the logical state itself, so a
// switch between a reversed and a standard surface re-issues the physical
// state from it. The caches stay valid: the translation is a bijection
// applied to every call (docs/hooks.md, the device-vtable rule's exceptions).
//
// Depths that don't come from the view's projection: the screen-space vertex
// shaders (ours, reimpl/shaders/screen_depth.hlsli) write literal depths in
// the stock sense and flip them to 1 - z while the flag in VS constant
// kReversedDepthRegister is 1. This module keeps that register at 1 while the
// bound depth surface is reversed, 0 otherwise, at every draw of one of
// them: uploaded when one is bound, when the surface class changes, and after
// any upload, state block or Reset that touches the register.
//
// Surfaces: every depth surface is reversed except the two whose depth
// producers don't use the view projection: the shadow atlas (orthographic
// light matrices, docs/shadows.md) and the HUD layer's depth (2D,
// docs/hud.md). The scene depth must be a float format
// (VK_FORMAT_D32_SFLOAT_S8_UINT, through DXVK's d3d9.useD32forD24 set by the
// launcher, docs/launcher.md); anything else is fatal.
//
// Main thread (D3D9 device use is main-thread-only).
#pragma once

#include <windows.h>
#include <d3d9.h>  // types only

#include <cstdint>

namespace mc2vr::reversed_z {

// The VS float constant holding the screen-space depth flag (.x): c255. None
// of the replaced originals declares it; another shader's upload over it is
// followed by ours (on_vs_constants).
constexpr uint32_t kReversedDepthRegister = 255;

// Hook services (hooks/depth_state, hooks/device, hooks/shader_reimpl).
struct DeviceServices {
    // The device's own SetRenderState, bypassing the translation.
    HRESULT (*set_render_state)(D3DRENDERSTATETYPE state, DWORD value);
    // The device's own SetVertexShaderConstantF.
    HRESULT (*set_vs_constant)(UINT start, const float *data, UINT count);
    // One of our screen-space vertex shaders.
    bool (*is_screen_space_vs)(IDirect3DVertexShader9 *vs);
};

// The device's birth (hooks/device.cpp hook_device, before the engine sees
// it) and the end of a successful Reset: the device holds D3D9's default
// state with whatever depth surface it binds itself (the implicit one). The
// logical state restarts at the defaults and the physical state is issued
// for the bound surface.
void on_device(IDirect3DDevice9 *device, DeviceServices services);
void on_reset_done(IDirect3DDevice9 *device);

// The device's SetRenderState: the value to forward. `ret` is the call's
// return address, `stack` the words above its arguments (census attribution).
DWORD on_set_render_state(D3DRENDERSTATETYPE state, DWORD value, uintptr_t ret, const uint32_t *stack);
// The device's Clear: the depth to forward.
float on_clear(DWORD flags, D3DCOLOR color, float z, uintptr_t ret, const uint32_t *stack);
// A depth surface just bound on the device (the physical one, after scene
// MSAA's mapping; nullptr = none, which keeps the current mapping).
void on_depth_bound(IDirect3DSurface9 *physical);
// The device's SetVertexShader (after it) and SetVertexShaderConstantF
// (after it): the screen-space depth flag.
void on_vertex_shader(IDirect3DVertexShader9 *vs);
void on_vs_constants(uint32_t start, uint32_t count);
// A record's draw (reimpl/render/submit_to_gpu.cpp), in view type
// `view_type`: the per-view-type counters, the census tap and the miss check
// (a draw depth-testing a reversed surface whose vertex shader is neither
// ours nor takes the view's camera).
void on_record_draw(uint8_t view_type);
// After a D3D state block's Apply (which restores device state past the
// vtable): the physical depth state for the bound surface again.
void reassert();

// The carrier's scene depth was created (vr/render_outputs.cpp): its Vulkan
// format must be VK_FORMAT_D32_SFLOAT_S8_UINT (fatal otherwise). Logs the
// format line.
void on_scene_depth_created(IDirect3DSurface9 *depth);

// True if `surface` takes the reversed mapping (any surface but the shadow
// atlas and the HUD layer's depth).
bool is_reversed_surface(IDirect3DSurface9 *surface);

// 10 s window report (render_dump's poller).
void report_window();

} // namespace mc2vr::reversed_z
