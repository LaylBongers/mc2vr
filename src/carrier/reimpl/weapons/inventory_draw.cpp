// Inventory_EquipWeapon, Inventory_DrawWeapon, Inventory_SetPrimaryInstant,
// Inventory_DrawPending — see inventory_draw.hpp.

#include "reimpl/weapons/inventory_draw.hpp"

#include "game/weapons.hpp"
#include "reimpl/weapons/inventory_common.hpp"
#include "reimpl/weapons/inventory_holster.hpp"
#include "vr/weapons.hpp"

namespace mc2vr::reimpl {

using namespace game;
using namespace inventory;

namespace {

namespace inv_ = runtime_inventory;

enum class Source { kEngine, kPlayer };

bool equip(uint32_t human, uint32_t weapon, uint8_t *link, Source source)
{
    uint8_t *inv = find(g_Store_RuntimeInventory, human);
    if (inv == nullptr || !ready(inv)) return false;
    const uint8_t *eq = find(g_Store_Equipment, weapon);
    switch (u32(eq, equipment::kType)) {
    case 0: {
        uint32_t &primary = u32(inv, inv_::kPrimary);
        // VR: only the player draws a VR slot gun; game code's equip of one
        // not in hand (the pickup commit) holsters it instead. A link already
        // flagged in hand (EquipmentLink_OnLoaded restoring a held gun) is
        // put back in the hand: restoring, not drawing.
        if (source == Source::kEngine && primary != weapon &&
            (link[equipment_link::kFlags] & equipment_link::kInHand) == 0 && weapons::slot_gun(human, eq, link)) {
            link[equipment_link::kFlags] &= ~equipment_link::kInHand;
            Inventory_AttachToHolster(weapon, human, link);
            weapons::on_engine_equip_holstered(human, weapon);
            return true;
        }
        if (primary != 0 && primary != weapon) {
            // The previous primary goes back to a holster (no animation).
            if (uint8_t *old = equipment_link(primary, human)) {
                old[equipment_link::kFlags] &= ~equipment_link::kInHand;
                u32(old, equipment_link::kHardpoint) = 0;
                Inventory_AttachToHolster(primary, human, old);
                u32(inv, inv_::kPrevPrimary) = primary;
            } else {
                primary = 0;
            }
        }
        primary = weapon;
        link[equipment_link::kFlags] |= equipment_link::kInHand;
        break;
    }
    case 1: {
        uint32_t &secondary = u32(inv, inv_::kSecondary);
        if (secondary != 0 && secondary != weapon) {
            // (The original looks up the primary's link here, inv +0.)
            if (uint8_t *old = equipment_link(u32(inv, inv_::kPrimary), human)) {
                old[equipment_link::kFlags] &= ~equipment_link::kInHand;
            }
        }
        if (link[equipment_link::kFlags] & equipment_link::kTemporary) u32(inv, inv_::kPrevTempSecondary) = secondary;
        else u32(inv, inv_::kPrevSecondary) = secondary;
        secondary = weapon;
        link[equipment_link::kFlags] |= equipment_link::kInHand;
        break;
    }
    default:
        break;
    }

    // The hand attach: the weapon's EquipLocal on the human's EquipRemote.
    const uint32_t parent = u32(eq, equipment::kRemoteHardpoint);
    Pose local{};
    pose_identity(local);
    if (parent != 0) {
        hardpoint_local(u32(eq, equipment::kLocalHardpoint), weapon, local);
        // VR: the player drawing a gun from an (invisible) slot shows it. The
        // original never draws a hidden gun (its draws follow the stock
        // visibility, which shows holstered guns), so it has no show here.
        if (source == Source::kPlayer) show(FUN_00649bf0(weapon));
    } else {
        touch_static_guard();
        hide(FUN_00649bf0(weapon));
    }
    if (void *actor = Physics_GetActor(weapon)) PhysicsActor_RemoveFromWorld(actor);
    u32(link, equipment_link::kHardpoint) = parent;
    set_physical_link(human, weapon, parent, local);
    Weapon_SetOwner(weapon, human);
    const uint32_t msg[4] = {weapon, kEventWeaponEquipped, 0, human};
    FUN_00520ef0(msg);
    return true;
}

} // namespace

bool Inventory_EquipWeapon(uint32_t human, uint32_t weapon, uint8_t *link)
{
    return equip(human, weapon, link, Source::kEngine);
}

bool Inventory_EquipWeaponByPlayer(uint32_t human, uint32_t weapon, uint8_t *link)
{
    return equip(human, weapon, link, Source::kPlayer);
}

void Inventory_DrawWeapon(uint32_t weapon, uint32_t human, bool attach)
{
    uint8_t *inv = find(g_Store_RuntimeInventory, human);
    if (inv == nullptr) return;
    // VR: the player draws its guns itself; a pending draw ends here.
    if (weapons::is_vr_player(human)) {
        inv[inv_::kFlags] &= 0xf9;
        return;
    }
    if (!ready(inv)) return;
    uint32_t &primary = u32(inv, inv_::kPrimary);
    uint32_t &previous = u32(inv, inv_::kPrevPrimary);
    if (weapon == 0) {
        weapon = primary;
        if (weapon == 0) weapon = Inventory_PickNextPrimary(human, 0, 1, previous);
        if (weapon == 0) weapon = previous;
        if (weapon == 0) weapon = Inventory_PickNextPrimary(human, 0, 0, primary);
        if (weapon == 0) return;
    }
    Inventory_PutInHand(weapon, human, attach);
    if (primary != weapon) {
        previous = primary;
        primary = weapon;
    }
    inv[inv_::kFlags] &= 0xfb;
}

void Inventory_SetPrimaryInstant(uint32_t human, uint32_t weapon)
{
    // VR: the given gun stays in its VR slot; the hand is the player's.
    if (weapons::is_vr_player(human)) return;
    uint8_t *inv = find(g_Store_RuntimeInventory, human);
    if (inv == nullptr || !ready(inv)) return;
    uint32_t &primary = u32(inv, inv_::kPrimary);
    if (primary == weapon) return;
    if (weapon == 0) {
        weapon = u32(inv, inv_::kPrevPrimary);
        if (weapon == 0) weapon = Inventory_PickNextPrimary(human, 0, 0, primary);
    }
    if (primary != 0) Inventory_OnHolsterDone(human, primary);
    if (weapon != 0) Inventory_DrawWeapon(weapon, human, true);
    primary = weapon;
}

bool Inventory_DrawPending(uint32_t human)
{
    uint8_t *inv = find(g_Store_RuntimeInventory, human);
    if (inv == nullptr) return false;
    // VR: refused before the equip action starts; the pending draw ends.
    if (weapons::is_vr_player(human)) {
        inv[inv_::kFlags] &= 0xf9;
        return false;
    }
    if (!ready(inv)) return false;
    uint32_t weapon = u32(inv, inv_::kPrevPrimary);
    if (weapon == 0) {
        weapon = Inventory_PickNextPrimary(human, 0, 0, u32(inv, inv_::kPrimary));
        if (weapon == 0) return false;
    }
    inv[inv_::kFlags] |= 4;
    bool attach = true;
    if (*FUN_00423f00(reinterpret_cast<const void *>(g_Rel_00df8990), human) != nullptr) {
        // The weapon's holster slot (by its link's +4) plays its equip action;
        // the hand attach follows from the animation (Inventory_ReattachHeldWeapons).
        const uint8_t *link = equipment_link(weapon, human);
        if (link == nullptr) return false;
        const uint8_t *slot = static_cast<const uint8_t *>(Relation_FindRecord(
            reinterpret_cast<const void *>(g_Rel_HolsterSlot), u32(link, equipment_link::kHardpoint), weapon));
        if (slot != nullptr) {
            const uint32_t action =
                u32(slot, thunk_FUN_02560ca0(human) ? holster_slot::kEquipRun : holster_slot::kEquipIdle);
            const uint32_t msg[3] = {human, action, 0};
            FUN_00423e50(msg);
            u32(inv, inv_::kNetAnimId) = action;
            attach = false;
            u32(inv, inv_::kPrevPrimary) = weapon;
        }
    }
    Inventory_DrawWeapon(weapon, human, attach);
    return true;
}

} // namespace mc2vr::reimpl
