// In-world hand panels (docs/hand_panels.md): one floating panel slot per hand,
// rendered by vr/ui_compositor as an exposure-free, MSAA depth-tested
// Space::World quad sampling that hand's widget render layer (vr/gui_layers.hpp):
//   - kGun: "gun_left" / "gun_right" (8 x 4 cm quad), positioned relative to
//     the held VR slot gun's muzzle hardpoint with a fixed weapon-space pose.
//   - kSecondary: "secondary" (8 x 4 cm quad), positioned beside the holding
//     hand's palm hardpoint (hidden while cooking a live projectile), rotated
//     every frame to billboard toward the viewer's head.
//   - kSupport: "support" (16 x 8 cm quad), positioned beside the holding
//     hand's palm hardpoint while holding a support designator or display prop
//     (hidden while cooking a live projectile), rotated every frame to
//     billboard toward the viewer's head.
//
// Two-phase update on the update thread, published via lock-free seqlock to the
// render thread (vr/ui_stage.cpp):
//   - on_frame(): after the interaction stage; determines each hand's wanted
//     panel kind, publishes gui_layers::set_wanted_mask immediately before
//     GuiMgr_DrawViewWidgets runs, and clears the snapshot when no panels are
//     wanted.
//   - on_before_attachments(): after full_body::on_pose writes this frame's
//     exact palm bones and before AttachSys; computes this frame's zero-lag
//     world-space quad pose for every active hand panel and publishes via
//     seqlock.
#pragma once

#include "vr/gui_layers.hpp"
#include "vr/vec_math.hpp"

namespace mc2vr::hand_panels {

inline constexpr int kMaxQuads = 2;

struct WorldQuad {
    gui_layers::Layer layer = gui_layers::kNone;
    math::Vec3 center{};
    math::Vec3 right{1, 0, 0};
    math::Vec3 up{0, 1, 0};
    float half_w = 0.04f;
    float half_h = 0.02f;
    bool one_sided = true;
};

struct Snapshot {
    int count = 0;
    WorldQuad quads[kMaxQuads];
};

// Update thread, once per player-0 update, after the interaction stage
// (interaction_game::on_player_update).
void on_frame();

// Update thread, after animation/full_body::on_pose and before AttachSys
// (weapons::on_before_attachments).
void on_before_attachments();

// Any thread (render thread in ui_stage.cpp): lock-free seqlock copy of the
// latest published world-space panel quads. Returns false (and sets count = 0)
// if no snapshot has been published yet or a write collided on all retries.
bool latest(Snapshot *out);

// conf gun_panel_back=<m back along the barrel from the muzzle> (default
// 0.25, -0.3..1.0), gun_panel_side=<m toward the player's body> (default
// 0.07, -0.3..0.3), gun_panel_up=<m along the gun's up> (default 0, -0.3..0.3).
bool set_back(const char *value);
bool set_side(const char *value);
bool set_up(const char *value);

// 10 s window report (render_dump's poller; logged by the update thread).
void report_window();

}  // namespace mc2vr::hand_panels
