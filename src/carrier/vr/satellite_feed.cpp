// Offscreen overhead satellite camera render pass — see satellite_feed.hpp.

#include "vr/satellite_feed.hpp"

#include <windows.h>
#include <d3d9.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "game/dx9.hpp"
#include "game/pg_primitive.hpp"
#include "game/render_cmd.hpp"
#include "game/render_shell.hpp"
#include "hooks/device.hpp"
#include "hooks/shader_reimpl.hpp"
#include "log.hpp"
#include "shaders/SatelliteBlitFP.h"
#include "shaders/SatelliteBlitVP.h"
#include "vr/adaptation.hpp"
#include "vr/gui_layer_targets.hpp"
#include "vr/gui_layers.hpp"
#include "vr/render_outputs.hpp"
#include "vr/reversed_z.hpp"

namespace mc2vr::satellite_feed {

namespace {

struct BlitVertex {
    float x, y, z;
    float u, v;
};
constexpr DWORD kBlitFvf = D3DFVF_XYZ | D3DFVF_TEX1;

// ---- GPU resources (render thread) ----
IDirect3DTexture9 *g_hdr_tex = nullptr;
IDirect3DSurface9 *g_hdr_surf = nullptr;
IDirect3DSurface9 *g_depth_surf = nullptr;
bool g_targets_ready = false;

// Shaders survive Reset; recreated if the D3D9 device pointer ever changes.
IDirect3DDevice9 *g_shader_device = nullptr;
IDirect3DVertexShader9 *g_blit_vs = nullptr;
IDirect3DPixelShader9 *g_blit_ps = nullptr;

// ---- build -> publish -> render handoff ----
bool g_building = false;
uint32_t g_build_first = 0;
uint32_t g_build_end = 0;

SRWLOCK g_lock = SRWLOCK_INIT;
uint32_t g_pub_first = 0;
uint32_t g_pub_end = 0;
const void *g_pub_base = nullptr;

// ---- current frame (render thread) ----
uint32_t g_frame_first = 0;
uint32_t g_frame_end = 0;
bool g_frame_valid = false;
bool g_submitting = false;
bool g_drew_to_pda = false;

uint16_t g_records[game::kPrimitivesPerBuffer];
uint32_t g_record_count = 0;

// ---- 10 s window diagnostics ----
uint64_t g_frames = 0;
uint64_t g_drawn = 0;
uint64_t g_records_drawn = 0;
uint64_t g_failures = 0;

void ensure_shaders(IDirect3DDevice9 *dev)
{
    if (g_shader_device != dev) {
        if (g_blit_vs != nullptr) {
            g_blit_vs->Release();
            g_blit_vs = nullptr;
        }
        if (g_blit_ps != nullptr) {
            g_blit_ps->Release();
            g_blit_ps = nullptr;
        }
        g_shader_device = dev;
    }
    if (g_blit_vs == nullptr) {
        g_blit_vs = device::create_vs_direct(reinterpret_cast<const DWORD *>(mc2vr::shaders::SatelliteBlitVP));
        if (g_blit_vs == nullptr) fatal("satellite_feed: device refused SatelliteBlitVP");
    }
    if (g_blit_ps == nullptr) {
        g_blit_ps = device::create_ps_direct(reinterpret_cast<const DWORD *>(mc2vr::shaders::SatelliteBlitFP));
        if (g_blit_ps == nullptr) fatal("satellite_feed: device refused SatelliteBlitFP");
    }
}

// True if a record's command stream binds an offscreen render target other
// than the engine's main scene surface (e.g. PgClouds_EmitCloudGen targeting
// its 512x512 cloud noise RT). Those records must not draw into our satellite
// HDR target.
bool targets_foreign_rt(const uint32_t *stream, IDirect3DSurface9 *main_rt0)
{
    if (stream == nullptr) return false;
    using game::RenderCmdOp;
    for (const uint32_t *c = stream;;) {
        const uint32_t op_u = c[0];
        if (op_u >= game::kRenderCmdOpCount) return false;
        const auto op = static_cast<RenderCmdOp>(op_u);
        if (op == RenderCmdOp::End) return false;
        if (op == RenderCmdOp::SetRenderTargetAndDepth) {
            const auto &cmd = *reinterpret_cast<const game::rcmd::SetRenderTargetAndDepth *>(c);
            if (cmd.color0 != nullptr && cmd.color0 != main_rt0) return true;
        } else if (op == RenderCmdOp::SetRenderTarget) {
            const auto &cmd = *reinterpret_cast<const game::rcmd::SetRenderTarget *>(c);
            if (cmd.index == 0 && cmd.surface != nullptr && cmd.surface != main_rt0) return true;
        }
        c += game::kRenderCmdSize[op_u];
    }
}

// Collects satellite records in the published list's sorted order.
uint32_t collect_records()
{
    uint32_t n = 0;
    for (uint16_t idx = game::g_PrimitiveHead::get(); idx != game::kPrimListEnd;
         idx = game::g_PrimitiveSortKeys::at(idx).next) {
        if (idx >= g_frame_first && idx < g_frame_end) {
            if (n < game::kPrimitivesPerBuffer) {
                g_records[n++] = idx;
            }
        }
    }
    return n;
}

bool blit_to_pda(IDirect3DDevice9 *dev, IDirect3DSurface9 *pda_surf)
{
    D3DSURFACE_DESC dd = {};
    if (FAILED(pda_surf->GetDesc(&dd)) || dd.Width == 0 || dd.Height == 0) {
        g_failures++;
        return false;
    }

    ensure_shaders(dev);

    IDirect3DStateBlock9 *state = nullptr;
    if (FAILED(dev->CreateStateBlock(D3DSBT_ALL, &state)) || state == nullptr) {
        g_failures++;
        return false;
    }

    // Bind kPda through the engine wrappers so engine bind caches and
    // hooks/linear_scene stay synchronized (g_scene -> false on kPda).
    game::Dx9_SetRenderTarget(0, pda_surf);
    game::Dx9_SetRenderTarget(1, nullptr);
    game::Dx9_SetDepthStencilSurface(nullptr, 0);

    const D3DVIEWPORT9 vp = {0, 0, dd.Width, dd.Height, 0.0f, 1.0f};
    dev->SetViewport(&vp);

    // D3D9 half-texel alignment in clip space for exact 1:1 fullscreen mapping.
    const float dx = 1.0f / (float)dd.Width;
    const float dy = 1.0f / (float)dd.Height;
    const BlitVertex quad[4] = {
        {-1.0f - dx,  1.0f + dy, 0.0f, 0.0f, 0.0f},
        { 1.0f - dx,  1.0f + dy, 0.0f, 1.0f, 0.0f},
        {-1.0f - dx, -1.0f + dy, 0.0f, 0.0f, 1.0f},
        { 1.0f - dx, -1.0f + dy, 0.0f, 1.0f, 1.0f},
    };

    const bool is_linear = hooks::shader_reimpl::linear_pipeline();
    const float adapted = std::clamp(adaptation::adapted_luminance(0.25f), 0.08f, 1.5f);
    const float exposure = is_linear
                               ? (0.14f / std::max(std::pow(adapted, 2.2f), 0.005f))
                               : (0.45f / std::max(adapted, 0.05f));
    const float sat_params[4] = {exposure, 0.25f, 1.08f, is_linear ? 1.0f : 0.0f};

    dev->SetVertexShader(g_blit_vs);
    device::set_ps_direct(g_blit_ps);
    dev->SetPixelShaderConstantF(0, sat_params, 1);
    dev->SetFVF(kBlitFvf);
    dev->SetTexture(0, g_hdr_tex);
    for (DWORD stage = 1; stage < 4; stage++) dev->SetTexture(stage, nullptr);
    dev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
    dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
    dev->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    dev->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    dev->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    dev->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, FALSE);
    dev->SetRenderState(D3DRS_ZENABLE, FALSE);
    dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    dev->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
    dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    dev->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    dev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0xf);
    dev->SetRenderState(D3DRS_FOGENABLE, FALSE);
    dev->SetRenderState(D3DRS_LIGHTING, FALSE);
    dev->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
    dev->SetRenderState(D3DRS_CLIPPLANEENABLE, 0);
    dev->SetRenderState(D3DRS_FILLMODE, D3DFILL_SOLID);

