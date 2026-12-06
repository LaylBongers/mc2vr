// HDR eye-adaptation continuity. See adaptation.hpp.

#include "vr/adaptation.hpp"

#include <windows.h>
#include <d3d9.h>

#include <cstdint>
#include <cstring>
#include <cstdio>

#include "game/addresses.h"
#include "game/bloom.hpp"
#include "game/render_cmd.hpp"
#include "hooks/frame_tick.hpp"
#include "log.hpp"
#include "vr/render_outputs.hpp"

namespace mc2vr::adaptation {

namespace {

constexpr int SLOTS = 3; // adaptive, prev adaptive, g_pAdaptiveDest

struct Slot {
    IDirect3DSurface9 **holder = nullptr;  // where the engine keeps the surface pointer
    IDirect3DSurface9 *sysmem = nullptr; // SYSTEMMEM copy (survives Reset)
    UINT w = 0, h = 0;
    D3DFORMAT fmt = D3DFMT_UNKNOWN;
    bool pending = false;
};
Slot g_slots[SLOTS];
const char *const kNames[SLOTS] = {"adaptive", "prevAdaptive", "adaptiveDest"};

uint64_t g_saves = 0, g_restores = 0;
// A device Reset completed since the save: the engine's restore path has
// re-created the surfaces (synchronously, inside the same CheckDevice call).
// Keyed on the Reset, not on pointer change — the allocator reuses addresses.
bool g_reset_done = false;

// Frames (pass-1 starts) left in the post-reset hold. The first frame after
// the reset measures ~zero scene luminance (freshly re-created chain) with a
// reset-sized timestep, so its adaptation step drags the restored value to ~0
// (live 2026-11-08: 0.257 -> 0.000, then a slow climb = the bright flash).
// Re-applying the saved values for the first frames removes the persistence
// of that step; at most the hitch frame itself is bright.
constexpr uint32_t HOLD_FRAMES = 3;
uint32_t g_hold_frames = 0;

// IEEE half -> float (normals/zero only; enough for a luminance readout).
float half_to_float(uint16_t h)
{
    const uint32_t sign = (uint32_t)(h & 0x8000u) << 16;
    const uint32_t exp = (h >> 10) & 0x1fu;
    const uint32_t frac = h & 0x3ffu;
    uint32_t bits = sign;
    if (exp != 0 && exp != 31) {
        bits |= ((exp - 15 + 127) << 23) | (frac << 13);
    } else if (exp == 31) {
        bits |= 0x7f800000u | (frac << 13);
    }
    float f;
    memcpy(&f, &bits, 4);
    return f;
}

// Format a SYSTEMMEM 1x1 surface's first pixel (fp16 RGBA / fp32 R).
void fmt_pixel(IDirect3DSurface9 *sysmem, D3DFORMAT fmt, char *out, size_t size)
{
    D3DLOCKED_RECT lr = {};
    if (FAILED(sysmem->LockRect(&lr, nullptr, D3DLOCK_READONLY)) || !lr.pBits) {
        _snprintf(out, size, "(lock failed)");
        out[size - 1] = '\0';
        return;
    }
    if (fmt == D3DFMT_A16B16G16R16F) {
        const uint16_t *p = (const uint16_t *)lr.pBits;
        _snprintf(out, size, "%.5f %.5f %.5f %.5f", (double)half_to_float(p[0]),
                  (double)half_to_float(p[1]), (double)half_to_float(p[2]),
                  (double)half_to_float(p[3]));
    } else if (fmt == D3DFMT_R32F || fmt == D3DFMT_A32B32G32R32F) {
        _snprintf(out, size, "%.5f", (double)*(const float *)lr.pBits);
    } else {
        _snprintf(out, size, "fmt=%u raw=%08x", (unsigned)fmt, *(const uint32_t *)lr.pBits);
    }
    out[size - 1] = '\0';
    sysmem->UnlockRect();
}

bool desc_of(IDirect3DSurface9 *s, D3DSURFACE_DESC *d)
{
    return s && SUCCEEDED(s->GetDesc(d));
}

} // namespace

void init()
{
    g_slots[2].holder = (IDirect3DSurface9 **)MC2_G_ADAPTIVE_DEST;
}

void on_adaptive_slot(IDirect3DSurface9 **holder)
{
    g_slots[0].holder = holder;
}

void on_prev_adaptive_slot(IDirect3DSurface9 **holder)
{
    g_slots[1].holder = holder;
}

void save()
{
    IDirect3DDevice9 *device = render_outputs::device();
    if (!device) {
        return;
    }
    int saved = 0;
    for (int i = 0; i < SLOTS; i++) {
        Slot &s = g_slots[i];
        s.pending = false;
        IDirect3DSurface9 *surf = s.holder ? *s.holder : nullptr;
        D3DSURFACE_DESC d = {};
        if (!desc_of(surf, &d) || d.MultiSampleType != D3DMULTISAMPLE_NONE) {
            continue;
        }
        if (s.sysmem && (s.w != d.Width || s.h != d.Height || s.fmt != d.Format)) {
            s.sysmem->Release();
            s.sysmem = nullptr;
        }
        if (!s.sysmem) {
            if (FAILED(device->CreateOffscreenPlainSurface(d.Width, d.Height, d.Format,
                                                           D3DPOOL_SYSTEMMEM, &s.sysmem, nullptr)) ||
                !s.sysmem) {
                s.sysmem = nullptr;
                continue;
            }
            s.w = d.Width;
            s.h = d.Height;
            s.fmt = d.Format;
        }
        if (SUCCEEDED(device->GetRenderTargetData(surf, s.sysmem))) {
            s.pending = true;
            saved++;
            if (i == 1) { // prev = the persistent adapted value (op 0x16 copies it)
                char px[96];
                fmt_pixel(s.sysmem, s.fmt, px, sizeof(px));
                MC2VR_LOG("adapt: saved exposure %s", px);
            }
        }
    }
    g_reset_done = false;
    if (saved > 0) {
        g_saves++;
        MC2VR_LOG("adapt: saved %d exposure surface(s) before the reset", saved);
    }
}

void on_reset_done()
{
    g_reset_done = true;
}

// Write every saved slot back into the engine's current surfaces.
int apply_saved(IDirect3DDevice9 *device)
{
    int restored = 0;
    for (int i = 0; i < SLOTS; i++) {
        Slot &s = g_slots[i];
        IDirect3DSurface9 *surf = s.holder ? *s.holder : nullptr;
        D3DSURFACE_DESC d = {};
        if (!s.sysmem || !desc_of(surf, &d) || d.Width != s.w || d.Height != s.h ||
            d.Format != s.fmt) {
            continue;
        }
        if (SUCCEEDED(device->UpdateSurface(s.sysmem, nullptr, surf, nullptr))) {
            restored++;
        }
    }
    return restored;
}

namespace {

// ---- stereo: one adaptation per frame (adaptation.hpp) ----
// Render thread: the build (on_emit) and the submit (on_record) run there in
// sequence, so the stash needs no lock. The window counters are read by the
// poller: a torn read only garbles a log line.
struct Stash {
    const void *measure[4] = {};  // the 64x64, 16x16, 4x4 and 1x1 targets
    const void *adapt_src = nullptr, *adapt_dst = nullptr;  // op 22 of the adaptation record
    bool valid = false;
};
Stash g_stash;
uint32_t g_frames = 0, g_emits = 0, g_steps = 0, g_measures = 0, g_skipped_steps = 0, g_skipped_measures = 0;
// The post chain was emitted since the last frame start / for the frame being
// submitted (the build precedes its submit on the render thread).
bool g_emitted = false, g_frame_post = false;

// ---- the adapted luminance on the CPU (adapted_luminance) ----
// A ring of SYSTEMMEM copies of the persistent value: each frame start locks
// the copy issued kLumRing frames earlier without waiting (the GPU has long
// finished it: every pass's BeginSubmit drains the GPU) and issues a new one.
constexpr uint32_t kLumRing = 3;
IDirect3DSurface9 *g_lum_copy[kLumRing] = {};
bool g_lum_inflight[kLumRing] = {};
D3DSURFACE_DESC g_lum_desc = {};
uint32_t g_lum_next = 0;
float g_lum_value = 0.0f;
bool g_lum_valid = false;
uint32_t g_lum_reads = 0;

// The first channel of a SYSTEMMEM 1x1 copy (fp16 or fp32 formats), or false.
bool read_first_channel(IDirect3DSurface9 *sysmem, D3DFORMAT fmt, float *out)
{
    D3DLOCKED_RECT lr = {};
    if (FAILED(sysmem->LockRect(&lr, nullptr, D3DLOCK_READONLY | D3DLOCK_DONOTWAIT)) || !lr.pBits) return false;
    bool ok = true;
    if (fmt == D3DFMT_A16B16G16R16F || fmt == D3DFMT_R16F || fmt == D3DFMT_G16R16F) {
        *out = half_to_float(*(const uint16_t *)lr.pBits);
    } else if (fmt == D3DFMT_R32F || fmt == D3DFMT_G32R32F || fmt == D3DFMT_A32B32G32R32F) {
        *out = *(const float *)lr.pBits;
    } else {
        ok = false;
    }
    sysmem->UnlockRect();
    return ok;
}

void lum_step(IDirect3DDevice9 *device)
{
    IDirect3DSurface9 *const surf = g_slots[1].holder ? *g_slots[1].holder : nullptr;
    D3DSURFACE_DESC d = {};
    if (!device || !desc_of(surf, &d) || d.MultiSampleType != D3DMULTISAMPLE_NONE) return;
    if (d.Width != g_lum_desc.Width || d.Height != g_lum_desc.Height || d.Format != g_lum_desc.Format) {
        for (uint32_t k = 0; k < kLumRing; k++) {
            if (g_lum_copy[k]) g_lum_copy[k]->Release();
            g_lum_copy[k] = nullptr;
            g_lum_inflight[k] = false;
        }
        g_lum_desc = d;
    }
    const uint32_t k = g_lum_next;
    if (g_lum_inflight[k]) {
        float v = 0.0f;
        if (!read_first_channel(g_lum_copy[k], g_lum_desc.Format, &v)) return;  // not done yet: next frame
        g_lum_inflight[k] = false;
        if (v == v && v >= 0.0f && v < 1e6f) {
            g_lum_value = v;
            g_lum_valid = true;
            g_lum_reads++;
        }
    }
    if (!g_lum_copy[k] && FAILED(device->CreateOffscreenPlainSurface(d.Width, d.Height, d.Format, D3DPOOL_SYSTEMMEM,
                                                                      &g_lum_copy[k], nullptr))) {
        g_lum_copy[k] = nullptr;
        return;
    }
    if (SUCCEEDED(device->GetRenderTargetData(surf, g_lum_copy[k]))) {
        g_lum_inflight[k] = true;
        g_lum_next = (k + 1) % kLumRing;
    }
}

// The adapted value both composites read, sampled once per window: a copy
// into SYSTEMMEM at a frame start (GetRenderTargetData), locked kReadbackLag
// frames later so the lock doesn't wait on the GPU.
constexpr uint32_t kReadbackLag = 8;
constexpr double kReadbackPeriodS = 10.0;
IDirect3DSurface9 *g_readback = nullptr;
D3DSURFACE_DESC g_readback_desc = {};
uint32_t g_readback_wait = 0;  // frames until the lock; 0 = no copy in flight
LARGE_INTEGER g_readback_last = {};
char g_exposure[96] = "n/a";
uint32_t g_exposure_reads = 0;

void readback_step(IDirect3DDevice9 *device)
{
    if (g_readback_wait > 0) {
        if (--g_readback_wait == 0) {
            fmt_pixel(g_readback, g_readback_desc.Format, g_exposure, sizeof g_exposure);
            g_exposure_reads++;
        }
        return;
    }
    LARGE_INTEGER now, freq;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&freq);
    if (g_readback_last.QuadPart != 0 &&
        (double)(now.QuadPart - g_readback_last.QuadPart) < kReadbackPeriodS * (double)freq.QuadPart) {
        return;
    }
    // The persistent value at the frame start: this frame's op 22 copies it
    // into the composites' luminanceMap.
    IDirect3DSurface9 *const surf = g_slots[1].holder ? *g_slots[1].holder : nullptr;
    D3DSURFACE_DESC d = {};
    if (!device || !desc_of(surf, &d) || d.MultiSampleType != D3DMULTISAMPLE_NONE) {
        return;
    }
    g_readback_last = now;
    if (g_readback && (d.Width != g_readback_desc.Width || d.Height != g_readback_desc.Height ||
                       d.Format != g_readback_desc.Format)) {
        g_readback->Release();
        g_readback = nullptr;
    }
    if (!g_readback) {
        if (FAILED(device->CreateOffscreenPlainSurface(d.Width, d.Height, d.Format, D3DPOOL_SYSTEMMEM,
                                                       &g_readback, nullptr))) {
            g_readback = nullptr;
            return;
        }
        g_readback_desc = d;
    }
    if (SUCCEEDED(device->GetRenderTargetData(surf, g_readback))) {
        g_readback_wait = kReadbackLag;
    }
}

} // namespace

