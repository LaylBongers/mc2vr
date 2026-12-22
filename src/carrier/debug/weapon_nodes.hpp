// debug_weapon_nodes=on: a one-shot census of each gun template the VR
// player holds ("wnodes:" lines; docs/weapons.md "Two-handed grip",
// docs/reverse_engineering/weapon_attachment.md), to find the guns' off-hand
// (foregrip) point. Per template, once:
//   - the Equipment hardpoint fields (grip, hand, Offhand Local / Remote,
//     dual wield) and the muzzle, in weapon space;
//   - the support-grip rule's answer (weapons::offhand_point): FOUND or NOT
//     FOUND;
//   - every node the gun's hardpoint lookup can resolve: the skeleton's
//     bone-name map keys (with the bone's name string) and the PgHardpoints
//     set's records (hash, record index, parent), each with its weapon-space
//     position and forward axis (Object_GetHardpointLocalMatrix), a name when
//     the hash matches a candidate name, and "CANDIDATE" for nodes ahead of the
//     grip, at or below the grip -> muzzle line, near the centre plane
//     (where a foregrip sits);
//   - a summary line.
// Read-only (hardpoint getters and memory reads), update thread.
#pragma once

#include <cstdint>

namespace mc2vr::weapon_nodes {

// mc2vr.conf debug_weapon_nodes=on|off (default off). False on bad input.
bool set_enabled(const char *value);

// Debug tap (vr/weapons.cpp, update thread, every frame for each VR hand's
// gun): dumps the gun's template the first time it's seen.
void observe(uint32_t gun);

} // namespace mc2vr::weapon_nodes
