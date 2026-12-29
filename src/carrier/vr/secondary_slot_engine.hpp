// The secondary slot, the engine reads and calls (internal to
// vr/secondary_slot*.cpp; docs/secondary_slot.md). The provider
// (secondary_slot.cpp) decides when; these read the
// engine's state (the owned secondaries, their links, the selection) and call
// the engine's own operations, each a named original or reimplementation:
// the dock rule (reimpl::Inventory_PlaceSecondary), the switch
// (reimpl::Inventory_SwitchSecondary), the detonation
// (reimpl/weapons/throwable_events.hpp). Links, poses and the by-hand throw
// are the body slots' (vr/body_slot.hpp). Update thread.
#pragma once

#include <cstddef>
#include <cstdint>

#include "game/weapons.hpp"

namespace mc2vr::secondary_slot::engine {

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

// The slot's cycle: the stock switch to the next secondary
// (reimpl::Inventory_SwitchSecondary(human, 0)), repeated (at most once per
// owned secondary) until the selection is available: the stock cycle doesn't
// skip unavailable ones. False if the first switch was refused. Logs.
bool cycle(uint32_t human, const char *why, uint32_t *from, uint32_t *to);

// The detonator from a tracked hand: Weapon_CanFire, Player_DetonateTrigger.
bool detonate(uint32_t human, uint32_t weapon, const char **why);

} // namespace mc2vr::secondary_slot::engine
