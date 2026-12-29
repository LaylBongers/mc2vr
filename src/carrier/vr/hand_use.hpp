// What a VR hand does with the item it holds (docs/body_slots.md "Use" and
// "Release"): the hand record (weapons::held) names the item and where the
// hand took it from; the use follows the item's weapon class, the release its
// source. The body slots (vr/secondary_slot, vr/support_slot) call these for
// their items; a gun's release (stow, ammo, drop) is the weapons provider's
// own (it needs the zones). Update thread.
#pragma once

#include <cstdint>

#include "vr/body_slot.hpp"
#include "vr/interaction.hpp"
#include "vr/weapons.hpp"

namespace mc2vr::hand_use {

// What the use did (the provider's own follow-up and logs).
enum class Use {
    kNone,
    kPulled,     // a thrown item's projectile is in the palm (cooking)
    kThrown,     // ... and thrown on the trigger's release (the hand let go of it)
    kFired,      // a gun's trigger went to the per-hand trigger module
    kDetonated,  // a trigger item set off its charges
};

// The hand's trigger on what it holds, by its weapon class:
//   - thrown (grenade, C4, the smoke and beacon designators): the by-hand
//     throw (body_slot::Thrower): the press pulls the projectile into the
//     palm, the release throws it with the game's speed along the hand's aim;
//   - gun (the flare and laser designators): weapons::hand_trigger, fired
//     along the barrel;
//   - trigger: a secondary detonates (Player_DetonateTrigger); the satellite
//     designator does nothing yet (no satellite view in VR).
Use use(const interaction::Frame &f, int hand, uint32_t human, const weapons::Held &held,
        const interaction::HandInput &in, body_slot::Thrower &thrower);

// The hand lets go, by the item's source: a live projectile is dropped (the
// engine's speed < 0 release); otherwise a secondary goes back by the dock
// rule, a designator is removed (remove_designator). The hand record is
// cleared either way. Gun sources: nothing here (the weapons provider).
void release(const interaction::Frame &f, int hand, uint32_t human, const weapons::Held &held, const char *why,
             body_slot::Thrower &thrower);

// Airstrike.RemoveDesignator's work (LuaAirstrike_RemoveDesignator) on the
// VR player's designator, which is the stock switch-away cancel: with the
// inventory unlocked, a held trigger released, then Inventory_SwitchPrimary
// (human, 0), which destroys the temporary link. The hand record is cleared
// first, so a designator lingering through the switch's stow is in no hand.
// Nothing is paid; the support's entry stays. False if refused (logged).
bool remove_designator(const interaction::Frame &f, uint32_t human, uint32_t designator, const char *why);

} // namespace mc2vr::hand_use
