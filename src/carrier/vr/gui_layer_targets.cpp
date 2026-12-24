// The widget layers' render targets — see gui_layer_targets.hpp.

#include "vr/gui_layer_targets.hpp"

#include <windows.h>
#include <d3d9.h>

#include <cmath>
#include <cstring>

#include "game/dx9.hpp"
#include "game/lti.hpp"
#include "game/pg_primitive.hpp"
#include "game/render_cmd.hpp"
#include "game/render_shell.hpp"
#include "game/texture.hpp"
#include "hooks/device.hpp"
#include "log.hpp"
#include "vr/gui_layers.hpp"
#include "vr/hud.hpp"
#include "vr/render_outputs.hpp"

namespace mc2vr::gui_layer_targets {

namespace {

using gui_layers::kCount;
using gui_layers::kTargetH;
using gui_layers::kTargetW;

// The scratch target: the HUD layout at up to this scale (the root rect is
// drawn at min(target fit, this) and copied 1:1 when the fit is reachable).
constexpr uint32_t kScratchScale = 2;
constexpr uint32_t kScratchW = hud::kLayoutW * kScratchScale, kScratchH = hud::kLayoutH * kScratchScale;
constexpr uint32_t kMaxLayerRecords = 512;

struct Target {
    game::TextureRegistryEntry *entry = nullptr;  // found/created once, kept for the process
    IDirect3DTexture9 *texture = nullptr;  // the entry's view.texture holds this reference
    IDirect3DSurface9 *surface = nullptr;  // level 0 (own reference)
    bool dirty = false;  // shows something (or undefined contents): cleared before it may go stale
};
Target g_targets[kCount];  // [kNone] unused
IDirect3DTexture9 *g_scratch_tex = nullptr;
IDirect3DSurface9 *g_scratch = nullptr;  // level 0
IDirect3DSurface9 *g_scratch_depth = nullptr;  // D24S8: a widget's stencil mask

// This frame (render thread).
gui_layers::Published g_frame[kCount] = {};
bool g_frame_valid = false;  // some layer has a usable range
uint16_t g_records[kCount][kMaxLayerRecords];
uint32_t g_record_count[kCount] = {};

// Window counters.
uint64_t g_frames = 0, g_drawn[kCount] = {}, g_records_drawn[kCount] = {}, g_clears = 0, g_stale = 0,
         g_overflow = 0, g_failures = 0;

const char *layer_label(uint32_t l)
{
    return gui_layers::layer_name((gui_layers::Layer)l);
}

// The engine's registration of a runtime-made texture (PgLtiRendererPc_SetupRenderTargets'
// ColorBufferCopy / DepthBufferCopy / ColorBuffer, the water and bloom targets), at the same
// point: after the setup's DynamicTextureTable_Init, which (re)initializes the table's lock
// and empties the table. Before the first setup that lock is uninitialized (entering it
// hangs: the white-screen boot of 2026-12-24), and a later setup drops earlier entries, so
// the table entry is added on every setup; the registry entry and the shell's reference
// (the entry is never unloaded) are taken once.
void register_entry(uint32_t l)
{
    Target &t = g_targets[l];
    const char *const name = gui_layers::texture_name((gui_layers::Layer)l);
    void *const registry = game::g_TextureRegistry::get();
    const uint32_t hash = game::Lti_LazyNameHash(name);
    const uint64_t key = game::texture_key(hash);
    if (t.entry == nullptr) {
        game::TextureRegistryEntry *const entry = game::ResourceRegistry_FindOrCreateResident(registry, &key);
        if (entry == nullptr) {
            fatal("gui_layer_targets: registering texture '%s' (%08x) failed", name, hash);
        }
        EnterCriticalSection(game::texture_registry_lock());
        game::TextureRegistryEntry *const ref = game::TextureRegistry_FindOrCreateAddRef(
            registry, &key, game::kTextureRefClassShell);
        LeaveCriticalSection(game::texture_registry_lock());
        if (ref != entry || (entry->kind != 2 && entry->kind != 4)) {
            fatal("gui_layer_targets: texture '%s' entry %p/%p in state %u, not bindable", name, (void *)entry,
                  (void *)ref, (unsigned)entry->kind);
        }
        t.entry = entry;
    }
    t.entry->dynamic = 1;
    t.entry->dynamicIndex = (uint16_t)game::DynamicTextureTable_Add(t.entry);
    t.entry->view.samplerFlags |= game::kTexFlagClampU | game::kTexFlagClampV;
    MC2VR_LOG("gui_layer_targets: registered '%s' (hash %08x) entry %p state %u dyn index %u", name, hash,
              (void *)t.entry, (unsigned)t.entry->kind, (unsigned)t.entry->dynamicIndex);
}

// The texture into the entry's view, as the SetupRenderTargets tail writes its targets
// (no entry before the first setup: on_setup_done attaches then).
void attach(Target &t)
{
    if (t.entry == nullptr || t.texture == nullptr) return;
    game::TextureView &v = t.entry->view;
    v.texture = t.texture;
    v.width = v.height = v.depth = 0xffff;
    v.type = game::kTexTypeRenderTarget;
}

void clear_target(Target &t, IDirect3DDevice9 *dev)
{
    if (FAILED(dev->ColorFill(t.surface, nullptr, 0x00000000))) g_failures++;
    t.dirty = false;
    g_clears++;
}

RECT scaled_rect(const gui_layers::Rect &r, float sx, float sy, LONG w, LONG h)
{
    RECT out;
    out.left = (LONG)std::floor(r.x1 * sx);
    out.top = (LONG)std::floor(r.y1 * sy);
    out.right = (LONG)std::ceil(r.x2 * sx);
    out.bottom = (LONG)std::ceil(r.y2 * sy);
    if (out.left < 0) out.left = 0;
    if (out.top < 0) out.top = 0;
    if (out.right > w) out.right = w;
    if (out.bottom > h) out.bottom = h;
    return out;
}

// Collects each layer's records in the sorted list's order (painter's order).
bool collect()
{
    bool any = false;
    for (uint32_t l = 1; l < kCount; l++) g_record_count[l] = 0;
    for (uint16_t idx = game::g_PrimitiveHead::get(); idx != game::kPrimListEnd;
         idx = game::g_PrimitiveSortKeys::at(idx).next) {
        for (uint32_t l = 1; l < kCount; l++) {
            if (idx >= g_frame[l].first && idx < g_frame[l].end) {
                if (g_record_count[l] < kMaxLayerRecords) {
                    g_records[l][g_record_count[l]++] = idx;
                    any = true;
                } else {
                    g_overflow++;
                }
                break;
            }
        }
    }
    return any;
}

} // namespace

void ensure(IDirect3DDevice9 *device)
{
    if (device == nullptr) return;
    if (g_scratch != nullptr) return;
    HRESULT hr = device->CreateTexture(kScratchW, kScratchH, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8,
                                       D3DPOOL_DEFAULT, &g_scratch_tex, nullptr);
    if (SUCCEEDED(hr)) hr = g_scratch_tex->GetSurfaceLevel(0, &g_scratch);
    if (SUCCEEDED(hr)) {
        hr = device->CreateDepthStencilSurface(kScratchW, kScratchH, D3DFMT_D24S8, D3DMULTISAMPLE_NONE, 0, FALSE,
                                               &g_scratch_depth, nullptr);
    }
    for (uint32_t l = 1; l < kCount && SUCCEEDED(hr); l++) {
        Target &t = g_targets[l];
        hr = device->CreateTexture(kTargetW, kTargetH, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT,
                                   &t.texture, nullptr);
        if (SUCCEEDED(hr)) hr = t.texture->GetSurfaceLevel(0, &t.surface);
        if (SUCCEEDED(hr)) {
            attach(t);
            t.dirty = true;  // undefined contents
            clear_target(t, device);
        }
    }
    if (FAILED(hr)) {
        fatal("gui_layer_targets: create layer targets (%ux%u, scratch %ux%u) failed hr=%08lx", kTargetW, kTargetH,
              kScratchW, kScratchH, (unsigned long)hr);
    }
    MC2VR_LOG("gui_layer_targets: created %u layer targets %ux%u (scratch %ux%u)", (unsigned)(kCount - 1), kTargetW,
              kTargetH, kScratchW, kScratchH);
}

void on_setup_done(IDirect3DDevice9 *device)
{
    if (game::g_TextureRegistry::get() == nullptr) {
        fatal("gui_layer_targets: no texture registry at render-target setup");
    }
    for (uint32_t l = 1; l < kCount; l++) register_entry(l);
    ensure(device);
    for (uint32_t l = 1; l < kCount; l++) attach(g_targets[l]);
}

void on_reset_before()
{
    for (uint32_t l = 1; l < kCount; l++) {
        Target &t = g_targets[l];
        if (t.entry != nullptr) t.entry->view.texture = nullptr;  // as LtiRenderer_ReleaseRenderTargets
        if (t.surface != nullptr) t.surface->Release();
        if (t.texture != nullptr) t.texture->Release();
        t.surface = nullptr;
        t.texture = nullptr;
        t.dirty = false;
    }
    if (g_scratch != nullptr) g_scratch->Release();
    if (g_scratch_tex != nullptr) g_scratch_tex->Release();
    if (g_scratch_depth != nullptr) g_scratch_depth->Release();
    g_scratch = g_scratch_depth = nullptr;
    g_scratch_tex = nullptr;
    g_frame_valid = false;
}

IDirect3DSurface9 *depth_surface()
{
    return g_scratch_depth;
}

void begin_frame()
{
    gui_layers::Published published[kCount];
    gui_layers::published(published);
    g_frames++;
    g_frame_valid = false;
    const bool usable = g_scratch != nullptr && hud::active();
    for (uint32_t l = 0; l < kCount; l++) {
        g_frame[l] = {};
        if (l == gui_layers::kNone || published[l].first >= published[l].end) continue;
        // The layer's records are part of the HUD's (its emission runs inside the
        // HUD steps): a range outside the HUD's belongs to another list.
        if (!usable || !hud::is_hud_record(published[l].first) || !hud::is_hud_record(published[l].end - 1)) {
            if (usable) g_stale++;
            continue;
        }
        g_frame[l] = published[l];
        g_frame_valid = true;
    }
}

bool is_layer_record(uint32_t index)
{
    if (!g_frame_valid) return false;
    for (uint32_t l = 1; l < kCount; l++) {
        if (index >= g_frame[l].first && index < g_frame[l].end) return true;
    }
    return false;
}

bool draw(void (*enter_view_type)(), void (*submit)(uint32_t index))
{
    IDirect3DDevice9 *const dev = render_outputs::device();
    if (dev == nullptr || g_scratch == nullptr) return false;
    const bool any = g_frame_valid && collect();
    if (!any) {
        for (uint32_t l = 1; l < kCount; l++) {
            if (g_targets[l].dirty) clear_target(g_targets[l], dev);
        }
        return false;
    }

    // The engine's targets, viewport and screen constants, restored afterwards
    // (through the engine's wrappers, so its bind caches stay right).
    IDirect3DSurface9 *const engine_rt = game::g_CurRenderTarget::at(0);
    IDirect3DSurface9 *const engine_ds = game::g_DepthStencilCache::get();
    D3DVIEWPORT9 saved_vp = {};
    dev->GetViewport(&saved_vp);  // before the bind: SetRenderTarget resets it
    float saved_vs[4], saved_ps[4];
    std::memcpy(saved_vs, game::g_ScreenConstsVS::ptr(), sizeof saved_vs);
    std::memcpy(saved_ps, game::g_ScreenConstsPS::ptr(), sizeof saved_ps);

    game::Dx9_SetRenderTarget(0, g_scratch);
    game::Dx9_SetDepthStencilSurface(g_scratch_depth, 0);
    // Coverage into a transparent target: alpha accumulates as a + dst*(1-a),
    // so the result composites premultiplied (as the HUD target, vr/hud.cpp).
    dev->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, TRUE);
    dev->SetRenderState(D3DRS_SRCBLENDALPHA, D3DBLEND_ONE);
    dev->SetRenderState(D3DRS_DESTBLENDALPHA, D3DBLEND_INVSRCALPHA);
    dev->SetRenderState(D3DRS_BLENDOPALPHA, D3DBLENDOP_ADD);
    enter_view_type();

