// VR UI stage coordinator — see ui_stage.hpp.

#include "vr/ui_stage.hpp"

#include <windows.h>

#include <cmath>

#include "vr/gui_layer_targets.hpp"
#include "vr/hand_panels.hpp"
#include "vr/hud.hpp"
#include "vr/pda_handheld.hpp"
#include "vr/ui_compositor.hpp"
#include "vr/ui_pointer.hpp"
#include "vr/vr_menu.hpp"

namespace mc2vr::ui_stage {

namespace {

ULONGLONG g_last_mouse_tick_ms = 0;

void assemble_overlays()
{
    vr_menu::Panel menu{};
    vr_menu::panel(&menu);
    ui_pointer::Result ptr{};
    ui_pointer::latest(&ptr);

    const ui_pointer::HandResult &prim = ptr.hand[ptr.primary_hand];
    const ui_pointer::HandResult &sec = ptr.hand[1 - ptr.primary_hand];

    hand_panels::Snapshot hp{};
    if (hand_panels::latest(&hp)) {
        for (int i = 0; i < hp.count; i++) {
            const hand_panels::WorldQuad &wq = hp.quads[i];
            if (!gui_layer_targets::drawn(wq.layer)) continue;
            IDirect3DTexture9 *const tex = gui_layer_targets::texture(wq.layer);
            if (tex == nullptr) continue;
            ui_compositor::OverlayQuad q{};
            q.texture = tex;
            q.space = ui_compositor::Space::World;
            q.center = wq.center;
            q.right = wq.right;
            q.up = wq.up;
            q.half_w = wq.half_w;
            q.half_h = wq.half_h;
            q.depth_test = true;
            q.one_sided = wq.one_sided;
            ui_compositor::add_quad(q);
        }
    }

    if (hud::drawn()) {
        ui_compositor::OverlayQuad q{};
        q.texture = hud::texture();
        if (menu.active && ui_compositor::stage_ready()) {
            q.space = ui_compositor::Space::Stage;
            q.center = menu.center;
            q.right = menu.right;
            q.up = menu.up;
            q.half_w = menu.half_w;
            q.half_h = menu.half_h;
            if (ptr.active && prim.hit && prim.hit_surface_id == vr_menu::kSurfaceId) {
                q.has_cursor = true;
                q.cursor_u = prim.cursor_u;
                q.cursor_v = prim.cursor_v;
                q.trigger_down = prim.trigger_down;
            }
        } else {
            const float d = hud::distance();
            const float hw = d * std::tan(0.5f * hud::size_deg() * 3.14159265f / 180.0f);
            q.space = ui_compositor::Space::View;
            q.distance = d;
            q.half_w = hw;
            q.half_h = hw * ((float)hud::kLayoutH / (float)hud::kLayoutW);
        }
        ui_compositor::add_quad(q);
    }

    const bool handheld_pda = pda_handheld::active();
    const ui_pointer::HandResult &right = ptr.hand[1];
    if (handheld_pda && ptr.active && right.hit && right.hit_surface_id == pda_handheld::kSurfaceId) {
        pda_handheld::ScreenPose sp{};
        if (pda_handheld::screen_pose(&sp) && sp.valid) {
            ui_compositor::OverlayQuad q{};
            q.space = ui_compositor::Space::World;
            q.center = sp.center + sp.forward * 0.0005f;
            q.right = sp.right;
            q.up = sp.up;
            q.half_w = sp.half_w;
            q.half_h = sp.half_h;
            q.depth_test = true;
            q.one_sided = true;
            q.has_cursor = true;
            q.cursor_only = true;
            q.cursor_u = right.cursor_u;
            q.cursor_v = right.cursor_v;
            q.trigger_down = right.trigger_down;
            ui_compositor::add_quad(q);
        }
    }

    if (ptr.active) {
        if (handheld_pda) {
            // Left hand holds the PDA; only emit the right hand's laser beam.
            if (right.has_ray) {
                ui_compositor::add_beam({right.ray_origin, right.ray_end, right.hit, right.trigger_down});
            }
        } else {
            if (prim.has_ray) {
                ui_compositor::add_beam({prim.ray_origin, prim.ray_end, prim.hit, prim.trigger_down});
            }
            // Show the second hand's beam simultaneously when it points at a distinct surface.
            if (sec.has_ray && sec.hit && (!prim.hit || sec.hit_surface_id != prim.hit_surface_id)) {
                ui_compositor::add_beam({sec.ray_origin, sec.ray_end, sec.hit, sec.trigger_down});
            }
        }
    }
}

}  // namespace

bool on_mouse_poll()
{
    const ULONGLONG now_ms = GetTickCount64();
    float dt = 1.0f / 90.0f;
    if (g_last_mouse_tick_ms != 0 && now_ms > g_last_mouse_tick_ms) {
        dt = std::fmin(0.1f, (float)(now_ms - g_last_mouse_tick_ms) * 1e-3f);
    }
    g_last_mouse_tick_ms = now_ms;

    ui_pointer::begin_frame();
    vr_menu::update_panel(dt, now_ms);
    pda_handheld::update_surface();
    return ui_pointer::update(dt, now_ms);
}

void begin_frame()
{
    ui_compositor::begin_frame();
}

void draw(uint32_t pass)
{
    if (pass == 1) assemble_overlays();
    ui_compositor::draw(pass);
}

}  // namespace mc2vr::ui_stage
