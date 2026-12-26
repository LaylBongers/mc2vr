// The grab indicator rings — see grab_rings.hpp.

#include "vr/grab_rings.hpp"

#include <windows.h>
#include <d3d9.h>

#include <chrono>
#include <cstring>

#include "game/render_shell.hpp"
#include "hooks/device.hpp"
#include "log.hpp"
#include "shaders/GrabRingFP.h"
#include "shaders/GrabRingVP.h"
#include "vr/interaction.hpp"
#include "vr/render_outputs.hpp"
#include "vr/reversed_z.hpp"
#include "vr/view_rewrite.hpp"
#include "vr/vp_camera.hpp"
#include "window_report.hpp"

namespace mc2vr::grab_rings {

namespace {

using math::Vec3;

// A snapshot older than this isn't drawn: the interaction step stopped
// publishing (a pause, a load), so its rings would hang in the air.
constexpr double kMaxSnapshotAge = 0.1;  // s

// The quad reaches past the ring's outer edge (uv 1) for the halo.
constexpr float kQuadExtent = 1.2f;

// Looks (display-encoded colour: the front holds display values).
struct Look {
    float r, g, b, a;  // colour, opacity
    float inner;       // the inner edge (uv; the outer edge is 1)
    float fill;        // the disc's alpha inside the ring
    float halo;        // the dark halo's alpha
    float scale;       // of kRingRadius
};
// In range only: subtle, thin, semi-transparent white.
constexpr Look kIdle = {1.0f, 1.0f, 1.0f, 0.5f, 0.86f, 0.0f, 0.22f, 1.0f};
// A hand's candidate (either hand): opaque white, thick, filled, a little larger.
constexpr Look kActive = {1.0f, 1.0f, 1.0f, 1.0f, 0.6f, 0.3f, 0.45f, 1.15f};
// An aim dot (a held object's release line): a small solid warm disc.
constexpr Look kAimDot = {1.0f, 0.85f, 0.35f, 0.9f, 0.0f, 0.0f, 0.4f, 0.3f};

// A look faded by the ring's opacity (the fade-in band).
Look faded(Look l, float alpha)
{
    l.a *= alpha;
    l.fill *= alpha;
    l.halo *= alpha;
    return l;
}

struct Vertex {
    float x, y, z;       // relative to the eye camera (metres)
    DWORD color;         // D3DCOLOR
    float u, v;
    float shape[4];      // inner, fill, halo, 0
};
constexpr DWORD kFvf = D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX2 | D3DFVF_TEXCOORDSIZE2(0) | D3DFVF_TEXCOORDSIZE4(1);
constexpr int kMaxVertices = interaction::kMaxIndicators * 6;

IDirect3DVertexShader9 *g_vs = nullptr;  // D3D9 shaders aren't pool resources: they survive Reset
IDirect3DPixelShader9 *g_ps = nullptr;

// The frame's snapshot: read in pass 1, reused by pass 2.
interaction::Indicators g_snap;
bool g_snap_ok = false;

// Window counters (render thread; logged from pass 1 when the poller asks).
struct Window {
    uint64_t frames;               // pass-1 frames that had a snapshot to draw
    uint64_t draws[2];             // eye passes drawn
    uint64_t rings[2], rings_max;  // rings drawn per eye
    uint64_t highlighted;          // highlighted rings (pass 1)
    uint64_t aim_dots;             // aim dots (pass 1)
    uint64_t no_pose, no_camera, stale, no_snapshot, failures;
    double age_sum, age_max;       // snapshot age at pass 1, ms
};
WindowReport<Window> g_window;
Window &w = g_window.w;
void log_window(const Window &s);

DWORD color_of(const Look &l)
{
    auto c = [](float v) { return (DWORD)(v <= 0.0f ? 0 : v >= 1.0f ? 255 : (int)(v * 255.0f + 0.5f)); };
    return D3DCOLOR_ARGB(c(l.a), c(l.r), c(l.g), c(l.b));
}

// One ring's quad (two triangles) facing the eye: the camera's right / up.
Vertex *emit_quad(Vertex *v, const Vec3 &rel, const vp_camera::Camera &cam, const Look &l)
{
    const float h = kRingRadius * l.scale * kQuadExtent;
    const Vec3 r = cam.R * h, u = cam.U * h;
    const DWORD color = color_of(l);
    const struct {
        float sx, sy;
    } corner[6] = {{-1, -1}, {-1, 1}, {1, 1}, {-1, -1}, {1, 1}, {1, -1}};
    for (const auto &c : corner) {
        const Vec3 p = rel + r * c.sx + u * c.sy;
        *v++ = Vertex{p.x, p.y, p.z, color, c.sx * kQuadExtent, -c.sy * kQuadExtent, {l.inner, l.fill, l.halo, 0.0f}};
    }
    return v;
}

void ensure_shaders()
{
    if (g_vs == nullptr) {
        g_vs = device::create_vs_direct(reinterpret_cast<const DWORD *>(mc2vr::shaders::GrabRingVP));
        if (g_vs == nullptr) fatal("grab_rings: the device refused GrabRingVP");
    }
    if (g_ps == nullptr) {
        g_ps = device::create_ps_direct(reinterpret_cast<const DWORD *>(mc2vr::shaders::GrabRingFP));
        if (g_ps == nullptr) fatal("grab_rings: the device refused GrabRingFP");
    }
}

// Pass 1: this frame's snapshot (also the window's age stats).
void take_snapshot()
{
    g_snap_ok = false;
    if (!interaction::indicators(&g_snap)) {
        w.no_snapshot++;
        return;
    }
    if (g_snap.count == 0) return;
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    const double age = (double)(now - g_snap.published) * std::chrono::steady_clock::period::num /
                       std::chrono::steady_clock::period::den;
    if (age > kMaxSnapshotAge) {
        w.stale++;
        return;
    }
    g_snap_ok = true;
    w.frames++;
    w.age_sum += age * 1e3;
    if (age * 1e3 > w.age_max) w.age_max = age * 1e3;
    for (int i = 0; i < g_snap.count; i++) {
        if (g_snap.ring[i].kind == interaction::IndicatorKind::kAimDot) w.aim_dots++;
        else if (g_snap.ring[i].hands != 0) w.highlighted++;
    }
}

}  // namespace

void draw(uint32_t pass)
{
    if (pass != 1 && pass != 2) return;
    if (pass == 1) {
        Window s;
        if (g_window.take(&s)) log_window(s);
    }
    if (view_rewrite::current_pose_id() == 0) {
        // Not a headset frame (desktop, debug camera): no rings.
        if (pass == 1) {
            g_snap_ok = false;
            w.no_pose++;
        }
        return;
    }
    if (pass == 1) take_snapshot();
    if (!g_snap_ok) return;
    const int eye = (int)pass - 1;

    vp_camera::Camera cam;
    if (!view_rewrite::pass_eye_camera(&cam)) {
        w.no_camera++;
        return;
    }
    IDirect3DDevice9 *const dev = render_outputs::device();
    IDirect3DSurface9 *const front = render_outputs::front();
    D3DSURFACE_DESC fd = {};
    if (dev == nullptr || front == nullptr || FAILED(front->GetDesc(&fd))) {
        w.failures++;
        return;
    }
    ensure_shaders();

    // Camera-relative: each ring's offset from the eye (double, then float),
    // so world coordinates around 1e3 m keep their precision; the clip rows
    // then carry no translation. Depth is irrelevant (no depth test): clip z
    // = w/2, inside the volume for anything in front of the eye.
    static Vertex verts[kMaxVertices];
    Vertex *v = verts;
    for (int i = 0; i < g_snap.count; i++) {
        const interaction::Indicator &ring = g_snap.ring[i];
        const Vec3 rel{(float)((double)ring.point.x - (double)cam.C.x),
                       (float)((double)ring.point.y - (double)cam.C.y),
                       (float)((double)ring.point.z - (double)cam.C.z)};
        if (math::dot(rel, cam.F) <= 0.0f) continue;  // behind the eye
        const Look &look = ring.kind == interaction::IndicatorKind::kAimDot ? kAimDot
                           : ring.hands != 0                                  ? kActive
                                                                              : kIdle;
        v = emit_quad(v, rel, cam, faded(look, ring.alpha));
    }
    const UINT n = (UINT)(v - verts);
    if (n == 0) return;
    const float rows[16] = {
        cam.a * cam.R.x + cam.c * cam.F.x, cam.a * cam.R.y + cam.c * cam.F.y, cam.a * cam.R.z + cam.c * cam.F.z, 0.0f,
        cam.b * cam.U.x + cam.d * cam.F.x, cam.b * cam.U.y + cam.d * cam.F.y, cam.b * cam.U.z + cam.d * cam.F.z, 0.0f,
        0.5f * cam.F.x, 0.5f * cam.F.y, 0.5f * cam.F.z, 0.0f,
        cam.F.x, cam.F.y, cam.F.z, 0.0f,
    };

    // Everything is restored afterwards (hud::composite's pattern): the state
    // block covers the device state, the targets go back to what the engine's
    // bind caches say (through the device hooks, so scene MSAA maps them again).
    IDirect3DStateBlock9 *state = nullptr;
    if (FAILED(dev->CreateStateBlock(D3DSBT_ALL, &state)) || state == nullptr) {
        w.failures++;
        return;
    }
    IDirect3DSurface9 *const engine_rt = game::g_CurRenderTarget::at(0);
    IDirect3DSurface9 *const engine_ds = game::g_DepthStencilCache::get();

    dev->SetRenderTarget(0, front);
    dev->SetDepthStencilSurface(nullptr);
    const D3DVIEWPORT9 vp = {0, 0, fd.Width, fd.Height, 0.0f, 1.0f};
    dev->SetViewport(&vp);
    const bool began = SUCCEEDED(dev->BeginScene());
    dev->SetVertexShader(g_vs);
    device::set_ps_direct(g_ps);  // not through linear_scene's twin choice
    device::set_vs_constant_direct(0, rows, 4);  // not through the view rewrite's tap
    dev->SetFVF(kFvf);
    dev->SetRenderState(D3DRS_ZENABLE, FALSE);
    dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_ONE);  // premultiplied
    dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    dev->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
    dev->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
    dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    dev->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    dev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0x7);  // the front's alpha stays the engine's
    dev->SetRenderState(D3DRS_FOGENABLE, FALSE);
    dev->SetRenderState(D3DRS_LIGHTING, FALSE);
    dev->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
    dev->SetRenderState(D3DRS_CLIPPLANEENABLE, 0);
    dev->SetRenderState(D3DRS_CLIPPING, TRUE);
    dev->SetRenderState(D3DRS_FILLMODE, D3DFILL_SOLID);
    dev->SetRenderState(D3DRS_MULTISAMPLEANTIALIAS, TRUE);
    dev->SetRenderState(D3DRS_MULTISAMPLEMASK, 0xffffffff);
    const HRESULT hr = dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, n / 3, verts, sizeof(Vertex));
    if (began) dev->EndScene();

    if (engine_rt != nullptr) dev->SetRenderTarget(0, engine_rt);
    dev->SetDepthStencilSurface(engine_ds);
    state->Apply();
    state->Release();
    reversed_z::reassert();  // Apply restored device state past the vtable
    if (FAILED(hr)) {
        w.failures++;
        return;
    }
    const uint64_t rings = n / 6;
    w.draws[eye]++;
    w.rings[eye] += rings;
    if (rings > w.rings_max) w.rings_max = rings;
}

