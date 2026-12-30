// Generic stereo 3D UI overlay & laser compositor — see ui_compositor.hpp.

#include "vr/ui_compositor.hpp"

#include <cmath>

#include "game/render_shell.hpp"
#include "hooks/device.hpp"
#include "log.hpp"
#include "shaders/UiBeamFP.h"
#include "shaders/UiPanelFP.h"
#include "shaders/UiPanelVP.h"
#include "vr/render_outputs.hpp"
#include "vr/reversed_z.hpp"
#include "vr/reversed_z_math.hpp"
#include "vr/tracking.hpp"
#include "vr/view_rewrite.hpp"
#include "vr/vp_camera.hpp"

namespace mc2vr::ui_compositor {

namespace {

struct Vertex {
    float x, y, z;
    float u, v;
};
constexpr DWORD kFvf = D3DFVF_XYZ | D3DFVF_TEX1;

// Cached OpenXR eye poses & STAGE->LOCAL (held across brief tracking drops).
vp_camera::EyePose g_last_eyes[2] = {};
bool g_have_eyes = false;
tracking::Pose g_last_t2l{};
bool g_have_t2l = false;

// Per-frame draw list (render thread).
OverlayQuad g_quads[kMaxQuads];
int g_quad_count = 0;
LaserBeam g_beams[kMaxBeams];
int g_beam_count = 0;

// Shaders (survive Reset; dropped only on a new device via on_device()).
IDirect3DVertexShader9 *g_vs = nullptr;
IDirect3DPixelShader9 *g_ps_panel = nullptr;
IDirect3DPixelShader9 *g_ps_beam = nullptr;

// Window counters.
uint64_t g_passes = 0, g_quads_drawn = 0, g_beams_drawn = 0, g_failures = 0;

void ensure_shaders()
{
    if (g_vs == nullptr) {
        g_vs = device::create_vs_direct(reinterpret_cast<const DWORD *>(mc2vr::shaders::UiPanelVP));
        if (g_vs == nullptr) fatal("ui_compositor: device refused UiPanelVP");
    }
    if (g_ps_panel == nullptr) {
        g_ps_panel = device::create_ps_direct(reinterpret_cast<const DWORD *>(mc2vr::shaders::UiPanelFP));
        if (g_ps_panel == nullptr) fatal("ui_compositor: device refused UiPanelFP");
    }
    if (g_ps_beam == nullptr) {
        g_ps_beam = device::create_ps_direct(reinterpret_cast<const DWORD *>(mc2vr::shaders::UiBeamFP));
        if (g_ps_beam == nullptr) fatal("ui_compositor: device refused UiBeamFP");
    }
}

math::Vec3 stage_to_eye(const math::Vec3 &p_stage, const tracking::Pose &t2l, const vp_camera::EyePose &eye)
{
    const math::Vec3 p_local = math::rotate(t2l.rot, p_stage) + t2l.pos;
    return math::rotate(math::conj(eye.rot), p_local - eye.pos);
}

}  // namespace

void begin_frame()
{
    g_quad_count = 0;
    g_beam_count = 0;
    vp_camera::EyePose eyes[2];
    if (view_rewrite::frame_eyes(eyes)) {
        g_last_eyes[0] = eyes[0];
        g_last_eyes[1] = eyes[1];
        g_have_eyes = true;
    }
    tracking::Pose t2l{};
    if (tracking::tracking_in_local(&t2l)) {
        g_last_t2l = t2l;
        g_have_t2l = true;
    }
}

bool ready() { return g_have_eyes; }
bool stage_ready() { return g_have_t2l; }

void add_quad(const OverlayQuad &q)
{
    if ((q.texture != nullptr || (q.cursor_only && q.has_cursor)) && g_quad_count < kMaxQuads) {
        g_quads[g_quad_count++] = q;
    }
}

void add_beam(const LaserBeam &b)
{
    if (g_beam_count < kMaxBeams) {
        g_beams[g_beam_count++] = b;
    }
}

void draw(uint32_t pass)
{
    if ((g_quad_count == 0 && g_beam_count == 0) || (pass != 1 && pass != 2)) {
        return;
    }

    bool has_world = false;
    bool has_overlay_quads = false;
    for (int i = 0; i < g_quad_count; i++) {
        if (g_quads[i].space == Space::World) has_world = true;
        else has_overlay_quads = true;
    }
    const bool has_overlay = has_overlay_quads || g_beam_count > 0;

    vp_camera::Camera cam{};
    const bool draw_world = has_world && view_rewrite::pass_eye_camera(&cam);
    const bool draw_overlay = has_overlay && g_have_eyes;
    if (!draw_world && !draw_overlay) {
        return;
    }

    IDirect3DDevice9 *const dev = render_outputs::device();
    IDirect3DSurface9 *const front = render_outputs::front();
    D3DSURFACE_DESC fd = {};
    if (dev == nullptr || front == nullptr || FAILED(front->GetDesc(&fd))) {
        g_failures++;
        return;
    }

    ensure_shaders();

    IDirect3DStateBlock9 *state = nullptr;
    if (FAILED(dev->CreateStateBlock(D3DSBT_ALL, &state)) || state == nullptr) {
        g_failures++;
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
    dev->SetFVF(kFvf);
    dev->SetTexture(1, nullptr);
    dev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
    dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
    dev->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    dev->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    dev->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    dev->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, FALSE);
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
    dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0xf);
    dev->SetRenderState(D3DRS_FOGENABLE, FALSE);
    dev->SetRenderState(D3DRS_LIGHTING, FALSE);
    dev->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
    dev->SetRenderState(D3DRS_CLIPPLANEENABLE, 0);
    dev->SetRenderState(D3DRS_CLIPPING, TRUE);
    dev->SetRenderState(D3DRS_FILLMODE, D3DFILL_SOLID);