void on_emit(const uint8_t *bloom)
{
    auto surface = [bloom](uintptr_t off) { return *reinterpret_cast<const void *const *>(bloom + off); };
    g_stash.measure[0] = surface(game::kBloomLum64RT);
    g_stash.measure[1] = surface(game::kBloomLumRT);
    g_stash.measure[2] = surface(game::kBloomLumRT + 4);
    g_stash.measure[3] = surface(game::kBloomLum1RT);
    g_stash.adapt_src = surface(game::kBloomAdaptRT);
    g_stash.adapt_dst = surface(game::kBloomAdaptPrevRT);
    g_stash.valid = true;
    g_emits++;
    g_emitted = true;
}

bool post_chain_this_frame()
{
    return g_frame_post;
}

float adapted_luminance(float fallback)
{
    return g_lum_valid ? g_lum_value : fallback;
}

Replay on_record(const uint32_t *c, uint32_t pass)
{
    if (c == nullptr || !g_stash.valid || (pass != 1 && pass != 2)) {
        return Replay::Normal;
    }
    using game::RenderCmdOp;
    // The adaptation record starts with op 22 (prev <- persistent), the
    // measure records with op 6 into their target (the 64x64 one after op 12).
    if (c[0] == (uint32_t)RenderCmdOp::StretchRect) {
        const auto &cmd = *reinterpret_cast<const game::rcmd::StretchRect *>(c);
        if (cmd.src != g_stash.adapt_src || cmd.dst != g_stash.adapt_dst) {
            return Replay::Normal;
        }
        if (pass == 1) {
            g_steps++;
            return Replay::Normal;
        }
        g_skipped_steps++;
        return Replay::Skip;
    }
    if (c[0] == (uint32_t)RenderCmdOp::ViewType9StretchBlit) {
        c += game::kRenderCmdSize[c[0]];
    }
    if (c[0] != (uint32_t)RenderCmdOp::SetRenderTargetAndDepth) {
        return Replay::Normal;
    }
    const void *const target = reinterpret_cast<const game::rcmd::SetRenderTargetAndDepth *>(c)->color0;
    for (const void *m : g_stash.measure) {
        if (target == m) {
            if (pass == 1) {
                g_measures++;
                return Replay::Normal;
            }
            g_skipped_measures++;
            return Replay::NoDraw;
        }
    }
    return Replay::Normal;
}