    const HRESULT hr = dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(BlitVertex));
    state->Apply();
    state->Release();
    if (FAILED(hr)) {
        g_failures++;
        return false;
    }
    return true;
}

}  // namespace

void ensure(IDirect3DDevice9 *device)
{
    if (device == nullptr || g_targets_ready) return;
    HRESULT hr = device->CreateTexture(kWidth, kHeight, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A16B16G16R16F,
                                       D3DPOOL_DEFAULT, &g_hdr_tex, nullptr);
    if (SUCCEEDED(hr)) hr = g_hdr_tex->GetSurfaceLevel(0, &g_hdr_surf);
    if (SUCCEEDED(hr)) {
        // D24S8 is promoted by DXVK's d3d9.useD32forD24 to VK_FORMAT_D32_SFLOAT_S8_UINT
        // and treated as reversed-Z by vr/reversed_z (matching ViewContext_BuildCameraConstants).
        hr = device->CreateDepthStencilSurface(kWidth, kHeight, D3DFMT_D24S8, D3DMULTISAMPLE_NONE, 0, FALSE,
                                               &g_depth_surf, nullptr);
    }
    if (FAILED(hr) || g_hdr_tex == nullptr || g_hdr_surf == nullptr || g_depth_surf == nullptr) {
        fatal("satellite_feed: create %ux%u HDR/D24S8 targets failed hr=%08lx", kWidth, kHeight, (unsigned long)hr);
    }
    g_targets_ready = true;
    MC2VR_LOG("satellite_feed: created %ux%u A16B16G16R16F + D24S8 (reversed-Z) targets", kWidth, kHeight);
}

