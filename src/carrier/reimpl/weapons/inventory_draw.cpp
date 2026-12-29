// Inventory_EquipWeapon, Inventory_DrawWeapon, Inventory_SetPrimaryInstant,
// Inventory_DrawPending — see inventory_draw.hpp.

#include "reimpl/weapons/inventory_draw.hpp"

#include "game/weapons.hpp"
#include "reimpl/weapons/inventory_common.hpp"
#include "reimpl/weapons/inventory_holster.hpp"
#include "reimpl/weapons/inventory_holster_done.hpp"
#include "reimpl/weapons/inventory_secondary.hpp"
#include "vr/weapons.hpp"

namespace mc2vr::reimpl {

using namespace game;
using namespace inventory;

namespace {

namespace inv_ = runtime_inventory;

enum class Source { kEngine, kPlayer };

// hand: the VR player's hand (weapons::kLeftHand / kRightHand) for a VR slot
// gun; every other equip is the right hand (the stock hand hardpoint).
bool equip(uint32_t human, uint32_t weapon, uint8_t *link, Source source, int hand)
{
    uint8_t *inv = find(g_Store_RuntimeInventory, human);
    if (inv == nullptr) return false;
    const uint8_t *eq = find(g_Store_Equipment, weapon);
    // VR (two hands): a VR slot gun goes into one hand; the gun that hand
    // holds (if any) is the one displaced, the other hand's gun stays.
    const bool two_hands = u32(eq, equipment::kType) == 0 && weapons::slot_gun(human, eq, link);
    // VR: the VR player's designator (a temporary primary,
    // Inventory_EquipTemporaryWeapon's) goes into the hand the support slot
    // named before activating (weapons::expect_temporary; else the right, the
    // stock hand), displacing that hand's gun; the other hand's stays.
    const bool designator = u32(eq, equipment::kType) == 0 && weapons::is_vr_player(human) &&
                            (link[equipment_link::kFlags] & equipment_link::kTemporary) != 0;
    const bool vr_hand = two_hands || designator;
    uint32_t replaced = 0;  // the secondary this equip replaces (type 1)
    // (Engine equips: a link flagged in hand is restored to the hand its
    // record names, EquipmentLink_OnLoaded's re-equip after a load or a wake.)
    if (two_hands && source == Source::kEngine) hand = weapons::link_hand(link);
    if (designator) {
        hand = weapons::take_expected_temporary();
        if (hand < 0) hand = weapons::kRightHand;
    }
    const uint32_t displaced = vr_hand ? weapons::gun_in_hand(human, hand, weapon) : 0;
    if (!(vr_hand ? ready_for(inv, human, displaced) : ready(inv))) return false;
    switch (u32(eq, equipment::kType)) {
    case 0: {
        uint32_t &primary = u32(inv, inv_::kPrimary);
        // VR: only the player draws a VR slot gun; game code's equip of one
        // not in hand (the pickup commit) holsters it instead. A link already
        // flagged in hand (EquipmentLink_OnLoaded restoring a held gun) is
        // put back in the hand: restoring, not drawing.
        if (source == Source::kEngine && primary != weapon &&
            (link[equipment_link::kFlags] & equipment_link::kInHand) == 0 && two_hands) {
            link[equipment_link::kFlags] &= ~equipment_link::kInHand;
            Inventory_AttachToHolster(weapon, human, link);
            weapons::on_engine_equip_holstered(human, weapon);
            return true;
        }
        // The previous primary goes back to a holster (no animation). VR: the
        // gun in the same hand, not inv +0 (which may be the other hand's).
        const uint32_t previous = vr_hand ? displaced : primary;
        if (previous != 0 && previous != weapon) {
            if (uint8_t *old = equipment_link(previous, human)) {
                old[equipment_link::kFlags] &= ~equipment_link::kInHand;
                u32(old, equipment_link::kHardpoint) = 0;
                Inventory_AttachToHolster(previous, human, old);
                u32(inv, inv_::kPrevPrimary) = previous;
            } else if (!vr_hand) {
                primary = 0;
            }
        }
        // VR: the gun just put into a hand is the active one (inv +0), except
        // beside a temporary weapon (the designator, the stock controller's),
        // which keeps it.
        if (!two_hands || !weapons::temporary_active(human, inv)) {
            if (two_hands && primary != weapon) weapons::on_active_changed(human, primary, weapon, "equip");
            primary = weapon;
        }
        link[equipment_link::kFlags] |= equipment_link::kInHand;
        // VR: the hand record (before the attach, which reads it).
        if (two_hands) {
            const int slot = weapons::link_slot(link);
            weapons::take_in_hand(human, link, hand,
                                  slot == 1   ? weapons::Source::kSlot1
                                  : slot == 2 ? weapons::Source::kSlot2
                                              : weapons::Source::kGround);
        } else if (designator) {
            weapons::take_in_hand(human, link, hand, weapons::Source::kSupport);
        }
        break;
    }
    case 1: {
        uint32_t &secondary = u32(inv, inv_::kSecondary);
        replaced = secondary;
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

    // The hand attach: the weapon's EquipLocal on the human's EquipRemote
    // (VR: the hand the link names; the left palm for the left hand).
    const uint32_t parent = weapons::hand_hardpoint(human, eq, link);
    // The secondary slot (docs/secondary_slot.md): a secondary with no hand hardpoint (the
    // grenades, C4, the detonator: EquipRemote 0) isn't attached anywhere by
    // the stock equip, only hidden (the selection is what matters; the throw
    // spawns its own projectile). VR: it's placed by the dock rule instead
    // (Inventory_PlaceSecondary): the secondary it replaced leaves the one
    // dock, then this one takes it if available (else the stock no-slot
    // state, as before). A kept temporary (link flags 2 | 4: the detonator
    // Inventory_EquipTemporaryWeapon equips after a C4 throw) too; a plain
    // temporary keeps the stock attach (the holster placement would destroy
    // it).
    const uint8_t lf = link[equipment_link::kFlags];
    if (parent == 0 && u32(eq, equipment::kType) == 1 &&
        ((lf & equipment_link::kTemporary) == 0 || (lf & equipment_link::kKept) != 0)) {
        if (replaced != 0 && replaced != weapon) Inventory_PlaceSecondary(human, replaced);
        Inventory_PlaceSecondary(human, weapon);
        if (void *actor = Physics_GetActor(weapon)) PhysicsActor_RemoveFromWorld(actor);
        Weapon_SetOwner(weapon, human);
        const uint32_t msg[4] = {weapon, kEventWeaponEquipped, 0, human};
        EventQueue16_Post(msg);
        return true;
    }
    Pose local{};
    pose_identity(local);
    if (parent != 0) {
        hardpoint_local(u32(eq, equipment::kLocalHardpoint), weapon, local);
        // VR: the player drawing a gun from an (invisible) slot — or a
        // designator equipped into a VR hand — shows it. The original never
        // draws a hidden gun (its draws follow the stock visibility, which
        // shows holstered guns), so it has no show here.
        if (source == Source::kPlayer || designator) show(Object_GetSceneInstance(weapon));
    } else {
        touch_static_guard();
        hide(Object_GetSceneInstance(weapon));
    }
    if (void *actor = Physics_GetActor(weapon)) PhysicsActor_RemoveFromWorld(actor);
    u32(link, equipment_link::kHardpoint) = parent;
    set_physical_link(human, weapon, parent, local);
    Weapon_SetOwner(weapon, human);
    const uint32_t msg[4] = {weapon, kEventWeaponEquipped, 0, human};
    EventQueue16_Post(msg);
    return true;
}

} // namespace

bool Inventory_EquipWeapon(uint32_t human, uint32_t weapon, uint8_t *link)
{
    return equip(human, weapon, link, Source::kEngine, weapons::kRightHand);
}

bool Inventory_EquipWeaponByPlayer(uint32_t human, uint32_t weapon, uint8_t *link, int hand)
{
    return equip(human, weapon, link, Source::kPlayer, hand);
}

void Inventory_DrawWeapon(uint32_t weapon, uint32_t human, bool attach)
{
    uint8_t *inv = find(g_Store_RuntimeInventory, human);
    if (inv == nullptr) return;
    // VR: the player draws its guns itself; a pending draw ends here. If
    // inv +0 is now empty (e.g. Inventory_RemoveTemporaryWeapon destroyed a
    // thrown designator), re-elect the other hand's held gun as active.
    if (weapons::is_vr_player(human)) {
        inv[inv_::kFlags] &= 0xf9;
        uint32_t &primary = u32(inv, inv_::kPrimary);
        if (primary == 0) {
            if (const uint32_t other = weapons::other_hand_gun(human, 0)) {
                primary = other;
                weapons::on_active_changed(human, 0, other, "temporary removed");
            }
        }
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
    if (primary != 0) reimpl::Inventory_OnHolsterDone(human, primary);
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
    if (*Relation_GetRecordOrDefault(reinterpret_cast<const void *>(g_Rel_00df8990), human) != nullptr) {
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
            EventQueue12_Post(msg);
            u32(inv, inv_::kNetAnimId) = action;
            attach = false;
            u32(inv, inv_::kPrevPrimary) = weapon;
        }
    }
    Inventory_DrawWeapon(weapon, human, attach);
    return true;
}

bool Inventory_CanEquipTemporaryWeapon(uint32_t human)
{
    const uint8_t *inv = find(g_Store_RuntimeInventory, human);
    if (inv == nullptr || (inv[inv_::kFlags] & 8) != 0) return false;
    if (const uint32_t busy = u32(inv, inv_::kBusyWeapon)) {
        const auto *rw = reinterpret_cast<const RuntimeWeapon *>(find(g_Store_RuntimeWeapon, busy));
        if (rw == nullptr || (rw->flags26 & 3) != 0 || (rw->flags32 & 1) == 0) return false;
    }
    if ((inv[inv_::kFlags] & 6) != 0 || u32(inv, inv_::kNetAnimId) != 0) return false;
    const uint8_t *state = *Relation_GetRecordOrDefault(reinterpret_cast<const void *>(g_Rel_00df8990), human);
    if (state != nullptr) {
        const uint32_t s = *reinterpret_cast<const uint32_t *>(state + 8);
        if (s == 0x03caa640u || s == 0x3eb62604u || s == 0x9dfc6a70u) return false;
    }
    return true;
}

} // namespace mc2vr::reimpl
