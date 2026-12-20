// The device's depth state for reversed-Z (vr/reversed_z.hpp,
// docs/depth_precision.md): SetRenderState (vtable slot 57) and Clear (slot
// 43) translated at the device; SetVertexShader (slot 92) observed for the
// screen-space vertex shaders' depth flag. Installed at the device's birth, after the
// core slots and before the debug censuses' slots (which then see the game's
// logical values). The physical-state service handed to vr/reversed_z is the
// device's own SetRenderState, past the translation.
#pragma once

#include <windows.h>
#include <d3d9.h>  // types only

namespace mc2vr::hooks::depth_state {

// From hooks/device.cpp hook_device (main thread; the engine has not seen the
// device yet). A failed slot hook is fatal.
void install(IDirect3DDevice9 *device);

} // namespace mc2vr::hooks::depth_state
