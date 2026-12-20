// debug_depth_census=on: the depth state reaching the device, per 10 s window
// (docs/depth_precision.md "Verification"). Taps in vr/reversed_z.cpp, at
// the device's SetRenderState and Clear:
//   - D3DRS_ZFUNC values set, logical -> physical;
//   - D3DRS_DEPTHBIAS / D3DRS_SLOPESCALEDEPTHBIAS values, logical -> physical;
//   - Clear flags, colour and depth (in -> out);
//   - record draws per view type: the vertex shader's depth (the view's
//     camera, or screen-space), the bound depth (reversed / standard / none)
//     and ZENABLE; the screen-space draws depth-testing a reversed surface
//     also by shader pair (the FNV-1a bytecode hashes of tools/shader_hash.py,
//     and our registry names);
// the first three each per bound depth surface (with its kind, size, sample count and Vulkan
// format, from DXVK's interop) and per caller (the return address and the
// first code address above it on the stack, described with
// describe_code_address). Log only; inert unless enabled.
#pragma once

#include <windows.h>
#include <d3d9.h>  // types only

#include <cstdint>

namespace mc2vr::depth_census {

bool set_enabled(const char *value);
bool enabled();

// A depth render state at the device: what the game set and what the device got.
void on_render_state(IDirect3DSurface9 *surface, bool reversed, D3DRENDERSTATETYPE state, DWORD logical,
                     DWORD physical, uintptr_t ret, const uint32_t *stack);
// A Clear at the device: its depth in and out.
void on_clear(IDirect3DSurface9 *surface, bool reversed, DWORD flags, D3DCOLOR color, float z_in, float z_out,
              uintptr_t ret, const uint32_t *stack);

// A record's draw (the SubmitToGPU walk).
void on_draw(uint8_t view_type, bool surface_reversed, bool no_surface, bool zenable, bool screen_space,
             IDirect3DVertexShader9 *vs);

// 10 s window report (render_dump's poller).
void report_window();

} // namespace mc2vr::depth_census