    float *const vs = const_cast<float *>(reinterpret_cast<const float *>(game::g_ScreenConstsVS::ptr()));
    float *const ps = const_cast<float *>(reinterpret_cast<const float *>(game::g_ScreenConstsPS::ptr()));
    for (uint32_t l = 1; l < kCount; l++) {
        Target &t = g_targets[l];
        const uint32_t n = g_record_count[l];
        const gui_layers::Rect &root = g_frame[l].root;
        const float rw = root.x2 - root.x1, rh = root.y2 - root.y1;
        if (n == 0 || !(rw >= 1.0f && rh >= 1.0f)) {
            if (n != 0) g_failures++;  // a degenerate root rect
            if (t.dirty) clear_target(t, dev);
            continue;
        }
        // The layout at scale s from the viewport origin; the root's rect of it
        // is then copied into the target.
        float s = std::fmin((float)kTargetW / rw, (float)kTargetH / rh);
        if (s > (float)kScratchScale) s = (float)kScratchScale;
        UINT vp_w = (UINT)std::lround(hud::kLayoutW * s), vp_h = (UINT)std::lround(hud::kLayoutH * s);
        if (vp_w > kScratchW) vp_w = kScratchW;
        if (vp_h > kScratchH) vp_h = kScratchH;
        // Op 8 for the scaled viewport, then the pixel-to-clip constants back to
        // the layout's size (VS {2/W, -2/H, ., 1}, PS {W, 1/W, H, 1/H}): layout
        // pixels land at s x. The records carry no op 8 of their own; the
        // constants reach the shaders on the next technique/pass change.
        game::RenderCmd_SetScreenConstants(0, 0, vp_w, vp_h, saved_vp.MinZ, saved_vp.MaxZ, nullptr, nullptr);
        constexpr float kW = (float)hud::kLayoutW, kH = (float)hud::kLayoutH;
        vs[0] = 2.0f / kW;
        vs[1] = -2.0f / kH;
        ps[0] = kW;
        ps[1] = 1.0f / kW;
        ps[2] = kH;
        ps[3] = 1.0f / kH;
        game::g_LastTechnique::set(nullptr);
        game::g_LastPass::set(nullptr);

        const RECT src = scaled_rect(root, (float)vp_w / kW, (float)vp_h / kH, (LONG)vp_w, (LONG)vp_h);
        if (src.right <= src.left || src.bottom <= src.top) {
            g_failures++;  // the root lies outside the layout
            if (t.dirty) clear_target(t, dev);
            continue;
        }
        const D3DRECT clear_rect = {src.left, src.top, src.right, src.bottom};
        dev->Clear(1, &clear_rect, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL, 0x00000000, 1.0f, 0);
        for (uint32_t i = 0; i < n; i++) submit(g_records[l][i]);

        // The root's rect into the target: aspect kept, centered (letterbox).
        const float sw = (float)(src.right - src.left), sh = (float)(src.bottom - src.top);
        const float f = std::fmin((float)kTargetW / sw, (float)kTargetH / sh);
        const LONG dw = (LONG)std::lround(sw * f), dh = (LONG)std::lround(sh * f);
        RECT dst;
        dst.left = ((LONG)kTargetW - dw) / 2;
        dst.top = ((LONG)kTargetH - dh) / 2;
        dst.right = dst.left + dw;
        dst.bottom = dst.top + dh;
        if (FAILED(dev->ColorFill(t.surface, nullptr, 0x00000000))) g_failures++;
        const bool exact = dw == (LONG)sw && dh == (LONG)sh;
        if (device::stretch_surfaces(g_scratch, &src, t.surface, &dst, exact ? D3DTEXF_POINT : D3DTEXF_LINEAR)) {
            g_drawn[l]++;
            g_records_drawn[l] += n;
        } else {
            g_failures++;
        }
        t.dirty = true;
    }