    bool ok = true;

    // Pass A: Space::World quads (depth-tested against reversed-Z MSAA scene depth,
    // drawn before Stage/View overlays and controller laser beams).
    if (draw_world) {
        // Camera-relative world projection matching UiPanel.hlsl's row-dot convention:
        // clip = [a*dot(R,rel) + c*dot(F,rel), b*dot(U,rel) + d*dot(F,rel),
        //         A*dot(F,rel) + B,            dot(F,rel)].
        // cam.A, cam.B come directly from the game's reversed-Z projection.
        const float world_rows[16] = {
            cam.a * cam.R.x + cam.c * cam.F.x, cam.a * cam.R.y + cam.c * cam.F.y, cam.a * cam.R.z + cam.c * cam.F.z, 0.0f,
            cam.b * cam.U.x + cam.d * cam.F.x, cam.b * cam.U.y + cam.d * cam.F.y, cam.b * cam.U.z + cam.d * cam.F.z, 0.0f,
            cam.A * cam.F.x,                   cam.A * cam.F.y,                   cam.A * cam.F.z,                   cam.B,
            cam.F.x,                           cam.F.y,                           cam.F.z,                           0.0f,
        };
        device::set_vs_constant_direct(0, world_rows, 4);
        device::set_ps_direct(g_ps_panel);
        dev->SetRenderState(D3DRS_MULTISAMPLEANTIALIAS, TRUE);
        dev->SetRenderState(D3DRS_MULTISAMPLEMASK, 0xffffffff);

        IDirect3DSurface9 *const scene_depth = render_outputs::depth();
        bool depth_bound = false;
        bool saved_zfunc_valid = false;
        DWORD saved_logical_zfunc = D3DCMP_LESSEQUAL;
        DWORD cur_cull = D3DCULL_NONE;

        for (int i = 0; i < g_quad_count; i++) {
            const OverlayQuad &q = g_quads[i];
            if (q.space != Space::World) continue;

            const bool want_depth = q.depth_test && scene_depth != nullptr;
            if (want_depth != depth_bound) {
                if (want_depth) {
                    dev->SetDepthStencilSurface(scene_depth);  // triggers reversed_z::on_depth_bound
                    if (!saved_zfunc_valid) {
                        DWORD phys_zfunc = 0;
                        if (SUCCEEDED(dev->GetRenderState(D3DRS_ZFUNC, &phys_zfunc))) {
                            saved_logical_zfunc = reversed_z::is_reversed_surface(scene_depth)
                                                      ? reversed_z::reversed_compare(phys_zfunc)
                                                      : phys_zfunc;
                            saved_zfunc_valid = true;
                        }
                    }
                    dev->SetRenderState(D3DRS_ZENABLE, TRUE);
                    dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
                    // Logical LESSEQUAL: hooks/depth_state.cpp flips it to GREATEREQUAL for reversed-Z.
                    dev->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
                } else {
                    dev->SetDepthStencilSurface(nullptr);
                    dev->SetRenderState(D3DRS_ZENABLE, FALSE);
                }
                depth_bound = want_depth;
            }

            // Quad strip (TL, TR, BL, BR) is CW in D3D screen space when cross(right, up)
            // faces the viewer (right-handed world: cross(R, U) = -F), so D3DCULL_CCW keeps
            // the front face and culls the back face.
            const DWORD want_cull = q.one_sided ? D3DCULL_CCW : D3DCULL_NONE;
            if (want_cull != cur_cull) {
                dev->SetRenderState(D3DRS_CULLMODE, want_cull);
                cur_cull = want_cull;
            }

            // Camera-relative in double first to avoid float jitter at kilometer world coords.
            const math::Vec3 c_rel{
                (float)((double)q.center.x - (double)cam.C.x),
                (float)((double)q.center.y - (double)cam.C.y),
                (float)((double)q.center.z - (double)cam.C.z),
            };
            const math::Vec3 rx = q.right * q.half_w;
            const math::Vec3 uy = q.up * q.half_h;
            const math::Vec3 tl_p = c_rel - rx + uy;
            const math::Vec3 tr_p = c_rel + rx + uy;
            const math::Vec3 bl_p = c_rel - rx - uy;
            const math::Vec3 br_p = c_rel + rx - uy;
            const Vertex v[4] = {
                {tl_p.x, tl_p.y, tl_p.z, 0.0f, 0.0f},
                {tr_p.x, tr_p.y, tr_p.z, 1.0f, 0.0f},
                {bl_p.x, bl_p.y, bl_p.z, 0.0f, 1.0f},
                {br_p.x, br_p.y, br_p.z, 1.0f, 1.0f},
            };
            const float cursor_c[4] = {
                q.cursor_u,
                q.cursor_v,
                q.has_cursor ? (q.cursor_only ? 2.0f : 1.0f) : 0.0f,
                q.trigger_down ? 1.0f : 0.0f,
            };
            dev->SetPixelShaderConstantF(0, cursor_c, 1);
            dev->SetTexture(0, q.cursor_only ? nullptr : q.texture);
            if (SUCCEEDED(dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(Vertex)))) {
                g_quads_drawn++;
            } else {
                ok = false;
            }
        }

