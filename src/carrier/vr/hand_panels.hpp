// In-world hand panels (docs/hand_panels.md): one in-world panel slot per hand,
// showing that hand's widget render layer (vr/gui_layers.hpp):
//   - kGun: "mc2vr_gun_left" / "mc2vr_gun_right" (8 x 4 cm quad), attached to
//     the held VR slot gun's muzzle hardpoint with a fixed weapon-space pose.
//   - kSecondary: "mc2vr_secondary" (8 x 4 cm quad), attached to the holding
//     hand's palm hardpoint (hidden while cooking a live projectile), rotated
//     every frame to billboard toward the viewer's head beside the palm.
//   - kSupport: "mc2vr_support" (16 x 8 cm quad), attached to the holding
//     hand's palm hardpoint while holding a support designator or display prop
//     (hidden while cooking a live projectile), rotated every frame to
//     billboard toward the viewer's head beside the palm.
//
// Normal scene meshes, depth-tested with the world (the translucent pass), not
// drawn on top. Two-phase update on the update thread:
//   - on_frame(): after the interaction stage; handles spawn, alive check,
//     despawn on kind/parent change or inactivity/cooking, writes
//     RuntimePhysicalLink for kGun, and writes an initial link on spawn for
//     kSecondary/kSupport so they never flash at origin.
//   - on_before_attachments(): after full_body::on_pose and before AttachSys;
//     computes this frame's exact head-facing billboard pose beside kPalm[hand]
//     for live kSecondary/kSupport panels for zero-lag tracking.
//
// Fatal: a wanted panel model that is in no mounted package (mc2vr.wad missing
// or stale).
#pragma once

namespace mc2vr::hand_panels {

// Update thread, once per player-0 update, after the interaction stage
// (interaction_game::on_player_update).
void on_frame();

// Update thread, after animation/full_body::on_pose and before AttachSys
// (weapons::on_before_attachments).
void on_before_attachments();

// conf gun_panel_back=<m back along the barrel from the muzzle> (default
// 0.25, -0.3..1.0), gun_panel_side=<m toward the player's body> (default
// 0.07, -0.3..0.3), gun_panel_up=<m along the gun's up> (default 0, -0.3..0.3).
bool set_back(const char *value);
bool set_side(const char *value);
bool set_up(const char *value);

// 10 s window report (render_dump's poller; logged by the update thread).
void report_window();

} // namespace mc2vr::hand_panels