    dev->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
    dev->SetRenderState(D3DRS_SRCBLENDALPHA, D3DBLEND_ONE);
    dev->SetRenderState(D3DRS_DESTBLENDALPHA, D3DBLEND_ZERO);
    game::Dx9_SetRenderTarget(0, engine_rt != nullptr ? engine_rt : render_outputs::front());
    game::Dx9_SetDepthStencilSurface(engine_ds, 0);
    game::RenderCmd_SetScreenConstants(saved_vp.X, saved_vp.Y, saved_vp.Width, saved_vp.Height, saved_vp.MinZ,
                                       saved_vp.MaxZ, nullptr, nullptr);
    std::memcpy(vs, saved_vs, sizeof saved_vs);
    std::memcpy(ps, saved_ps, sizeof saved_ps);
    game::g_LastTechnique::set(nullptr);
    game::g_LastPass::set(nullptr);
    return true;
}

void report_window()
{
    MC2VR_LOG("gui_layer_targets: frames=%llu | %s drawn=%llu records=%llu | %s drawn=%llu records=%llu | "
              "clears=%llu stale=%llu overflow=%llu failures=%llu",
              (unsigned long long)g_frames, layer_label(1), (unsigned long long)g_drawn[1],
              (unsigned long long)g_records_drawn[1], layer_label(2), (unsigned long long)g_drawn[2],
              (unsigned long long)g_records_drawn[2], (unsigned long long)g_clears, (unsigned long long)g_stale,
              (unsigned long long)g_overflow, (unsigned long long)g_failures);
    g_frames = g_clears = g_stale = g_overflow = g_failures = 0;
    for (uint32_t l = 0; l < kCount; l++) g_drawn[l] = g_records_drawn[l] = 0;
}

} // namespace mc2vr::gui_layer_targets