        // Restore depth/cull state so Stage/View overlays and beams behave identically.
        if (saved_zfunc_valid) {
            dev->SetRenderState(D3DRS_ZFUNC, saved_logical_zfunc);
        }
        if (depth_bound) {
            dev->SetDepthStencilSurface(nullptr);
            dev->SetRenderState(D3DRS_ZENABLE, FALSE);
        }
        if (cur_cull != D3DCULL_NONE) {
            dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
        }
    }

    // Pass B: Space::Stage / Space::View overlays and STAGE-space controller laser beams.
    if (draw_overlay) {
        const vp_camera::EyePose &eye = g_last_eyes[pass - 1];
        const float dx = g_last_eyes[1].pos.x - g_last_eyes[0].pos.x;
        const float dy = g_last_eyes[1].pos.y - g_last_eyes[0].pos.y;
        const float dz = g_last_eyes[1].pos.z - g_last_eyes[0].pos.z;
        const float ipd = std::sqrt(dx * dx + dy * dy + dz * dz);
        const float ex = pass == 1 ? -0.5f * ipd : 0.5f * ipd;

        const float tl = std::tan(eye.fov_left), tr = std::tan(eye.fov_right);
        const float td = std::tan(eye.fov_down), tu = std::tan(eye.fov_up);
        const float inv_w = 1.0f / (tr - tl);
        const float inv_h = 1.0f / (tu - td);
        constexpr float zn = 0.05f, zf = 50.0f;
        const float proj[16] = {
            2.0f * inv_w, 0.0f, (tr + tl) * inv_w, 0.0f,
            0.0f, 2.0f * inv_h, (tu + td) * inv_h, 0.0f,
            0.0f, 0.0f, -zf / (zf - zn), -(zf * zn) / (zf - zn),
            0.0f, 0.0f, -1.0f, 0.0f,
        };
        device::set_vs_constant_direct(0, proj, 4);

        if (has_overlay_quads) {
            device::set_ps_direct(g_ps_panel);
            for (int i = 0; i < g_quad_count; i++) {
                const OverlayQuad &q = g_quads[i];
                if (q.space == Space::World) continue;
                Vertex v[4];
                if (q.space == Space::Stage) {
                    if (!g_have_t2l) continue;
                    const math::Vec3 rx = q.right * q.half_w;
                    const math::Vec3 uy = q.up * q.half_h;
                    const math::Vec3 tl_p = stage_to_eye(q.center - rx + uy, g_last_t2l, eye);
                    const math::Vec3 tr_p = stage_to_eye(q.center + rx + uy, g_last_t2l, eye);
                    const math::Vec3 bl_p = stage_to_eye(q.center - rx - uy, g_last_t2l, eye);
                    const math::Vec3 br_p = stage_to_eye(q.center + rx - uy, g_last_t2l, eye);
                    v[0] = {tl_p.x, tl_p.y, tl_p.z, 0.0f, 0.0f};
                    v[1] = {tr_p.x, tr_p.y, tr_p.z, 1.0f, 0.0f};
                    v[2] = {bl_p.x, bl_p.y, bl_p.z, 0.0f, 1.0f};
                    v[3] = {br_p.x, br_p.y, br_p.z, 1.0f, 1.0f};
                } else {
                    v[0] = {-q.half_w - ex, +q.half_h, -q.distance, 0.0f, 0.0f};
                    v[1] = {+q.half_w - ex, +q.half_h, -q.distance, 1.0f, 0.0f};
                    v[2] = {-q.half_w - ex, -q.half_h, -q.distance, 0.0f, 1.0f};
                    v[3] = {+q.half_w - ex, -q.half_h, -q.distance, 1.0f, 1.0f};
                }
                const float cursor_c[4] = {
                    q.cursor_u,
                    q.cursor_v,
                    q.has_cursor ? (q.cursor_only ? 2.0f : 1.0f) : 0.0f,
                    q.trigger_down ? 1.0f : 0.0f,
                };
                dev->SetPixelShaderConstantF(0, cursor_c, 1);
                dev->SetTexture(0, q.cursor_only ? nullptr : q.texture);
                if (SUCCEEDED(dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(Vertex)))) {
                    g_quads_drawn++;
                } else {
                    ok = false;
                }
            }
        }

        if (g_beam_count > 0 && g_have_t2l) {
            device::set_ps_direct(g_ps_beam);
            dev->SetTexture(0, nullptr);
            for (int i = 0; i < g_beam_count; i++) {
                const LaserBeam &b = g_beams[i];
                const math::Vec3 a = stage_to_eye(b.origin, g_last_t2l, eye);
                const math::Vec3 e = stage_to_eye(b.end, g_last_t2l, eye);
                const math::Vec3 dir = e - a;
                const math::Vec3 mid = (a + e) * 0.5f;
                math::Vec3 side{};
                if (!math::normalize(math::cross(dir, mid), &side)) continue;
                constexpr float kBeamHalfW = 0.003f;
                side = side * kBeamHalfW;
                const Vertex v[4] = {
                    {a.x - side.x, a.y - side.y, a.z - side.z, -1.0f, 0.0f},
                    {a.x + side.x, a.y + side.y, a.z + side.z, +1.0f, 0.0f},
                    {e.x - side.x, e.y - side.y, e.z - side.z, -1.0f, 1.0f},
                    {e.x + side.x, e.y + side.y, e.z + side.z, +1.0f, 1.0f},
                };
                const float beam_c[4] = {
                    b.trigger_down ? 0.5f : 0.85f,
                    0.95f,
                    1.0f,
                    b.hit ? 0.85f : 0.35f,
                };
                dev->SetPixelShaderConstantF(0, beam_c, 1);
                if (SUCCEEDED(dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(Vertex)))) {
                    g_beams_drawn++;
                } else {
                    ok = false;
                }
            }
        }
    }

    if (began) dev->EndScene();

    if (engine_rt != nullptr) dev->SetRenderTarget(0, engine_rt);
    dev->SetDepthStencilSurface(engine_ds);
    state->Apply();
    state->Release();
    reversed_z::reassert();

    if (ok) g_passes++;
    else g_failures++;
}

void on_device()
{
    if (g_vs != nullptr) g_vs->Release();
    if (g_ps_panel != nullptr) g_ps_panel->Release();
    if (g_ps_beam != nullptr) g_ps_beam->Release();
    g_vs = nullptr;
    g_ps_panel = nullptr;
    g_ps_beam = nullptr;
}

void report_window()
{
    if (g_passes == 0 && g_failures == 0) return;
    MC2VR_LOG("ui_compositor: passes=%llu quads=%llu beams=%llu failures=%llu",
              (unsigned long long)g_passes, (unsigned long long)g_quads_drawn,
              (unsigned long long)g_beams_drawn, (unsigned long long)g_failures);
    g_passes = g_quads_drawn = g_beams_drawn = g_failures = 0;
}

}  // namespace mc2vr::ui_compositor