void report_window()
{
    // Working (gameplay): emits = steps = skipped steps = frames, measures =
    // skipped measures = 4 x frames, i.e. pass 1 steps once per frame and
    // pass 2 never. The exposure is the composites' luminanceMap value.
    MC2VR_LOG("adapt: stereo window frames=%u emits=%u | pass 1 ran: steps=%u measures=%u | pass 2 skipped: "
              "steps=%u measures=%u | exposure %s (reads=%u) | per-frame adapted %.5f (reads=%u)",
              g_frames, g_emits, g_steps, g_measures, g_skipped_steps, g_skipped_measures, g_exposure,
              g_exposure_reads, (double)g_lum_value, g_lum_reads);
    g_frames = g_emits = g_steps = g_measures = 0;
    g_skipped_steps = g_skipped_measures = g_exposure_reads = g_lum_reads = 0;
}

void on_frame_begin()
{
    g_frames++;
    g_frame_post = g_emitted;
    g_emitted = false;
    if (g_hold_frames > 0) {
        g_hold_frames--;
        if (IDirect3DDevice9 *device = render_outputs::device()) {
            apply_saved(device);
        }
        return;
    }
    if (!g_reset_done) {
        readback_step(render_outputs::device());
        lum_step(render_outputs::device());
        return;
    }
    IDirect3DDevice9 *device = nullptr;
    int restored = 0;
    for (int i = 0; i < SLOTS; i++) {
        Slot &s = g_slots[i];
        if (!s.pending) {
            continue;
        }
        IDirect3DSurface9 *surf = s.holder ? *s.holder : nullptr;
        if (!surf) {
            continue; // not re-created (yet) — keep it pending
        }
        D3DSURFACE_DESC d = {};
        if (!desc_of(surf, &d) || d.Width != s.w || d.Height != s.h || d.Format != s.fmt) {
            s.pending = false; // different surface shape: leave the engine's value
            continue;
        }
        if (!device) {
            device = render_outputs::device();
            if (!device) {
                return;
            }
        }
        const HRESULT hr = device->UpdateSurface(s.sysmem, nullptr, surf, nullptr);
        s.pending = false;
        if (SUCCEEDED(hr)) {
            restored++;

        } else {
            MC2VR_LOG("adapt: restore %s FAILED hr=%08lx", kNames[i], (unsigned long)hr);
        }
    }
    if (restored > 0) {
        g_restores++;
        MC2VR_LOG("adapt: restored %d exposure surface(s) after the reset (held %u frames)",
                  restored, HOLD_FRAMES);
        g_hold_frames = HOLD_FRAMES;
    }
    bool any_pending = false;
    for (const Slot &s : g_slots) {
        any_pending |= s.pending;
    }
    if (!any_pending) {
        g_reset_done = false;
    }
}

} // namespace mc2vr::adaptation
