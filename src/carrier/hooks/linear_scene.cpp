// The linear pipeline's scene twins and its present-path encode — see
// linear_scene.hpp.

#include "hooks/linear_scene.hpp"

#include <cstdint>
#include <cstring>
#include <unordered_map>
#include <vector>

#include "game/render_shell.hpp"
#include "hooks/device.hpp"
#include "hooks/ps_output_decode.hpp"
#include "hooks/shader_reimpl.hpp"
#include "log.hpp"
#include "shaders/LinearEncodeFP.h"
#include "vr/adaptation.hpp"
#include "vr/render_outputs.hpp"
#include "vr/reversed_z.hpp"
#include "vr/satellite_feed.hpp"

namespace mc2vr::hooks::linear_scene {

namespace {

// Render thread only (binds, Reset): no lock. A record is valid for the
// creation it was made for (shader_reimpl's serial): a creation at a reused
// address gets a new serial, and the old twin is released here, on the render
// thread, at the next bind of that address.
struct Twin {
    uint32_t serial;
    IDirect3DPixelShader9 *twin;  // nullptr: bind the original (one of ours, linear already)
};
std::unordered_map<IDirect3DPixelShader9 *, Twin> g_twins;
CreatePs g_create = nullptr;
SetPs g_set_direct = nullptr;
IDirect3DPixelShader9 *g_game_ps = nullptr, *g_bound = nullptr;
bool g_scene = false;
unsigned long long w_twinned_binds = 0, w_binds = 0;
unsigned g_created = 0, g_ours = 0, g_reused = 0;

IDirect3DPixelShader9 *twin_for(IDirect3DPixelShader9 *ps)
{
    const shader_reimpl::ShaderInfo info = shader_reimpl::info_of(ps);
    auto it = g_twins.find(ps);
    if (it != g_twins.end()) {
        if (it->second.serial == info.serial) return it->second.twin;
        // The address was reused for another shader: forget the old twin.
        if (it->second.twin != nullptr) it->second.twin->Release();
        g_twins.erase(it);
        g_reused++;
    }
    Twin t{info.serial, nullptr};
    if (info.linear) {
        g_ours++;
    } else {
        UINT size = 0;
        ps->GetFunction(nullptr, &size);
        std::vector<uint32_t> code(size / 4);
        if (size < 8 || FAILED(ps->GetFunction(code.data(), &size))) {
            fatal("linear: pixel shader %p (%s): GetFunction failed (%u bytes)", (void *)ps,
                  info.name ? info.name : "the game's", size);
        }
        const std::vector<uint32_t> patched = ps_output_decode::patch(code.data(), code.size());
        if (patched.empty()) {
            fatal("linear: no scene twin for pixel shader %p (%s, %u bytes): the output-decode patch can't take it",
                  (void *)ps, info.name ? info.name : "the game's", size);
        }
        t.twin = g_create(reinterpret_cast<const DWORD *>(patched.data()));
        if (t.twin == nullptr) {
            fatal("linear: the device refused the scene twin of pixel shader %p (%s, %u bytes)", (void *)ps,
                  info.name ? info.name : "the game's", size);
        }
        g_created++;
    }
    g_twins.emplace(ps, t);
    return t.twin;
}

IDirect3DPixelShader9 *choose(IDirect3DPixelShader9 *ps)
{
    if (ps == nullptr || !g_scene || !shader_reimpl::linear_pipeline()) return ps;
    w_binds++;
    IDirect3DPixelShader9 *const twin = twin_for(ps);
    if (twin == nullptr) return ps;
    w_twinned_binds++;
    return twin;
}

IDirect3DSurface9 *shell_surface(uintptr_t offset)
{
    uint8_t *const shell = game::g_RenderShellPtrB::get();
    return shell != nullptr ? *reinterpret_cast<IDirect3DSurface9 **>(shell + offset) : nullptr;
}

// ---- the present-path encode ----
IDirect3DPixelShader9 *g_encode_ps = nullptr;  // survives Reset (D3D9 shaders aren't pool resources)
IDirect3DTexture9 *g_copy = nullptr;           // D3DPOOL_DEFAULT: released at Reset
IDirect3DSurface9 *g_copy_surface = nullptr;
D3DSURFACE_DESC g_copy_desc = {};
unsigned long long w_encoded = 0, w_encoded_no_post = 0;

void release_copy()
{
    if (g_copy_surface != nullptr) g_copy_surface->Release();
    if (g_copy != nullptr) g_copy->Release();
    g_copy_surface = nullptr;
    g_copy = nullptr;
    g_copy_desc = {};
}

void ensure_copy(IDirect3DDevice9 *device, const D3DSURFACE_DESC &src)
{
    if (g_copy != nullptr && g_copy_desc.Width == src.Width && g_copy_desc.Height == src.Height &&
        g_copy_desc.Format == src.Format) {
        return;
    }
    release_copy();
    if (FAILED(device->CreateTexture(src.Width, src.Height, 1, D3DUSAGE_RENDERTARGET, src.Format, D3DPOOL_DEFAULT,
                                     &g_copy, nullptr)) ||
        g_copy == nullptr || FAILED(g_copy->GetSurfaceLevel(0, &g_copy_surface))) {
        fatal("linear: the encode copy (%ux%u fmt %u) can't be created", src.Width, src.Height, (unsigned)src.Format);
    }
    g_copy_desc = src;
}

struct EncodeVertex {
    float x, y, z, rhw, u, v;
};

// The scene buffer's linear light into `dst`, display-encoded (rgb^(1/2.2),
// the inverse of the twins' decode): a copy of the source rectangle, then a
// screen quad through LinearEncodeFP. The device state is restored with a
// state block; RT0 and depth go back to what the engine's bind caches say.
void encode(IDirect3DDevice9 *dev, IDirect3DSurface9 *src, const RECT *src_rect, IDirect3DSurface9 *dst,
            const RECT *dst_rect)
{
    D3DSURFACE_DESC sd = {}, dd = {};
    if (FAILED(src->GetDesc(&sd)) || FAILED(dst->GetDesc(&dd)) || sd.MultiSampleType != D3DMULTISAMPLE_NONE) {
        fatal("linear: the scene buffer's present copy: GetDesc failed or the source is multisampled");
    }
    if (g_encode_ps == nullptr) {
        g_encode_ps = g_create(reinterpret_cast<const DWORD *>(mc2vr::shaders::LinearEncodeFP));
        if (g_encode_ps == nullptr) fatal("linear: the device refused LinearEncodeFP");
    }
    ensure_copy(dev, sd);
    const RECT full_src = {0, 0, (LONG)sd.Width, (LONG)sd.Height};
    const RECT full_dst = {0, 0, (LONG)dd.Width, (LONG)dd.Height};
    const RECT &s = src_rect != nullptr ? *src_rect : full_src;
    const RECT &d = dst_rect != nullptr ? *dst_rect : full_dst;
    if (!device::stretch_surfaces(src, &s, g_copy_surface, &s, D3DTEXF_NONE)) {
        fatal("linear: copying the scene buffer for the present encode failed");
    }

    IDirect3DStateBlock9 *state = nullptr;
    if (FAILED(dev->CreateStateBlock(D3DSBT_ALL, &state)) || state == nullptr) {
        fatal("linear: CreateStateBlock failed (present encode)");
    }
    IDirect3DSurface9 *const engine_rt = game::g_CurRenderTarget::at(0);
    IDirect3DSurface9 *const engine_ds = game::g_DepthStencilCache::get();

    const float u0 = (float)s.left / (float)sd.Width, u1 = (float)s.right / (float)sd.Width;
    const float v0 = (float)s.top / (float)sd.Height, v1 = (float)s.bottom / (float)sd.Height;
    const float x0 = (float)d.left - 0.5f, x1 = (float)d.right - 0.5f;
    const float y0 = (float)d.top - 0.5f, y1 = (float)d.bottom - 0.5f;
    const EncodeVertex quad[4] = {
        {x0, y0, 0.0f, 1.0f, u0, v0},
        {x1, y0, 0.0f, 1.0f, u1, v0},
        {x0, y1, 0.0f, 1.0f, u0, v1},
        {x1, y1, 0.0f, 1.0f, u1, v1},
    };
    const bool same_size = (s.right - s.left) == (d.right - d.left) && (s.bottom - s.top) == (d.bottom - d.top);

    dev->SetRenderTarget(0, dst);
    dev->SetDepthStencilSurface(nullptr);
    // Inside the engine's scene or not (EndSubmit's copy and EndScene order
    // aside): a scene of our own only if none is open.
    const bool began = SUCCEEDED(dev->BeginScene());
    dev->SetVertexShader(nullptr);
    g_set_direct(g_encode_ps);  // not through linear_scene's bind tracking
    dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1);
    dev->SetTexture(0, g_copy);
    for (DWORD stage = 1; stage < 4; stage++) dev->SetTexture(stage, nullptr);
    const DWORD filter = same_size ? D3DTEXF_POINT : D3DTEXF_LINEAR;
    dev->SetSamplerState(0, D3DSAMP_MINFILTER, filter);
    dev->SetSamplerState(0, D3DSAMP_MAGFILTER, filter);
    dev->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    dev->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    dev->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    dev->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, FALSE);
    dev->SetRenderState(D3DRS_ZENABLE, FALSE);
    dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    dev->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    dev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0xf);
    dev->SetRenderState(D3DRS_FOGENABLE, FALSE);
    dev->SetRenderState(D3DRS_LIGHTING, FALSE);
    dev->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
    dev->SetRenderState(D3DRS_CLIPPLANEENABLE, 0);
    const HRESULT hr = dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(EncodeVertex));
    if (began) dev->EndScene();

    if (engine_rt != nullptr) dev->SetRenderTarget(0, engine_rt);
    dev->SetDepthStencilSurface(engine_ds);
    state->Apply();
    state->Release();
    reversed_z::reassert();  // Apply restored device state past the vtable
    if (FAILED(hr)) fatal("linear: the present encode's draw failed (hr=0x%08lx)", (unsigned long)hr);
}

} // namespace