void on_reset_before()
{
    if (g_depth_surf != nullptr) g_depth_surf->Release();
    if (g_hdr_surf != nullptr) g_hdr_surf->Release();
    if (g_hdr_tex != nullptr) g_hdr_tex->Release();
    g_depth_surf = nullptr;
    g_hdr_surf = nullptr;
    g_hdr_tex = nullptr;
    g_targets_ready = false;
    g_frame_valid = false;
    g_submitting = false;
    g_drew_to_pda = false;
}

bool is_hdr_surface(IDirect3DSurface9 *surface)
{
    return surface != nullptr && surface == g_hdr_surf;
}

void set_building(bool active)
{
    g_building = active;
}

bool is_building()
{
    return g_building;
}

void on_built(uint32_t first, uint32_t end)
{
    if (end > first) {
        g_build_first = first;
        g_build_end = end;
    } else {
        g_build_first = 0;
        g_build_end = 0;
    }
}

void on_publish()
{
    AcquireSRWLockExclusive(&g_lock);
    g_pub_first = g_build_first;
    g_pub_end = g_build_end;
    g_pub_base = game::g_PrimitiveBase::get();
    ReleaseSRWLockExclusive(&g_lock);
    g_build_first = 0;
    g_build_end = 0;
}

void begin_frame()
{
    AcquireSRWLockShared(&g_lock);
    const uint32_t first = g_pub_first;
    const uint32_t end = g_pub_end;
    const void *const base = g_pub_base;
    ReleaseSRWLockShared(&g_lock);

    g_frames++;
    g_drew_to_pda = false;
    g_submitting = false;
    g_record_count = 0;

    if (base == game::g_PrimitiveBase::get() && first < end) {
        g_frame_first = first;
        g_frame_end = end;
        g_frame_valid = true;
    } else {
        g_frame_first = 0;
        g_frame_end = 0;
        g_frame_valid = false;
    }
}

bool has_records()
{
    return g_frame_valid;
}

bool is_satellite_record(uint32_t index)
{
    return g_frame_valid && index >= g_frame_first && index < g_frame_end;
}

bool is_submitting()
{
    return g_submitting;
}

bool drew_to_pda()
{
    return g_drew_to_pda;
}

