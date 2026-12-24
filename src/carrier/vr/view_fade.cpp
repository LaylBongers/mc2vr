// The view fade — see view_fade.hpp.

#include "vr/view_fade.hpp"

#include <windows.h>
#include <d3d9.h>

#include <atomic>

#include "game/dx9.hpp"
#include "game/render_shell.hpp"
#include "log.hpp"
#include "vr/render_outputs.hpp"
#include "vr/reversed_z.hpp"

namespace mc2vr::view_fade {

namespace {

std::atomic<float> g_alpha[kOwners] = {};  // per owner; the drawn alpha is the largest
std::atomic<uint32_t> g_draws{0}, g_failures{0};

struct Vertex {
    float x, y, z, rhw;
    D3DCOLOR color;
};

} // namespace

void set(Owner owner, float alpha)
{
    g_alpha[owner].store(alpha < 0.0f ? 0.0f : alpha > 1.0f ? 1.0f : alpha, std::memory_order_relaxed);
}

float alpha()
{
    float a = 0.0f;
    for (const auto &o : g_alpha) {
        const float v = o.load(std::memory_order_relaxed);
        if (v > a) a = v;
    }
    return a;
}

void draw(uint32_t pass)
{
    const float a = alpha();
    if (a <= 0.0f || (pass != 1 && pass != 2)) return;
    IDirect3DDevice9 *const dev = render_outputs::device();
    IDirect3DSurface9 *const front = render_outputs::front();
    D3DSURFACE_DESC fd = {};
    if (dev == nullptr || front == nullptr || FAILED(front->GetDesc(&fd))) {
        g_failures.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    IDirect3DStateBlock9 *state = nullptr;
    if (FAILED(dev->CreateStateBlock(D3DSBT_ALL, &state)) || state == nullptr) {
        g_failures.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    IDirect3DSurface9 *const engine_rt = game::g_CurRenderTarget::at(0);
    IDirect3DSurface9 *const engine_ds = game::g_DepthStencilCache::get();

    const float W = (float)fd.Width - 0.5f, H = (float)fd.Height - 0.5f;
    const D3DCOLOR c = D3DCOLOR_ARGB((int)(a * 255.0f + 0.5f), 0, 0, 0);
    const Vertex quad[4] = {
        {-0.5f, -0.5f, 0.0f, 1.0f, c},
        {W, -0.5f, 0.0f, 1.0f, c},
        {-0.5f, H, 0.0f, 1.0f, c},
        {W, H, 0.0f, 1.0f, c},
    };

    dev->SetRenderTarget(0, front);
    dev->SetDepthStencilSurface(nullptr);
    dev->BeginScene();
    dev->SetVertexShader(nullptr);
    dev->SetPixelShader(nullptr);
    dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE);
    dev->SetTexture(0, nullptr);
    dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
    dev->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    dev->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    dev->SetRenderState(D3DRS_ZENABLE, FALSE);
    dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    dev->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
    dev->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
    dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    dev->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    dev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0x7);  // the image's alpha stays
    dev->SetRenderState(D3DRS_FOGENABLE, FALSE);
    dev->SetRenderState(D3DRS_LIGHTING, FALSE);
    dev->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
    dev->SetRenderState(D3DRS_CLIPPLANEENABLE, 0);
    const HRESULT hr = dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(Vertex));
    dev->EndScene();

    if (engine_rt != nullptr) dev->SetRenderTarget(0, engine_rt);
    dev->SetDepthStencilSurface(engine_ds);
    state->Apply();
    state->Release();
    reversed_z::reassert();  // Apply restored device state past the vtable
    (SUCCEEDED(hr) ? g_draws : g_failures).fetch_add(1, std::memory_order_relaxed);
}

void report_window()
{
    const uint32_t draws = g_draws.exchange(0), failures = g_failures.exchange(0);
    if (draws != 0 || failures != 0) {
        MC2VR_LOG("fade: window draws=%u failures=%u alpha now %.2f", draws, failures, alpha());
    }
}

} // namespace mc2vr::view_fade
