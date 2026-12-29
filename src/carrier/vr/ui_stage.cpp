// VR UI stage coordinator — see ui_stage.hpp.

#include "vr/ui_stage.hpp"

#include <windows.h>

#include <cmath>

#include "vr/hud.hpp"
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

    if (ptr.active) {
        if (prim.has_ray) {
            ui_compositor::add_beam({prim.ray_origin, prim.ray_end, prim.hit, prim.trigger_down});
        }
        // Show the second hand's beam simultaneously when it points at a distinct surface.
        if (sec.has_ray && sec.hit && (!prim.hit || sec.hit_surface_id != prim.hit_surface_id)) {
            ui_compositor::add_beam({sec.ray_origin, sec.ray_end, sec.hit, sec.trigger_down});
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
