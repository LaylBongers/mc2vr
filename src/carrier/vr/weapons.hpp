// VR weapons (docs/weapons.md): the policy the reimplemented weapon code asks.
#pragma once

#include <cstdint>

namespace mc2vr::weapons {

// Weapon_UpdateFire, update thread: the weapon's owner holds it in a tracked
// hand, so the weapon aims along its own barrel. Its shot direction is the
// muzzle's forward axis, and it fires on the trigger without waiting for the
// stance-raise animation (the stance and aim-ready gates are for the stock
// upper-body aim, which the tracked body replaces).
bool barrel_aim(uint32_t owner);

} // namespace mc2vr::weapons
