// The gun panels (docs/gun_panels.md): one in-world panel per held gun,
// showing that hand's widget render layer (vr/gui_layers.hpp: the texture
// "mc2vr_gun_left" / "mc2vr_gun_right"), e.g. the ammo counter. A normal
// scene mesh, depth-tested with the world (the translucent pass), not drawn
// on top.
//
//   - Spawned as the visible steering wheel is (vr/steering_wheel_object.hpp,
//     Junk.SpawnWithModel's recipe): template "Action Hijack Prop (Pistol)",
//     flagged dynamic, model relation = mc2vr_gun_panel_left / _right
//     (mc2vr.wad; an 8 x 4 cm quad facing model +Z, material PgDiffEmisFP
//     with the layer texture, alpha_blend + premultiplied).
//   - Attached to the gun as Object.Attach does: a RuntimePhysicalLink
//     record, parent hardpoint = the gun's muzzle (weapon component +0x34,
//     the point bullets are traced from), rewritten every frame before the
//     attachment pass. Local pose: in weapon space (barrel = the muzzle's +Z,
//     the forward axis Weapon_UpdateFire shoots along; up = weapon +Y; weapon
//     +X = the shooter's left: a right-handed frame), back along the barrel
//     by gun_panel_back, out toward the player's body by gun_panel_side (left
//     of a right-hand gun, right of a left-hand gun), up by gun_panel_up; the
//     panel faces back along the barrel, toward the shooter.
//   - Wanted while widget layers are active (the HMD in use) and the VR
//     player holds a visible VR slot gun in that hand. Removed (detached,
//     then Object_DestroyPickup) when the gun leaves the hand (stow, drop,
//     swap, a scene) or the layers go inactive; one the engine removed itself
//     (teardown, a load) is only forgotten.
//   - Fatal: a wanted panel model that is in no mounted package (mc2vr.wad
//     missing or stale).
#pragma once

namespace mc2vr::gun_panels {

// Update thread, once per player-0 update, after the interaction stage
// (Player_FrameUpdate, before this frame's attachment pass).
void on_frame();

// conf gun_panel_back=<m back along the barrel from the muzzle> (default
// 0.25, -0.3..1.0), gun_panel_side=<m toward the player's body> (default
// 0.07, -0.3..0.3), gun_panel_up=<m along the gun's up> (default 0, -0.3..0.3).
bool set_back(const char *value);
bool set_side(const char *value);
bool set_up(const char *value);

// 10 s window report (render_dump's poller; logged by the update thread).
void report_window();

} // namespace mc2vr::gun_panels
