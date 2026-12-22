// VR weapons (docs/weapons.md): weapons held in the tracked hand.
#pragma once

#include <cstdint>

namespace mc2vr::weapons {

// Weapon_UpdateFire, update thread: the weapon's owner holds it in a tracked
// hand, so the weapon aims along its own barrel. Its shot direction is the
// muzzle's forward axis, and it fires on the trigger without waiting for the
// stance-raise animation (the stance and aim-ready gates are for the stock
// upper-body aim, which the tracked body replaces).
bool barrel_aim(uint32_t owner);

// Update thread, before Player_FrameUpdate: the right hand's grip (hold).
// Pressing it with an empty hand grabs the nearest unowned gun within reach
// of the palm (the gun's hand hardpoint); releasing it drops the gun in hand.
void on_before_player_update();

// Update thread, after the animation, before the attachment pass: queues the
// tracked character, so its attached weapon follows the hand every frame
// (the stock queue follows the character's world pose only).
void on_before_attachments();

// 10 s window report.
void report_window();

} // namespace mc2vr::weapons