void on_device()
{
    if (g_vs != nullptr) g_vs->Release();
    if (g_ps != nullptr) g_ps->Release();
    g_vs = nullptr;
    g_ps = nullptr;
}

void report_window() { g_window.request(); }

namespace {

void log_window(const Window &s)
{
    if (s.frames == 0 && s.no_camera == 0 && s.failures == 0) return;
    const double fl = s.draws[0] ? (double)s.rings[0] / (double)s.draws[0] : 0.0;
    const double fr = s.draws[1] ? (double)s.rings[1] / (double)s.draws[1] : 0.0;
    MC2VR_LOG("grab_rings: frames=%llu drawn L/R=%llu/%llu rings per eye avg L/R=%.1f/%.1f max=%llu highlighted=%.2f "
              "aim dots=%.2f per frame | snapshot age avg=%.1f max=%.1f ms | skipped: noCamera=%llu stale=%llu noSnapshot=%llu "
              "noPose=%llu | failures=%llu",
              (unsigned long long)s.frames, (unsigned long long)s.draws[0], (unsigned long long)s.draws[1], fl, fr,
              (unsigned long long)s.rings_max, s.frames ? (double)s.highlighted / (double)s.frames : 0.0,
              s.frames ? (double)s.aim_dots / (double)s.frames : 0.0, s.frames ? s.age_sum / (double)s.frames : 0.0, s.age_max, (unsigned long long)s.no_camera,
              (unsigned long long)s.stale, (unsigned long long)s.no_snapshot, (unsigned long long)s.no_pose,
              (unsigned long long)s.failures);
}

} // namespace

} // namespace mc2vr::grab_rings
