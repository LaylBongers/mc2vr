// What a VR hand does with the item it holds — see hand_use.hpp.

#include "vr/hand_use.hpp"

#include "game/weapons.hpp"
#include "log.hpp"
#include "reimpl/weapons/inventory_holster_done.hpp"
#include "reimpl/weapons/weapon_trigger.hpp"
#include "vr/satellite_designator.hpp"
#include "vr/secondary_slot_engine.hpp"

namespace mc2vr::hand_use {

namespace {

using namespace game;
using weapons::Source;

RuntimeWeapon *runtime_weapon(uint32_t weapon)
{
    return reinterpret_cast<RuntimeWeapon *>(
        ComponentStore_FindData(reinterpret_cast<const void *>(g_Store_RuntimeWeapon), weapon));
}

int class_of(uint32_t weapon)
{
    const RuntimeWeapon *rw = runtime_weapon(weapon);
    return rw != nullptr ? static_cast<int>(game::weapon_class(*rw)) : -1;
}

} // namespace

Use use(const interaction::Frame &f, int hand, uint32_t human, const weapons::Held &held,
        const interaction::HandInput &in, body_slot::Thrower &thrower)
{
    const uint32_t w = held.weapon;
    if (w == 0) return Use::kNone;
    switch (class_of(w)) {
    case static_cast<int>(WeaponClass::kThrown): {
        if (in.fire.pressed && held.projectile == 0) {
            const RuntimeWeapon *rw = runtime_weapon(w);
            const int reserve = rw != nullptr ? rw->reserve : -1;
            const bool available = held.source == Source::kSecondary ? secondary_slot::engine::available(human, w)
                                                                     : reserve > 0;
            return thrower.pull(f, hand, human, w, available, reserve) != 0 ? Use::kPulled : Use::kNone;
        }
        if (in.fire.released && held.projectile != 0) {
            thrower.throw_it(f, hand, human, w, held.projectile);
            weapons::let_go(human, w);
            return Use::kThrown;
        }
        return Use::kNone;
    }
    case static_cast<int>(WeaponClass::kGun):
        weapons::hand_trigger(hand, w, in.fire);
        return Use::kFired;
    case static_cast<int>(WeaponClass::kTrigger):
        if (!in.fire.pressed) return Use::kNone;
        if (held.source == Source::kSecondary) {
            const char *why = nullptr;
            const bool ok = secondary_slot::engine::detonate(human, w, &why);
            if (!ok) {
                MC2VR_LOG("hand_use: %s hand's detonator %08X: %s | frame %llu", interaction::hand_name(hand), w,
                          why != nullptr ? why : "?", (unsigned long long)f.number);
            }
            return ok ? Use::kDetonated : Use::kNone;
        }
        if (held.source == Source::kSupport) {
            if (satellite_designator::active()) return Use::kNone;
            RuntimeWeapon *const rw = runtime_weapon(w);
            if (rw == nullptr || !reimpl::Weapon_CanFire(w)) {
                MC2VR_LOG("hand_use: %s hand's trigger designator %08X: Weapon_CanFire refused | frame %llu",
                          interaction::hand_name(hand), w, (unsigned long long)f.number);
                return Use::kNone;
            }
            if (!reimpl::Weapon_PullTriggerByHand(w)) {
                MC2VR_LOG("hand_use: %s hand's trigger designator %08X: Weapon_PullTriggerByHand refused | frame %llu",
                          interaction::hand_name(hand), w, (unsigned long long)f.number);
                return Use::kNone;
            }
            const bool fired = Weapon_FireShot(w, rw, nullptr, nullptr);
            reimpl::Weapon_ReleaseTriggerByHand(w, g_WeaponFloat_MinusOne::get());
            if (uint8_t *const inv =
                    ComponentStore_FindData(reinterpret_cast<const void *>(g_Store_RuntimeInventory), human)) {
                auto &busy = *reinterpret_cast<uint32_t *>(inv + runtime_inventory::kBusyWeapon);
                if (busy == w) {
                    busy = 0;
                    weapons::on_busy_released(human, inv);
                }
            }
            MC2VR_LOG("hand_use: %s hand's trigger designator %08X: fired=%d | frame %llu",
                      interaction::hand_name(hand), w, fired ? 1 : 0, (unsigned long long)f.number);
            return fired ? Use::kDetonated : Use::kNone;
        }
        return Use::kNone;
    default:
        return Use::kNone;
    }
}

void release(const interaction::Frame &f, int hand, uint32_t human, const weapons::Held &held, const char *why,
             body_slot::Thrower &thrower)
{
    const uint32_t w = held.weapon;
    if (w == 0 || human == 0) return;
    if (held.projectile != 0) {
        thrower.drop(f, hand, w, held.projectile, why);
        weapons::let_go(human, w);
        return;
    }
    switch (held.source) {
    case Source::kSecondary:
        weapons::let_go(human, w);
        secondary_slot::engine::place(human, w, why);
        break;
    case Source::kSupport: remove_designator(f, human, w, why); break;
    default: break;  // a gun: the weapons provider's release
    }
}

bool remove_designator(const interaction::Frame &f, uint32_t human, uint32_t designator, const char *why)
{
    if (designator == 0 || human == 0) return false;
    const uint8_t *inv = ComponentStore_FindData(reinterpret_cast<const void *>(g_Store_RuntimeInventory), human);
    const bool locked = inv == nullptr || (inv[runtime_inventory::kFlags] & 8) != 0;
    if (locked) {
        MC2VR_LOG("hand_use: designator %08X remove (%s) REFUSED: the inventory is locked | frame %llu", designator, why,
                  (unsigned long long)f.number);
        return false;
    }
    const RuntimeWeapon *rw = runtime_weapon(designator);
    if (rw != nullptr && (rw->flags26 & 0x10) != 0)
        reimpl::Weapon_ReleaseTrigger(designator, g_WeaponFloat_MinusOne::get(), 0);
    reimpl::Inventory_OnHolsterDone(human, designator);
    const bool gone = Relation_FindRecord(reinterpret_cast<const void *>(g_Rel_RuntimeEquipmentLink), designator, human) == nullptr;
    if (gone) weapons::let_go(human, designator);
    const uint32_t active = *reinterpret_cast<const uint32_t *>(inv + runtime_inventory::kPrimary);
    MC2VR_LOG("hand_use: designator %08X removed (%s): %s; inv +0 now %08X | frame %llu", designator, why,
              gone ? "Inventory_OnHolsterDone ran" : "Inventory_OnHolsterDone REFUSED (busy)", active,
              (unsigned long long)f.number);
    return gone;
}

} // namespace mc2vr::hand_use
