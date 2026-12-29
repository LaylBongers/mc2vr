// Inventory_AttachToHardpoint / Inventory_AttachToHolster — see inventory_holster.hpp.

#include "reimpl/weapons/inventory_holster.hpp"

#include "game/weapons.hpp"
#include "reimpl/weapons/inventory_common.hpp"
#include "reimpl/weapons/inventory_secondary.hpp"
#include "vr/weapons.hpp"

namespace mc2vr::reimpl {

using namespace game;
using namespace inventory;

namespace {

// VR: a stowed gun is invisible but stays an attached child of the character
// (linked to the chest bone at the bone's own position), so it moves,
// hibernates and survives the dynamic-object sweep with the character, as a
// stock holstered gun does. Its EquipmentLink hardpoint stays 0, so the
// per-frame visibility pass leaves it hidden; the stock holster code counts a
// slot occupied only by a child on that slot's own hardpoint, which the chest
// bone isn't. Physics stays out of the world (an owned gun's state).
void stow_vr_slot_gun(uint32_t human, uint32_t weapon)
{
    Pose local{};
    pose_identity(local);
    set_physical_link(human, weapon, weapons::stow_parent(), local);
    if (void *actor = Physics_GetActor(weapon)) PhysicsActor_RemoveFromWorld(actor);
    touch_static_guard();
    hide(Object_GetSceneInstance(weapon));
}

// VR (the secondary slot, docs/secondary_slot.md): a secondary takes a dock only while it's
// the selected, available one (Secondary_Docks); every other one gets the
// stock no-slot state, as if its template had no EquipmentDock.
bool undocked_secondary(uint32_t human, uint32_t weapon, const uint8_t *equipment)
{
    return equipment != nullptr && u32(equipment, equipment::kType) == 1 && !Secondary_Docks(human, weapon);
}

} // namespace

void Inventory_AttachToHardpoint(const uint8_t *equipment, uint32_t weapon, uint32_t human, uint8_t *link,
                                 bool holster_free, bool reholster)
{
    if (equipment == nullptr) equipment = find(g_Store_Equipment, weapon);
    if (link == nullptr) link = equipment_link(weapon, human);
    uint32_t &attached = u32(link, equipment_link::kHardpoint);
    if (link[equipment_link::kFlags] & equipment_link::kInHand) reholster = false;

    uint32_t parent = 0;
    uint32_t hash = 0;  // the weapon's hardpoint that goes on parent
    bool vr_slot = false;
    if (!holster_free && !reholster) {
        // The hand (VR: the hand the link names, weapons::hand_hardpoint).
        parent = weapons::hand_hardpoint(human, equipment, link);
        hash = u32(equipment, equipment::kLocalHardpoint);
    } else if (!(vr_slot = weapons::place_in_slot(human, weapon, equipment, link) >= 0) &&
               !undocked_secondary(human, weapon, equipment)) {
        // A holster slot: the one +4 names (bReholster), the first free one
        // (bHolsterFree, or bReholster with +4 = 0).
        const uint8_t *slot = nullptr;
        if (reholster && attached != 0) slot = Inventory_FindHolsterSlotByHardpoint(human, weapon, attached);
        if (holster_free || (reholster && attached == 0)) slot = Inventory_FindFreeHolsterSlot(weapon, human);
        if (slot != nullptr) {
            parent = u32(slot, holster_slot::kRemoteHardpoint);
            hash = u32(slot, holster_slot::kLocalHardpoint);
        }
    }
    // (VR: a VR slot gun takes the no-slot state, hardpoint 0 and hidden,
    // but stays linked to the character: stow_vr_slot_gun below.)

    Pose local{};
    if (hash == 0 || !hardpoint_local(hash, weapon, local)) pose_identity(local);
    attached = parent;
    if (vr_slot) {
        stow_vr_slot_gun(human, weapon);
        return;
    }
    set_physical_link(human, weapon, parent, local);
    touch_static_guard();
    uint8_t *instance = Object_GetSceneInstance(weapon);
    if (instance == nullptr) link[equipment_link::kFlags] |= equipment_link::kAttachPending;
    if (parent == 0) hide(instance);
}

bool Inventory_AttachToHolster(uint32_t weapon, uint32_t human, uint8_t *link)
{
    const uint8_t flags = link[equipment_link::kFlags];
    if ((flags & equipment_link::kTemporary) && !(flags & equipment_link::kKept)) {
        FUN_00528210(human, weapon);
        return true;
    }
    uint32_t &attached = u32(link, equipment_link::kHardpoint);
    const uint8_t *slot = nullptr;
    // VR: a VR slot gun goes to a VR slot, in the no-slot state but linked.
    if (weapons::place_in_slot(human, weapon, find(g_Store_Equipment, weapon), link) >= 0) {
        attached = 0;
        stow_vr_slot_gun(human, weapon);
        Weapon_SetOwner(weapon, human);
        return true;
    }
    // (VR: an undocked secondary, undocked_secondary: no slot.)
    if (!undocked_secondary(human, weapon, find(g_Store_Equipment, weapon))) {
        if (attached != 0) slot = Inventory_FindHolsterSlotByHardpoint(human, weapon, attached);
        if (slot == nullptr) slot = Inventory_FindFreeHolsterSlot(weapon, human);
    }

    uint32_t parent = 0;
    Pose local{};
    if (slot != nullptr) {
        parent = u32(slot, holster_slot::kRemoteHardpoint);
        const uint32_t hash = u32(slot, holster_slot::kLocalHardpoint);
        if (!hardpoint_local(hash, weapon, local)) pose_identity(local);
    } else {
        pose_identity(local);
        touch_static_guard();
        hide(Object_GetSceneInstance(weapon));
    }
    attached = parent;
    set_physical_link(human, weapon, parent, local);
    Weapon_SetOwner(weapon, human);
    return true;
}

} // namespace mc2vr::reimpl
