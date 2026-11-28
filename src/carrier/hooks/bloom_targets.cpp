// The bloom chain in fp16 targets — see bloom_targets.hpp.

#include "hooks/bloom_targets.hpp"

#include <cstdint>

#include "game/bloom.hpp"
#include "log.hpp"

namespace mc2vr::hooks::bloom_targets {

namespace {

bool g_linear = false;
unsigned g_swapped = 0;  // targets created as fp16 so far (logged individually: init and each Reset)

} // namespace

void on_device(IDirect3DDevice9 *device)
{
    g_linear = false;
    IDirect3D9 *d3d = nullptr;
    D3DDEVICE_CREATION_PARAMETERS cp{};
    D3DDISPLAYMODE mode{};
    HRESULT hr = E_FAIL;
    if (device != nullptr && SUCCEEDED(device->GetDirect3D(&d3d)) && d3d != nullptr) {
        if (SUCCEEDED(device->GetCreationParameters(&cp)) &&
            SUCCEEDED(d3d->GetAdapterDisplayMode(cp.AdapterOrdinal, &mode))) {
            hr = d3d->CheckDeviceFormat(cp.AdapterOrdinal, cp.DeviceType, mode.Format,
                                        D3DUSAGE_RENDERTARGET | D3DUSAGE_QUERY_FILTER, D3DRTYPE_TEXTURE,
                                        D3DFMT_A16B16G16R16F);
        }
        d3d->Release();
    }
    g_linear = hr == D3D_OK;
    MC2VR_LOG("bloom: %s (filtered A16B16G16R16F render targets: hr=0x%08lx)",
              g_linear ? "linear, in fp16 targets" : "the game's packed 16-bit integer targets", (unsigned long)hr);
}

bool linear()
{
    return g_linear;
}

D3DFORMAT texture_format(D3DFORMAT format, DWORD usage, UINT width, UINT height, const void *caller)
{
    const auto at = reinterpret_cast<uintptr_t>(caller);
    if (!g_linear || format != D3DFMT_A16B16G16R16 || !(usage & D3DUSAGE_RENDERTARGET) ||
        at < game::kBloomCreateSurfacesBegin || at >= game::kBloomCreateSurfacesEnd) {
        return format;
    }
    g_swapped++;
    MC2VR_LOG("bloom: target %ux%u created as A16B16G16R16F (was A16B16G16R16; #%u, caller %p)", width, height,
              g_swapped, caller);
    return D3DFMT_A16B16G16R16F;
}

} // namespace mc2vr::hooks::bloom_targets
