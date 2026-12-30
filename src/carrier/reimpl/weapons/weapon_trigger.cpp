// Weapon_PullTrigger, Weapon_ReleaseTrigger — see weapon_trigger.hpp.

#include "reimpl/weapons/weapon_trigger.hpp"

#include "game/weapons.hpp"
#include "reimpl/weapons/inventory_common.hpp"
#include "reimpl/weapons/throwable_events.hpp"
#include "vr/weapons.hpp"

namespace mc2vr::reimpl {

using namespace game;
using namespace inventory;

namespace {

namespace inv_ = runtime_inventory;

constexpr uint32_t kEventTriggerRefused = 0x1958ad94u;  // inv flag 0x10
constexpr uint32_t kEventTriggerPulled = 0x3a0ab2efu;
constexpr uint32_t kEventTriggerReleased = 0x603e7b14u;
constexpr uint32_t kAnimEventReleasedAfterRefire = 0x169d67c0u;

RuntimeWeapon *runtime_weapon(uint32_t weapon)
{
    return reinterpret_cast<RuntimeWeapon *>(find(g_Store_RuntimeWeapon, weapon));
}

// Who pulls / releases: game code (the controller, AI, scripts, the engine's
// own releases) or a tracked hand (Weapon_PullTriggerByHand /
// Weapon_ReleaseTriggerByHand: the VR body slots).
enum class Source { kEngine, kHand };

// VR: a thrown weapon's release from a tracked hand, at the trigger's release
// instead of the throw animation's events: what releasegrenade does (the
// thrown branch of Weapon_FireShot: the held projectile unlinked at the
// hand's pose, launched at rw +0xc · +0x28; a speed < 0 drops it), then what
// entering the throw action state does (Human_EnterThrowState: rw +0x2c &=
// ~3, the TriggerTemplate equipped). Stock order: the trigger is released
// first, then the animation releases.
void release_from_hand(uint32_t weapon, RuntimeWeapon *rw)
{
    const uint32_t owner = rw->owner;
    Weapon_FireShot(weapon, rw, nullptr, nullptr);
    Human_EnterThrowState(owner, weapon);
}

} // namespace

bool Weapon_CanFire(uint32_t weapon)
{
    if (weapon == 0) return false;
    // A weapon with a linked sub-weapon answers for the sub-weapon.
    // (The original's gate loads this store from the runtime slot 0x024db1dc,
    // whose value is the sub-weapon link store.)
    const auto *sub_store = reinterpret_cast<const void *>(g_Store_WeaponSubLink);
    if (const uint8_t *sub = ComponentStore_FindData(sub_store, weapon)) {
        if (u32(sub, 4) != u32(sub, 8)) {
            const int index =
                PoseStore_HandleToSlot(reinterpret_cast<const void *>(g_Rel_RuntimePhysicalLink_ChildTable), -1, weapon);
            uint32_t handle = 0;
            if (index >= 0) {
                const int32_t row = g_Rel_RuntimePhysicalLink_ChildSlots::get()[index];
                handle = g_Rel_RuntimePhysicalLink_Parents::get()[row];
            }
            weapon = FUN_004d54b0(reinterpret_cast<const void *>(g_Rel_RuntimePhysicalLink), u32(sub, 4), handle);
        }
    }
    const RuntimeWeapon *rw = runtime_weapon(weapon);
    if (rw == nullptr) return false;
    switch (weapon_class(*rw)) {
    case WeaponClass::kGun:
        if (!(static_cast<float>(rw->clip) > 0.0f)) return false;
        if (rw->refire > 0.0f) return false;
        if (rw->flags32 & 0x20) return false;
        break;
    case WeaponClass::kThrown:
        if (!thrown_has_ammo(*rw, weapon)) return false;
        break;
    case WeaponClass::kTrigger:
        if (rw->owner == 0) return false;
        break;
    default:
        break;
    }
    if (const uint8_t *inv = find(g_Store_RuntimeInventory, rw->owner)) {
        const uint8_t flags = inv[inv_::kFlags];
        if ((flags & 8) || (flags & 4)) return false;
        const uint32_t busy = u32(inv, inv_::kBusyWeapon);
        // VR: the other hand's busy gun doesn't stop this one.
        if (busy != 0 && busy != weapon && !weapons::other_hand_busy(rw->owner, busy, weapon)) return false;
    }
    return true;
}

namespace {

bool pull(uint32_t weapon, uint32_t alt, Source source)
{
    RuntimeWeapon *rw = runtime_weapon(weapon);
    if (rw == nullptr || (rw->flags26 & 0x10) != 0) return false;
    const uint32_t owner = rw->owner;
    // Thrown and trigger weapons: the original, except a tracked hand's pull
    // (transcribed below).
    const bool by_hand = weapon_class(*rw) != WeaponClass::kGun && source == Source::kHand;
    if (weapon_class(*rw) != WeaponClass::kGun && !by_hand) return game::Weapon_PullTrigger(weapon, alt);
    // (The original loads the inventory store from the runtime slot 0x024ddbc8,
    // which SecuROM fills lazily — still 0 when our reimplementation runs
    // before the original ever has; live crash 2026-12-22. It's RuntimeInventory:
    // the fields read are its +0x20 busy weapon and +0x2c flags.)
    uint8_t *inv = ComponentStore_FindData(reinterpret_cast<const void *>(g_Store_RuntimeInventory), owner);
    bool set_busy = true;
    if (inv != nullptr) {
        const uint32_t busy = u32(inv, inv_::kBusyWeapon);
        if (busy != 0) {
            // VR: the other hand's busy gun doesn't block this one; inv +0x20
            // stays the other gun's. (Not for a hand's thrown / trigger
            // weapon: the throw needs inv +0x20, the original's rule.)
            if (by_hand || !weapons::other_hand_busy(owner, busy, weapon)) return false;
            set_busy = false;
        }
        const uint8_t flags = inv[inv_::kFlags];
        if ((flags & 4) || (flags & 8)) return false;
        if (flags & 0x10) {
            const uint32_t msg[4] = {weapon, kEventTriggerRefused, 0, owner};
            EventQueue16_Post(msg);
            return false;
        }
    }
    if (by_hand) {
        // Thrown: refused while its throw animation plays (+0x2c & 1). Both
        // classes need an owner. The original then requests the action state
        // (EventQueue12_Post {owner, GrabGrenade / AIGrabGrenade / 0x9332feb1
        // | TriggerDetonator, 0}); VR: not for a tracked hand: the hand is the
        // animation (its input spawns, releases or detonates, docs/body_slots.md).
        if (owner == 0) return false;
        if (weapon_class(*rw) == WeaponClass::kThrown &&
            (reinterpret_cast<const uint8_t *>(rw)[runtime_weapon::kThrowState] & 1))
            return false;
        rw->flags26 |= 0x10;
        if (inv != nullptr) u32(inv, inv_::kBusyWeapon) = weapon;
        const uint32_t msg[4] = {weapon, kEventTriggerPulled, 0, owner};
        EventQueue16_Post(msg);
        return true;
    }
    // The gun path.
    if (rw->flags32 & 8) return false;
    rw->flags32 |= 4;
    const uint8_t *wc = find(g_Store_WeaponComponent, weapon);
    if (wc != nullptr && (wc[weapon_component::kFlags] & 0x40) == 0) rw->flags32 &= 0xef;
    rw->flags26 |= 0x10;
    if (inv != nullptr && set_busy) u32(inv, inv_::kBusyWeapon) = weapon;
    const uint32_t msg[4] = {weapon, kEventTriggerPulled, 0, owner};
    EventQueue16_Post(msg);
    return true;
}

bool release(uint32_t weapon, float a, uint32_t b, Source source)
{
    RuntimeWeapon *rw = runtime_weapon(weapon);
    if (rw == nullptr) return false;
    uint8_t *inv = find(g_Store_RuntimeInventory, rw->owner);
    // Whether this weapon is the busy one (the original refuses otherwise).
    bool busy_self = true;
    if (inv != nullptr) {
        if (u32(inv, inv_::kBusyWeapon) != weapon) {
            // VR: an in-hand gun that isn't inv +0x20 releases its own held
            // trigger (the original's refusal covers "nothing to release").
            if ((rw->flags26 & 0x10) == 0 || !weapons::held_in_hand(rw->owner, weapon)) return false;
            busy_self = false;
        }
        if (inv[inv_::kFlags] & 8) return false;
    }
    auto clear_busy = [&] {
        if (inv != nullptr && busy_self) u32(inv, inv_::kBusyWeapon) = 0;
    };
    auto *raw = reinterpret_cast<uint8_t *>(rw);
    bool throw_now = false;

    switch (weapon_class(*rw)) {
    case WeaponClass::kGun: {
        const uint8_t f = rw->flags32;
        if (f & 8) return false;
        const bool min_shot = (f & 4) != 0 || (rw->player != 0 && (f & 2) != 0 && (f & 1) == 0);
        if (min_shot) {
            // Release after the pending shot (a mounted gun frees the inventory first).
            if ((rw->flags26 & 0xc) != 0xc || inv == nullptr) {
                rw->flags32 = f | 8;
                break;
            }
            clear_busy();
        }
        if ((rw->flags32 & 1) == 0) clear_busy();
        if (rw->owner != 0 && !(0.0f < rw->refire)) {
            const uint32_t msg[3] = {rw->owner, kAnimEventReleasedAfterRefire, 0};
            EventQueue12_Post(msg);
        }
        if (uint8_t *wc = find(g_Store_WeaponComponent, weapon)) wc[0x52] = 0;
        rw->flags32 &= 0xfd;
        break;
    }
    case WeaponClass::kThrown: {
        if (rw->owner == 0) return false;
        *reinterpret_cast<float *>(raw + runtime_weapon::kThrowSpeed) = a;
        // VR: a tracked hand's release has no throw animation; with the
        // projectile spawned its release follows at once (below).
        throw_now = source == Source::kHand && (raw[runtime_weapon::kThrowState] & 2) != 0;
        if ((raw[runtime_weapon::kThrowState] & 2) && !throw_now) Weapon_BeginThrowAnim(rw->owner, rw, b);
        if ((raw[runtime_weapon::kThrowState] & 1) == 0) clear_busy();
        break;
    }
    case WeaponClass::kTrigger: {
        if (rw->owner == 0) return false;
        uint8_t *link = equipment_link(weapon, rw->owner);
        if (link != nullptr && (link[equipment_link::kFlags] & equipment_link::kKept))
            link[equipment_link::kFlags] |= equipment_link::kKeptDone;
        break;
    }
    default:
        break;
    }
    if (rw->flags26 & 0x10) {
        const uint32_t msg[4] = {weapon, kEventTriggerReleased, 0, rw->owner};
        EventQueue16_Post(msg);
    }
    rw->flags26 &= 0xef;
    rw->x20 = 0;
    // VR: the other hand's gun, still firing or reloading, becomes the busy one.
    if (inv != nullptr && busy_self && u32(inv, inv_::kBusyWeapon) == 0) weapons::on_busy_released(rw->owner, inv);
    if (throw_now) release_from_hand(weapon, rw);
    return true;
}

} // namespace

bool Weapon_PullTrigger(uint32_t weapon, uint32_t alt) { return pull(weapon, alt, Source::kEngine); }
bool Weapon_PullTriggerByHand(uint32_t weapon) { return pull(weapon, 0, Source::kHand); }
bool Weapon_ReleaseTrigger(uint32_t weapon, float a, uint32_t b) { return release(weapon, a, b, Source::kEngine); }
bool Weapon_ReleaseTriggerByHand(uint32_t weapon, float speed) { return release(weapon, speed, 0, Source::kHand); }

} // namespace mc2vr::reimpl
