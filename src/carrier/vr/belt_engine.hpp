// VR belt items, the engine reads and calls (internal to vr/belt*.cpp;
// docs/belt.md). The provider (belt.cpp) decides when; these read the
// engine's state (the owned secondaries, their links, the selection) and call
// the engine's own operations, each a named original or reimplementation:
// the dock rule (reimpl::Inventory_PlaceSecondary), the switch
// (reimpl::Inventory_SwitchSecondary), the by-hand trigger and the
// throw / detonation steps (reimpl/weapons/weapon_trigger.hpp,
// throwable_events.hpp). Update thread.
#pragma once

#include <cstddef>
#include <cstdint>

#include "game/weapons.hpp"
#include "vr/vec_math.hpp"

namespace mc2vr::belt::engine {

inline constexpr int kMaxOwned = 16;

// An owned secondary (Equipment type 1; a temporary link only if kept: the
// detonator).
struct Item {
    uint32_t weapon;
    uint32_t dock;    // EquipmentLink +4: its dock while docked, else 0
    uint32_t parent;  // its physical link's parent hardpoint now (the dock, a palm, 0)
    bool available;   // reimpl::Secondary_Available
};
int secondaries(uint32_t human, Item *out, int max);

bool hidden(uint32_t weapon);
bool pose_of(uint32_t handle, math::Vec3 *pos);

// The physical link to the human's hardpoint `parent` (identity local).
void link_to(uint32_t human, uint32_t handle, uint32_t parent);
// The parent hardpoint of a handle's physical link to the human (0 = none).
uint32_t link_parent(uint32_t human, uint32_t handle);

// The inventory's secondary fields.
struct Selection {
    uint32_t selected, previous, previous_temp;  // inv +4, +0x10, +0x14
    uint32_t busy, projectile;                   // inv +0x20, +0x1c
    bool locked;                                 // inv flags 8
};
Selection selection(uint32_t human);

bool of_class(uint32_t weapon, game::WeaponClass c);
int weapon_class(uint32_t weapon);  // logs: WeaponClass, -1 = no RuntimeWeapon
int reserve(uint32_t weapon);
uint8_t link_flags(uint32_t human, uint32_t weapon);
uint32_t display_name(uint32_t weapon);  // localization hash, 0 = none
uint32_t last_projectile(uint32_t weapon);  // a thrown weapon's rw +0x20
bool available(uint32_t human, uint32_t weapon);  // reimpl::Secondary_Available
int targets(uint32_t human, uint32_t weapon);     // reimpl::Secondary_TriggerTargets (logs)

// Re-places a secondary by the dock rule (reimpl::Inventory_PlaceSecondary:
// docked if it's the selected, available one, else the stock no-slot
// state). Logs with why.
void place(uint32_t human, uint32_t weapon, const char *why);

// The belt's cycle: the stock switch to the next secondary
// (reimpl::Inventory_SwitchSecondary(human, 0)), repeated (at most once per
// owned secondary) until the selection is available: the stock cycle doesn't
// skip unavailable ones. False if the first switch was refused. Logs.
bool cycle(uint32_t human, const char *why, uint32_t *from, uint32_t *to);

// The throw's pull from a tracked hand: Weapon_CanFire,
// Weapon_PullTriggerByHand, Human_CreateExplosiveProp into `palm`. Returns
// the projectile (0: refused; why).
uint32_t begin_throw(uint32_t human, uint32_t weapon, uint32_t palm, const char **why);
// The throw's release from a tracked hand: Weapon_SetAimDir(dir),
// Weapon_ReleaseTriggerByHand(weapon, speed) (the release at once). speed <
// 0: a drop.
bool release_throw(uint32_t weapon, const math::Vec3 &dir, float speed);
// The detonator from a tracked hand: Weapon_CanFire, Player_DetonateTrigger.
bool detonate(uint32_t human, uint32_t weapon, const char **why);
// The game's throw (Player_ComputeThrowVelocity, reimplemented) from an aim
// direction (the VR hand's): the release direction and speed. player0_plus0
// gets the player's +0 (the speed's 1/7 rule; logs).
bool throw_velocity(uint32_t weapon, const math::Vec3 &aim, math::Vec3 *dir, float *speed, int *player0_plus0);
// The stock aim ray (player +0x13c), a fallback aim.
bool player_aim(math::Vec3 *dir);

} // namespace mc2vr::belt::engine