void on_device(CreatePs create, SetPs set_direct)
{
    g_create = create;
    g_set_direct = set_direct;
    if (g_encode_ps != nullptr) g_encode_ps->Release();  // the old device's (a re-created device)
    g_encode_ps = nullptr;
    on_reset();
}

void on_reset()
{
    for (auto &kv : g_twins) {
        if (kv.second.twin != nullptr) kv.second.twin->Release();
    }
    g_twins.clear();
    g_game_ps = g_bound = nullptr;
    g_scene = false;
    release_copy();
}

IDirect3DPixelShader9 *on_set_ps(IDirect3DPixelShader9 *ps)
{
    g_game_ps = ps;
    g_bound = choose(ps);
    return g_bound;
}

bool on_set_rt0(IDirect3DSurface9 *surface)
{
    IDirect3DSurface9 *const scene = shell_surface(game::kRenderShellRT0Surface);
    const bool now = surface != nullptr && (surface == scene || satellite_feed::is_hdr_surface(surface));
    if (now == g_scene) return false;
    g_scene = now;
    IDirect3DPixelShader9 *const b = choose(g_game_ps);
    if (b == g_bound) return false;
    g_bound = b;
    return true;
}

IDirect3DPixelShader9 *bound()
{
    return g_bound;
}

bool intercepts(IDirect3DSurface9 *src, IDirect3DSurface9 *dst)
{
    if (src == nullptr || dst == nullptr || !shader_reimpl::linear_pipeline()) return false;
    if (src != shell_surface(game::kRenderShellRT0Surface)) return false;
    return dst == render_outputs::front() || dst == shell_surface(game::kRenderShellFront);
}

bool on_stretch_rect(IDirect3DDevice9 *device, IDirect3DSurface9 *src, const RECT *src_rect, IDirect3DSurface9 *dst,
                     const RECT *dst_rect)
{
    if (device == nullptr || !intercepts(src, dst)) return false;
    encode(device, src, src_rect, dst, dst_rect);
    w_encoded++;
    if (!adaptation::post_chain_this_frame()) w_encoded_no_post++;
    return true;
}

void report_window()
{
    if (!shader_reimpl::linear_pipeline()) return;
    MC2VR_LOG("linear: scene binds %llu, %llu of them twinned | twins %u, ours (linear) %u, reused addresses %u | "
              "present copies (scene -> front) re-encoded %llu (%llu in frames without the post chain)",
              w_binds, w_twinned_binds, g_created, g_ours, g_reused, w_encoded, w_encoded_no_post);
    w_binds = w_twinned_binds = 0;
    w_encoded = w_encoded_no_post = 0;
}

} // namespace mc2vr::hooks::linear_scene
