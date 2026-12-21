// See depth_state.hpp.

#include "hooks/depth_state.hpp"

#include <safetyhook.hpp>

#include <cstdint>

#include "debug/prof_gpu.hpp"
#include "hooks/device.hpp"
#include "hooks/shader_reimpl.hpp"
#include "log.hpp"
#include "vr/reversed_z.hpp"

namespace mc2vr::hooks::depth_state {

namespace {

// d3d9.h method order (SetRenderState 57 is the runtime-pinned anchor, hooks/device.cpp).
constexpr size_t SLOT_Clear = 43;
constexpr size_t SLOT_SetRenderState = 57;
constexpr size_t SLOT_SetVertexShader = 92;

// Leaked by design (hooks/device.hpp).
safetyhook::VmHook *g_setrs_hook = nullptr;
safetyhook::VmHook *g_clear_hook = nullptr;
safetyhook::VmHook *g_setvs_hook = nullptr;
IDirect3DDevice9 *g_device = nullptr;

// The words above a stdcall handler's last argument: the caller's stack.
template <typename T>
const uint32_t *stack_above(const T *last_arg)
{
    return reinterpret_cast<const uint32_t *>(last_arg + 1);
}

HRESULT __stdcall setrs_hook(IDirect3DDevice9 *self, D3DRENDERSTATETYPE state, DWORD value)
{
    const DWORD physical = reversed_z::on_set_render_state(state, value, (uintptr_t)__builtin_return_address(0),
                                                           stack_above(&value));
    return g_setrs_hook->stdcall<HRESULT>(self, state, physical);
}

HRESULT __stdcall clear_hook(IDirect3DDevice9 *self, DWORD count, const D3DRECT *rects, DWORD flags,
                             D3DCOLOR color, float z, DWORD stencil)
{
    const float physical = reversed_z::on_clear(flags, color, z, (uintptr_t)__builtin_return_address(0),
                                                stack_above(&stencil));
    prof_gpu::op_begin("clear");  // debug_trace: its own GPU segment
    const HRESULT hr = g_clear_hook->stdcall<HRESULT>(self, count, rects, flags, color, physical, stencil);
    prof_gpu::op_end();
    return hr;
}

HRESULT __stdcall setvs_hook(IDirect3DDevice9 *self, IDirect3DVertexShader9 *vs)
{
    const HRESULT hr = g_setvs_hook->stdcall<HRESULT>(self, vs);
    reversed_z::on_vertex_shader(vs);  // a screen-space one gets the depth flag
    return hr;
}

bool is_screen_space_vs(IDirect3DVertexShader9 *vs)
{
    return shader_reimpl::is_screen_space_vs(vs);
}

// The device's own SetRenderState: the physical depth state re-issued by
// vr/reversed_z (not translated again, not seen by the censuses).
HRESULT set_render_state_direct(D3DRENDERSTATETYPE state, DWORD value)
{
    return g_setrs_hook->stdcall<HRESULT>(g_device, state, value);
}

} // namespace

void install(IDirect3DDevice9 *device)
{
    g_device = device;
    // On this device's cloned vtable (a re-created device is hooked again; every
    // device shares DXVK's methods, so the trampolines stay equivalent).
    g_setrs_hook = device::hook_method(SLOT_SetRenderState, (void *)&setrs_hook, "SetRenderState (reversed-Z)");
    g_clear_hook = device::hook_method(SLOT_Clear, (void *)&clear_hook, "Clear (reversed-Z)");
    g_setvs_hook = device::hook_method(SLOT_SetVertexShader, (void *)&setvs_hook, "SetVertexShader (reversed-Z)");
    MC2VR_LOG("D3D: hooked SetRenderState (slot %u), Clear (slot %u), SetVertexShader (slot %u): reversed-Z "
              "depth state",
              (unsigned)SLOT_SetRenderState, (unsigned)SLOT_Clear, (unsigned)SLOT_SetVertexShader);
    reversed_z::on_device(device, {&set_render_state_direct, &device::set_vs_constant_direct, &is_screen_space_vs});
}

} // namespace mc2vr::hooks::depth_state
