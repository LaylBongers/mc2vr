// Debug-only device slots for debug_trace and the censuses, installed via
// device::hook_method at device creation: SetPixelShader (debug_trace_shaders,
// material / light census), SetRenderState / SetPixelShaderConstantF
// (gui / camera census) and the four Draw*Primitive* methods (draw counts).
// Observe + forward only.
#pragma once

#include <windows.h>
#include <d3d9.h> // types only

namespace mc2vr::census_hooks {

// From hooks/device.cpp hook_device (main thread, the engine has not seen the
// device yet). No-op unless one of those censuses is on.
void install(IDirect3DDevice9 *device);

} // namespace mc2vr::census_hooks
