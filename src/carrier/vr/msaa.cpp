// Scene MSAA — see msaa.hpp.

#include "vr/msaa.hpp"

#include <windows.h>
#include <d3d9.h>

#include <cstring>

#include "game/addresses.h"
#include "game/dx9.hpp"
#include "game/render_shell.hpp"
#include "hooks/device.hpp"
#include "log.hpp"
#include "vr/render_outputs.hpp"

namespace mc2vr::msaa {

namespace {

uint32_t g_samples = 4;  // 0 = off
bool g_checked = false;
bool g_supported = false;  // checked (at the first takeover); unsupported is fatal

// Sampler stages as the device numbers them: 0..15, then the vertex samplers
// D3DVERTEXTEXTURESAMPLER0..3 (257..260) as bits 16..19.
int stage_bit(DWORD stage)
{
    if (stage < 16) return (int)stage;
    if (stage >= D3DVERTEXTEXTURESAMPLER0 && stage <= D3DVERTEXTEXTURESAMPLER3) {
        return 16 + (int)(stage - D3DVERTEXTEXTURESAMPLER0);
    }
    return -1;
}

enum class State : uint8_t {
    InSync,     // both hold the same image
    MsaaNewer,  // drawn into since the last resolve
    RealNewer,  // the real surface was written (StretchRect destination): the stand-in is stale
};

struct StandIn {
    const char *name;
    uintptr_t surface_off;  // RenderShell slot of the real surface (texture level 0)
    uintptr_t texture_off;  // RenderShell slot of its texture
    IDirect3DSurface9 *real = nullptr;     // identity only (the engine owns it)
    IDirect3DBaseTexture9 *texture = nullptr;
    IDirect3DSurface9 *msaa = nullptr;     // ours
    State state = State::InSync;
    uint32_t stages = 0;  // stage bits where its texture is bound
};

StandIn g_standins[2] = {
    {"main", MC2_RS_RT_TABLE_OFF, game::kRenderShellMainTexture},
    {"depthCopy", MC2_RS_RT_TABLE_OFF + 0xcu, game::kRenderShellDepthCopyTexture},
};

// Device bindings (render thread): the physical RT0, and the logical and
// physical depth.
IDirect3DSurface9 *g_phys_rt0 = nullptr;
IDirect3DSurface9 *g_logical_ds = nullptr;
IDirect3DSurface9 *g_phys_ds = nullptr;

// Window counters.
enum class Why : uint8_t { Copy, Sampler, Unbind, Intercepted, Count };  // why a real surface was resolved
enum class Fallback : uint8_t { Intercepted, Sampled, Dst, Format, Size, Rect, Failed, Count };  // why not directly
uint64_t g_resolves[(int)Why::Count] = {}, g_fallbacks[(int)Fallback::Count] = {};
uint64_t g_direct = 0, g_stale_binds = 0, g_failures = 0;

bool active() { return g_samples != 0 && g_supported; }

uint8_t *shell() { return reinterpret_cast<uint8_t *>(game::render_shell()); }
template <class T>
T shell_field(uintptr_t offset)
{
    return *reinterpret_cast<T *>(shell() + offset);
}

D3DMULTISAMPLE_TYPE configured_type() { return (D3DMULTISAMPLE_TYPE)g_samples; }

void require_format(IDirect3D9 *d3d, const D3DDEVICE_CREATION_PARAMETERS &cp, D3DFORMAT format)
{
    DWORD quality = 0;
    const HRESULT hr =
        d3d->CheckDeviceMultiSampleType(cp.AdapterOrdinal, cp.DeviceType, format, TRUE, configured_type(), &quality);
    if (FAILED(hr)) {
        fatal("msaa: msaa=%u, but %ux is not supported for format %u (hr %08lx)", g_samples, g_samples,
              (unsigned)format, (unsigned long)hr);
    }
}

StandIn *standin_for_real(IDirect3DSurface9 *s)
{
    if (s == nullptr) return nullptr;
    for (StandIn &si : g_standins) {
        if (si.real == s && si.msaa != nullptr) return &si;
    }
    return nullptr;
}

StandIn *standin_for_msaa(IDirect3DSurface9 *s)
{
    if (s == nullptr) return nullptr;
    for (StandIn &si : g_standins) {
        if (si.msaa == s) return &si;
    }
    return nullptr;
}

bool is_msaa(IDirect3DSurface9 *s)
{
    return s != nullptr && (s == render_outputs::front() || s == render_outputs::depth() || standin_for_msaa(s));
}

void resolve(StandIn &si, Why why)
{
    if (SUCCEEDED(device::stretch_rect_raw(si.msaa, nullptr, si.real, nullptr, D3DTEXF_NONE))) {
        si.state = State::InSync;
        g_resolves[(int)why]++;
    } else {
        g_failures++;
    }
}

bool same_rect(const RECT &a, const RECT &b)
{
    return a.left == b.left && a.top == b.top && a.right == b.right && a.bottom == b.bottom;
}

RECT full_rect(const D3DSURFACE_DESC &d) { return RECT{0, 0, (LONG)d.Width, (LONG)d.Height}; }

bool inside(const RECT &r, const D3DSURFACE_DESC &d)
{
    return r.left >= 0 && r.top >= 0 && r.left < r.right && r.top < r.bottom && r.right <= (LONG)d.Width &&
           r.bottom <= (LONG)d.Height;
}

// Whether a copy out of `si` (stale) into `dst` can be the resolve itself:
// DXVK resolves an MSAA source in one operation when nothing is stretched
// and the formats match (D3D9: a multisampled StretchRect source cannot be
// scaled). Same rects, so position and filtering don't matter either.
Fallback direct_check(const D3DSURFACE_DESC &sd, IDirect3DSurface9 *dst, const D3DSURFACE_DESC &dd, const RECT &s,
                      const RECT &d)
{
    if (standin_for_real(dst) != nullptr || is_msaa(dst) || dd.MultiSampleType != D3DMULTISAMPLE_NONE) {
        return Fallback::Dst;
    }
    if (dd.Format != sd.Format) return Fallback::Format;
    if (dd.Width != sd.Width || dd.Height != sd.Height) return Fallback::Size;
    if (!same_rect(s, d) || !inside(s, sd)) return Fallback::Rect;
    return Fallback::Count;  // OK
}

void release(StandIn &si)
{
    if (si.msaa != nullptr) {
        si.msaa->Release();
    }
    si.msaa = nullptr;
    si.real = nullptr;
    si.texture = nullptr;
    si.state = State::InSync;
    si.stages = 0;
}

// The depth the device gets for a logical depth, given the physical RT0.
IDirect3DSurface9 *physical_depth(IDirect3DSurface9 *logical)
{
    if (!active() || logical == nullptr) {
        return logical;
    }
    // An own engine scene depth (in-game AA on) is replaced by the MSAA
    // carrier depth: nothing samples it.
    IDirect3DSurface9 *const scene = shell_field<IDirect3DSurface9 *>(MC2_RS_RT_SCENEDEPTH_OFF);
    IDirect3DSurface9 *ds = logical;
    if (ds == scene && render_outputs::depth() != nullptr) {
        ds = render_outputs::depth();
    }
    return is_msaa(ds) == is_msaa(g_phys_rt0) ? ds : nullptr;
}

} // namespace

bool set_samples(const char *value)
{
    if (std::strcmp(value, "off") == 0 || std::strcmp(value, "0") == 0) g_samples = 0;
    else if (std::strcmp(value, "2") == 0) g_samples = 2;
    else if (std::strcmp(value, "4") == 0) g_samples = 4;
    else if (std::strcmp(value, "8") == 0) g_samples = 8;
    else return false;
    MC2VR_LOG("msaa: msaa=%s", value);
    return true;
}

D3DMULTISAMPLE_TYPE outputs_type(IDirect3DDevice9 *device, D3DFORMAT front_format, D3DFORMAT depth_format)
{
    if (g_samples == 0 || device == nullptr) {
        return D3DMULTISAMPLE_NONE;
    }
    if (!g_checked) {
        g_checked = true;
        IDirect3D9 *d3d = nullptr;
        D3DDEVICE_CREATION_PARAMETERS cp = {};
        if (FAILED(device->GetDirect3D(&d3d)) || d3d == nullptr || FAILED(device->GetCreationParameters(&cp))) {
            fatal("msaa: GetDirect3D / GetCreationParameters failed");
        }
        const D3DFORMAT main_format = D3DFMT_A16B16G16R16F, depth_copy_format = D3DFMT_G32R32F;
        require_format(d3d, cp, front_format);
        require_format(d3d, cp, depth_format);
        require_format(d3d, cp, main_format);
        require_format(d3d, cp, depth_copy_format);
        d3d->Release();
        g_supported = true;
        MC2VR_LOG("msaa: scene MSAA %ux on", g_samples);
    }
    return g_supported ? configured_type() : D3DMULTISAMPLE_NONE;
}

void ensure(IDirect3DDevice9 *device)
{
    if (!active() || device == nullptr || !render_outputs::active()) {
        return;
    }
    for (StandIn &si : g_standins) {
        IDirect3DSurface9 *const real = shell_field<IDirect3DSurface9 *>(si.surface_off);
        if (real == si.real && si.msaa != nullptr) {
            continue;
        }
        if (si.msaa != nullptr) {
            MC2VR_LOG("msaa: %s changed %p -> %p, re-creating its stand-in", si.name, si.real, real);
            if (g_phys_rt0 == si.msaa) {
                g_phys_rt0 = nullptr;  // still bound; the engine's next bind replaces it
            }
            release(si);
        }
        D3DSURFACE_DESC d = {};
        if (real == nullptr || FAILED(real->GetDesc(&d))) {
            continue;
        }
        IDirect3DSurface9 *s = nullptr;
        const HRESULT hr =
            device->CreateRenderTarget(d.Width, d.Height, d.Format, configured_type(), 0, FALSE, &s, nullptr);
        if (FAILED(hr) || s == nullptr) {
            fatal("msaa: create %s stand-in %ux%u fmt=%u failed hr=%08lx", si.name, d.Width, d.Height,
                  (unsigned)d.Format, (unsigned long)hr);
        }
        si.real = real;
        si.texture = shell_field<IDirect3DBaseTexture9 *>(si.texture_off);
        si.msaa = s;
        si.state = State::InSync;  // the engine redraws both every pass
        si.stages = 0;
        MC2VR_LOG("msaa: created %s stand-in %p for %p (%ux%u fmt=%u, %ux)", si.name, s, real, d.Width, d.Height,
                  (unsigned)d.Format, g_samples);
    }
}

void on_reset_before()
{
    for (StandIn &si : g_standins) {
        release(si);
    }
    g_phys_rt0 = g_logical_ds = g_phys_ds = nullptr;
}

void on_reset_done()
{
    g_phys_rt0 = g_logical_ds = g_phys_ds = nullptr;
}

IDirect3DSurface9 *map_render_target(DWORD index, IDirect3DSurface9 *logical)
{
    if (!active() || index != 0) {
        if (index == 0) g_phys_rt0 = logical;
        return logical;
    }
    // Unbinding a stand-in whose texture sits on a sampler: resolve now, a
    // later draw may sample it without a new SetTexture.
    if (StandIn *prev = standin_for_msaa(g_phys_rt0)) {
        if (prev->real != logical && prev->state == State::MsaaNewer && prev->stages != 0) {
            resolve(*prev, Why::Unbind);
        }
    }
    IDirect3DSurface9 *physical = logical;
    if (StandIn *si = standin_for_real(logical)) {
        // A real surface written behind the stand-in (StretchRect
        // destination) is not copied back: MSAA cannot be a StretchRect
        // destination. Not seen in the engine; counted.
        if (si->state == State::RealNewer) {
            g_stale_binds++;
        }
        si->state = State::MsaaNewer;
        physical = si->msaa;
    }
    g_phys_rt0 = physical;
    return physical;
}

IDirect3DSurface9 *map_depth(IDirect3DSurface9 *logical)
{
    g_logical_ds = logical;
    g_phys_ds = physical_depth(logical);
    return g_phys_ds;
}

bool depth_after_rt0(IDirect3DSurface9 **physical)
{
    if (!active()) {
        return false;
    }
    IDirect3DSurface9 *const ds = physical_depth(g_logical_ds);
    if (ds == g_phys_ds) {
        return false;
    }
    g_phys_ds = ds;
    *physical = ds;
    return true;
}

HRESULT stretch_rect(IDirect3DSurface9 *src, const RECT *src_rect, IDirect3DSurface9 *dst, const RECT *dst_rect,
                     D3DTEXTUREFILTERTYPE filter)
{
    if (!active() || src == nullptr || dst == nullptr) {
        return device::stretch_rect_raw(src, src_rect, dst, dst_rect, filter);
    }
    StandIn *const si = standin_for_real(src);
    D3DSURFACE_DESC sd = {}, dd = {};
    const bool descs = SUCCEEDED(src->GetDesc(&sd)) && SUCCEEDED(dst->GetDesc(&dd));
    RECT s = {}, d = {};
    if (descs) {
        s = src_rect != nullptr ? *src_rect : full_rect(sd);
        d = dst_rect != nullptr ? *dst_rect : full_rect(dd);
    }
    if (StandIn *di = standin_for_real(dst)) {
        di->state = State::RealNewer;
    }
    HRESULT hr;
    if (si != nullptr && si->state == State::MsaaNewer) {
        // On a sampler the real surface must be current (a later draw may
        // sample it without a new SetTexture).
        Fallback why = si->stages != 0 ? Fallback::Sampled
                       : descs         ? direct_check(sd, dst, dd, s, d)
                                       : Fallback::Rect;
        if (why == Fallback::Count) {
            // Resolve straight into dst; the real surface stays stale.
            hr = device::stretch_rect_raw(si->msaa, src_rect, dst, dst_rect, filter);
            if (SUCCEEDED(hr)) {
                g_direct++;
            } else {
                why = Fallback::Failed;
            }
        }
        if (why != Fallback::Count) {
            g_fallbacks[(int)why]++;
            resolve(*si, Why::Copy);
            hr = device::stretch_rect_raw(src, src_rect, dst, dst_rect, filter);
        }
    } else {
        hr = device::stretch_rect_raw(src, src_rect, dst, dst_rect, filter);
    }
    return hr;
}

void before_intercepted_copy(IDirect3DSurface9 *src, IDirect3DSurface9 *dst)
{
    if (!active()) {
        return;
    }
    if (StandIn *si = standin_for_real(src)) {
        if (si->state == State::MsaaNewer) {
            g_fallbacks[(int)Fallback::Intercepted]++;
            resolve(*si, Why::Intercepted);
        }
    }
    if (StandIn *si = standin_for_real(dst)) {
        si->state = State::RealNewer;
    }
}

void before_set_texture(DWORD stage, IDirect3DBaseTexture9 *texture)
{
    if (!active()) {
        return;
    }
    const int bit = stage_bit(stage);
    for (StandIn &si : g_standins) {
        if (si.msaa == nullptr) continue;
        if (texture != nullptr && texture == si.texture) {
            if (bit >= 0) si.stages |= 1u << bit;
            if (si.state == State::MsaaNewer) {
                resolve(si, Why::Sampler);
            }
        } else if (bit >= 0) {
            si.stages &= ~(1u << bit);
        }
    }
}

void on_begin_submit()
{
    if (active()) {
        game::Dx9_SetRenderState(D3DRS_MULTISAMPLEANTIALIAS, TRUE);
    }
}

void report_window()
{
    if (!active()) {
        return;
    }
    const uint64_t *r = g_resolves, *f = g_fallbacks;
    MC2VR_LOG("msaa: %ux copies: direct=%llu fallbacks(intercepted/sampled/dst/format/size/rect/failed)="
              "%llu/%llu/%llu/%llu/%llu/%llu/%llu | resolves(copy/sampler/unbind/intercepted)=%llu/%llu/%llu/%llu "
              "staleBinds=%llu failures=%llu",
              g_samples, (unsigned long long)g_direct, (unsigned long long)f[0],
              (unsigned long long)f[1], (unsigned long long)f[2], (unsigned long long)f[3], (unsigned long long)f[4],
              (unsigned long long)f[5], (unsigned long long)f[6], (unsigned long long)r[0], (unsigned long long)r[1], (unsigned long long)r[2],
              (unsigned long long)r[3], (unsigned long long)g_stale_binds, (unsigned long long)g_failures);
    for (uint64_t &v : g_resolves) v = 0;
    for (uint64_t &v : g_fallbacks) v = 0;
    g_direct = g_stale_binds = g_failures = 0;
}

} // namespace mc2vr::msaa