bool draw(void (*submit)(uint32_t index))
{
    if (!g_frame_valid || submit == nullptr) return false;
    IDirect3DDevice9 *const dev = render_outputs::device();
    if (dev == nullptr) return false;
    if (!g_targets_ready) ensure(dev);
    if (!g_targets_ready) return false;

    IDirect3DSurface9 *const pda_surf = gui_layer_targets::surface(gui_layers::kPda);
    if (pda_surf == nullptr) return false;

    g_record_count = collect_records();
    if (g_record_count == 0) return false;

    // Save engine D3D9 targets, viewport, screen constants, half-res gate, and cull mode.
    IDirect3DSurface9 *const engine_rt = game::g_CurRenderTarget::at(0);
    IDirect3DSurface9 *const engine_ds = game::g_DepthStencilCache::get();
    D3DVIEWPORT9 saved_vp = {};
    dev->GetViewport(&saved_vp);
    float saved_vs[4], saved_ps[4];
    std::memcpy(saved_vs, game::g_ScreenConstsVS::ptr(), sizeof saved_vs);
    std::memcpy(saved_ps, game::g_ScreenConstsPS::ptr(), sizeof saved_ps);
    const uint8_t saved_half_res = game::g_HalfResPassAllowed::get();
    const uint32_t saved_cull = game::g_PassCullMode::get();
    game::g_HalfResPassAllowed::set(0);

    // Bind our 640x360 HDR RT + reversed-Z D24S8 depth surface through engine wrappers
    // so hooks/linear_scene, vr/reversed_z, and vr/view_rewrite all stay in sync.
    game::Dx9_SetRenderTarget(0, g_hdr_surf);
    game::Dx9_SetRenderTarget(1, nullptr);
    game::Dx9_SetDepthStencilSurface(g_depth_surf, 0);
    game::RenderCmd_SetScreenConstants(0, 0, kWidth, kHeight, 0.0f, 1.0f, nullptr, nullptr);

    // Logical clear Z = 1.0f: hooks/depth_state.cpp flips it to physical 0.0f
    // on our reversed-Z depth surface (matching ViewContext_BuildCameraConstants).
    if (FAILED(dev->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL,
                          D3DCOLOR_XRGB(0, 0, 0), 1.0f, 0))) {
        g_failures++;
    }

    IDirect3DSurface9 *const main_rt0 = game::render_shell()->rt0Surface;
    game::PgPrimitive *const base = game::g_PrimitiveBase::get();
    uint32_t submitted = 0;

    g_submitting = true;
    for (uint32_t i = 0; i < g_record_count; i++) {
        const uint16_t idx = g_records[i];
        const game::PgPrimitive *const rec = base + idx;
        // Skip records targeting auxiliary offscreen RTs (e.g. cloud noise gen).
        if (targets_foreign_rt(rec->cmdStream, main_rt0)) continue;
        // Skip drawing records outside the scene passes (shadow 0, depth prepass
        // 1/2/3/7, occlusion box 4, stretch blit 9). State-only records
        // (techniqueIdx >= 0x100) still run with filtered render commands.
        if (rec->techniqueIdx < 0x100 && rec->viewType != 5 && rec->viewType != 6 && rec->viewType != 8) {
            continue;
        }
        submit(idx);
        submitted++;
    }
    g_submitting = false;

    if (game::g_CurStencilMode::get() != 0) {
        game::Dx9_SetRenderState(D3DRS_STENCILENABLE, 0);
        game::Dx9_SetRenderState(D3DRS_STENCILWRITEMASK, 0xff);
        game::g_CurStencilMode::set(0);
    }

    if (submitted > 0 && blit_to_pda(dev, pda_surf)) {
        g_drew_to_pda = true;
        g_drawn++;
        g_records_drawn += submitted;
    }

    // Restore engine D3D9 targets, viewport, screen constants, and caches cleanly.
    game::g_HalfResPassAllowed::set(saved_half_res);
    game::g_PassCullMode::set(saved_cull);
    game::Dx9_SetRenderTarget(0, engine_rt != nullptr ? engine_rt : render_outputs::front());
    game::Dx9_SetRenderTarget(1, nullptr);
    game::Dx9_SetDepthStencilSurface(engine_ds, 0);
    reversed_z::reassert();  // StateBlock::Apply restored device depth state past the vtable
    game::RenderCmd_SetScreenConstants(saved_vp.X, saved_vp.Y, saved_vp.Width, saved_vp.Height, saved_vp.MinZ,
                                       saved_vp.MaxZ, nullptr, nullptr);
    std::memcpy(const_cast<uint8_t *>(game::g_ScreenConstsVS::ptr()), saved_vs, sizeof saved_vs);
    std::memcpy(const_cast<uint8_t *>(game::g_ScreenConstsPS::ptr()), saved_ps, sizeof saved_ps);
    game::g_LastTechnique::set(nullptr);
    game::g_LastPass::set(nullptr);
    game::g_LastVertexShader::set(nullptr);
    game::g_LastGeometry::set(nullptr);
    game::g_LastExecuteStream::set(nullptr);
    return true;
}

void report_window()
{
    MC2VR_LOG("satellite_feed: frames=%llu drawn=%llu records=%llu failures=%llu", (unsigned long long)g_frames,
              (unsigned long long)g_drawn, (unsigned long long)g_records_drawn, (unsigned long long)g_failures);
    g_frames = g_drawn = g_records_drawn = g_failures = 0;
}

}  // namespace mc2vr::satellite_feed
