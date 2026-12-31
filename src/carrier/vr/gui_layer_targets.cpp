// The widget layers' render targets — see gui_layer_targets.hpp.

#include "vr/gui_layer_targets.hpp"

#include <windows.h>
#include <d3d9.h>

#include <cmath>
#include <cstdio>
#include <cstring>

#include "game/dx9.hpp"
#include "game/lti.hpp"
#include "game/pg_primitive.hpp"
#include "game/render_cmd.hpp"
#include "game/render_shell.hpp"
#include "game/texture.hpp"
#include "log.hpp"
#include "vr/gui_layers.hpp"
#include "vr/hud.hpp"
#include "vr/render_outputs.hpp"
#include "vr/satellite_feed.hpp"

namespace mc2vr::gui_layer_targets {

namespace {

using gui_layers::kCount;
using gui_layers::Layer;
using gui_layers::LayerSpec;

constexpr uint32_t kMaxLayerRecords = 1024;

struct Target {
    game::TextureRegistryEntry *entry = nullptr;  // found/created once for texture-backed layers
    IDirect3DTexture9 *texture = nullptr;         // the entry's view.texture holds this reference (when registered)
    IDirect3DSurface9 *surface = nullptr;         // level 0 (own reference)
    IDirect3DSurface9 *depth = nullptr;           // D24S8 when spec.needs_stencil is true
    bool dirty = false;                           // shows something (or undefined contents): cleared before stale
    bool drawn_this_frame = false;
};
Target g_targets[kCount];  // [kNone] unused
bool g_targets_ready = false;

// Active viewport remap during draw() (render thread only).
ViewportMap g_active_map{};
bool g_have_active_map = false;

// This frame (render thread).
gui_layers::Published g_frame[kCount] = {};
bool g_frame_valid = false;  // some layer has a usable range
uint16_t g_records[kCount][kMaxLayerRecords];
uint32_t g_record_count[kCount] = {};

// Window counters.
uint64_t g_frames = 0, g_drawn[kCount] = {}, g_records_drawn[kCount] = {}, g_clears = 0, g_stale = 0,
         g_overflow = 0, g_failures = 0;

void register_entry(uint32_t l)
{
    const LayerSpec &sp = gui_layers::spec((Layer)l);
    if (sp.texture_name == nullptr || sp.texture_name[0] == '\0') return;  // overlay-only layer
    Target &t = g_targets[l];
    const char *const name = sp.texture_name;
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
    if (t.surface == nullptr) return;
    if (FAILED(dev->ColorFill(t.surface, nullptr, 0x00000000))) g_failures++;
    t.dirty = false;
    g_clears++;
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
    if (device == nullptr || g_targets_ready) return;
    HRESULT hr = D3D_OK;
    for (uint32_t l = 1; l < kCount && SUCCEEDED(hr); l++) {
        const LayerSpec &sp = gui_layers::spec((Layer)l);
        if (sp.width == 0 || sp.height == 0) continue;
        Target &t = g_targets[l];
        hr = device->CreateTexture(sp.width, sp.height, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT,
                                   &t.texture, nullptr);
        if (SUCCEEDED(hr)) hr = t.texture->GetSurfaceLevel(0, &t.surface);
        if (SUCCEEDED(hr) && sp.needs_stencil) {
            hr = device->CreateDepthStencilSurface(sp.width, sp.height, D3DFMT_D24S8, D3DMULTISAMPLE_NONE, 0, FALSE,
                                                   &t.depth, nullptr);
        }
        if (SUCCEEDED(hr)) {
            attach(t);
            t.dirty = true;  // undefined contents
            clear_target(t, device);
        } else {
            fatal("gui_layer_targets: create layer '%s' target %ux%u (stencil=%d) failed hr=%08lx", sp.name, sp.width,
                  sp.height, sp.needs_stencil ? 1 : 0, (unsigned long)hr);
        }
    }
    g_targets_ready = true;
    char summary[256] = "";
    int pos = 0;
    for (uint32_t l = 1; l < kCount && pos < (int)sizeof summary - 48; l++) {
        const LayerSpec &sp = gui_layers::spec((Layer)l);
        pos += std::snprintf(summary + pos, sizeof summary - (size_t)pos, "%s%s=%ux%u%s", l > 1 ? ", " : "", sp.name,
                             sp.width, sp.height, sp.needs_stencil ? "+D24S8" : "");
    }
    MC2VR_LOG("gui_layer_targets: created %u direct layer targets (%s)", (unsigned)(kCount - 1), summary);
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
        if (t.depth != nullptr) t.depth->Release();
        if (t.surface != nullptr) t.surface->Release();
        if (t.texture != nullptr) t.texture->Release();
        t.depth = nullptr;
        t.surface = nullptr;
        t.texture = nullptr;
        t.dirty = false;
        t.drawn_this_frame = false;
    }
    g_targets_ready = false;
    g_frame_valid = false;
    g_have_active_map = false;
}

bool is_depth_surface(IDirect3DSurface9 *surface)
{
    if (surface == nullptr) return false;
    for (uint32_t l = 1; l < kCount; l++) {
        if (g_targets[l].depth == surface) return true;
    }
    return false;
}

void begin_frame()
{
    gui_layers::Published published[kCount];
    gui_layers::published(published);
    g_frames++;
    g_frame_valid = false;
    const bool usable = g_targets_ready && hud::active();
    for (uint32_t l = 0; l < kCount; l++) {
        g_frame[l] = {};
        g_targets[l].drawn_this_frame = false;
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
    if (dev == nullptr || !g_targets_ready) return false;
    const bool sat_pda = satellite_feed::drew_to_pda();
    const bool any = g_frame_valid && collect();
    if (!any) {
        for (uint32_t l = 1; l < kCount; l++) {
            if (l == gui_layers::kPda && sat_pda && g_targets[l].surface != nullptr) {
                g_targets[l].dirty = true;
                g_targets[l].drawn_this_frame = true;
                continue;
            }
            if (g_targets[l].dirty) clear_target(g_targets[l], dev);
        }
        return false;
    }

    // The engine's targets, viewport, half-res gate, and screen constants,
    // restored afterwards (through the engine's wrappers so its bind caches
    // stay right).
    IDirect3DSurface9 *const engine_rt = game::g_CurRenderTarget::at(0);
    IDirect3DSurface9 *const engine_ds = game::g_DepthStencilCache::get();
    D3DVIEWPORT9 saved_vp = {};
    dev->GetViewport(&saved_vp);  // before the bind: SetRenderTarget resets it
    float saved_vs[4], saved_ps[4];
    std::memcpy(saved_vs, game::g_ScreenConstsVS::ptr(), sizeof saved_vs);
    std::memcpy(saved_ps, game::g_ScreenConstsPS::ptr(), sizeof saved_ps);
    const uint8_t saved_half_res = game::g_HalfResPassAllowed::get();
    game::g_HalfResPassAllowed::set(0);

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
        const LayerSpec &sp = gui_layers::spec((Layer)l);
        Target &t = g_targets[l];
        const bool preserve_color = (l == gui_layers::kPda && sat_pda);
        const uint32_t n = g_record_count[l];
        if (t.surface == nullptr || n == 0) {
            if (preserve_color && t.surface != nullptr) {
                t.dirty = true;
                t.drawn_this_frame = true;
                continue;
            }
            if (t.dirty) clear_target(t, dev);
            continue;
        }
        const gui_layers::Rect src = sp.crop_to_root
                                         ? g_frame[l].root
                                         : gui_layers::Rect{0.0f, 0.0f, (float)hud::kLayoutW, (float)hud::kLayoutH};
        const float rw = src.x2 - src.x1, rh = src.y2 - src.y1;
        if (!(rw >= 1.0f && rh >= 1.0f)) {
            g_failures++;  // degenerate root rect
            if (preserve_color) {
                t.dirty = true;
                t.drawn_this_frame = true;
                continue;
            }
            if (t.dirty) clear_target(t, dev);
            continue;
        }
        if (g_frame[l].has_stencil_widgets && !sp.needs_stencil) {
            static bool warned[kCount] = {};
            if (!warned[l]) {
                warned[l] = true;
                MC2VR_LOG("gui_layer_targets: layer '%s' drew Flash/Minimap widgets without needs_stencil=true "
                          "(stencil masks skipped)", sp.name);
            }
        }

        // Bind the layer's own target and depth-stencil directly; SetRenderTarget
        // resets the D3D viewport to full (0, 0, sp.width, sp.height), so Clear
        // clears the whole target including any letterbox borders. When the
        // overhead satellite feed already blitted into kPda this frame, skip
        // D3DCLEAR_TARGET so "Satellite overlay" composites directly on top.
        game::Dx9_SetRenderTarget(0, t.surface);
        game::Dx9_SetDepthStencilSurface(t.depth, 0);
        const DWORD clear_flags =
            (preserve_color ? 0 : D3DCLEAR_TARGET) |
            (t.depth != nullptr ? (D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL) : 0);
        if (clear_flags != 0 && FAILED(dev->Clear(0, nullptr, clear_flags, 0x00000000, 1.0f, 0))) {
            g_failures++;
        }

        // Aspect-preserved centered letterbox viewport inside (sp.width, sp.height).
        // Hardware viewport clipping trims anything overflowing src (e.g. long text).
        const float fit = std::fmin((float)sp.width / rw, (float)sp.height / rh);
        int32_t vp_w = (int32_t)std::lround(rw * fit);
        int32_t vp_h = (int32_t)std::lround(rh * fit);
        if (vp_w < 1) vp_w = 1;
        if (vp_h < 1) vp_h = 1;
        if (vp_w > (int32_t)sp.width) vp_w = (int32_t)sp.width;
        if (vp_h > (int32_t)sp.height) vp_h = (int32_t)sp.height;
        const int32_t vp_x = ((int32_t)sp.width - vp_w) / 2;
        const int32_t vp_y = ((int32_t)sp.height - vp_h) / 2;

        // Set D3D viewport to the letterbox rect, then write Pg2D's InvViewport
        // (scale + offset: pos.xy * InvViewport.xy + InvViewport.zw) so src maps
        // directly to [-1, 1] x [+1, -1] of this viewport.
        game::RenderCmd_SetScreenConstants((uint32_t)vp_x, (uint32_t)vp_y, (uint32_t)vp_w, (uint32_t)vp_h,
                                           saved_vp.MinZ, saved_vp.MaxZ, nullptr, nullptr);
        const float sx = 2.0f / rw;
        const float sy = -2.0f / rh;
        vs[0] = sx;
        vs[1] = sy;
        vs[2] = -1.0f - src.x1 * sx;
        vs[3] = +1.0f - src.y1 * sy;
        ps[0] = rw;
        ps[1] = rh;
        ps[2] = 1.0f / rw;
        ps[3] = 1.0f / rh;
        game::g_LastTechnique::set(nullptr);
        game::g_LastPass::set(nullptr);
        game::g_LastExecuteStream::set(nullptr);

        g_active_map = ViewportMap{src.x1, src.y1, rw, rh, vp_x, vp_y, vp_w, vp_h, t.depth != nullptr};
        g_have_active_map = true;
        for (uint32_t i = 0; i < n; i++) submit(g_records[l][i]);
        g_have_active_map = false;

        t.dirty = true;
        t.drawn_this_frame = true;
        g_drawn[l]++;
        g_records_drawn[l] += n;
    }

    g_have_active_map = false;
    game::g_HalfResPassAllowed::set(saved_half_res);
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
    game::g_LastExecuteStream::set(nullptr);
    return true;
}

const ViewportMap *active_viewport_map()
{
    return g_have_active_map ? &g_active_map : nullptr;
}

IDirect3DTexture9 *texture(Layer layer)
{
    return layer < kCount ? g_targets[layer].texture : nullptr;
}

IDirect3DSurface9 *surface(Layer layer)
{
    return layer < kCount ? g_targets[layer].surface : nullptr;
}

bool drawn(Layer layer)
{
    return layer < kCount && g_targets[layer].drawn_this_frame;
}

void report_window()
{
    char detail[512] = "";
    int pos = 0;
    for (uint32_t l = 1; l < kCount && pos < (int)sizeof detail - 64; l++) {
        pos += std::snprintf(detail + pos, sizeof detail - (size_t)pos, " | %s drawn=%llu records=%llu",
                             gui_layers::layer_name((Layer)l), (unsigned long long)g_drawn[l],
                             (unsigned long long)g_records_drawn[l]);
    }
    MC2VR_LOG("gui_layer_targets: frames=%llu%s | clears=%llu stale=%llu overflow=%llu failures=%llu",
              (unsigned long long)g_frames, detail, (unsigned long long)g_clears, (unsigned long long)g_stale,
              (unsigned long long)g_overflow, (unsigned long long)g_failures);
    g_frames = g_clears = g_stale = g_overflow = g_failures = 0;
    for (uint32_t l = 0; l < kCount; l++) g_drawn[l] = g_records_drawn[l] = 0;
}

} // namespace mc2vr::gui_layer_targets
