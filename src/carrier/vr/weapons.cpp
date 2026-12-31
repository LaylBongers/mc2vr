// VR weapons, the engine inventory glue — see weapons.hpp and
// weapons_engine.hpp. The hands' interaction provider is weapons_provider.cpp.

#include "vr/weapons.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>

#include "game/animation.hpp"
#include "game/camera.hpp"
#include "game/player.hpp"
#include "game/vehicle.hpp"
#include "game/weapons.hpp"
#include "hooks/frame_tick.hpp"
#include "log.hpp"
#include "reimpl/weapons/inventory_draw.hpp"
#include "reimpl/weapons/inventory_holster_done.hpp"
#include "reimpl/weapons/weapon_trigger.hpp"
#include "vr/full_body.hpp"
#include "vr/hand_panels.hpp"
#include "vr/interaction.hpp"
#include "vr/pda_handheld.hpp"
#include "vr/render_size.hpp"
#include "vr/satellite_designator.hpp"
#include "vr/vec_math.hpp"
#include "vr/weapons_engine.hpp"

namespace mc2vr::weapons {

namespace engine {

WindowReport<Window> g_window;

} // namespace engine

namespace {

using namespace game;
using namespace engine;
using math::Vec3;

// The hand hardpoints (game::human_hardpoint): the right palm helper (bone
// 83, every gun's EquipRemote) and the left (bone 61), whose reference frame
// is the right one's mirror image, so the right hand's identity grip on bone
// 61 is the mirrored hold.
constexpr uint32_t kPalmHardpoint[kHands] = {human_hardpoint::kLeftPalm, human_hardpoint::kRightPalm};

// The VR record in the EquipmentLink's padding (game::equipment_link::kPadding,
// +9..+0xb, which the engine never initialises or reads): +9 bits 0-1 = slot
// (1, 2: the slot while holstered, the "taken from" tag while held), bits 2-3
// = what the hand took it as (kKindGun, kKindSecondary, kKindSupport), bit 4
// = held by a VR hand, bit 7 = that hand is the left; +0xa = u16 kSlotMagic.
// The magic keeps stale or garbage padding (a record rebuilt by FUN_00672fc0
// carries stack bytes there) from reading as a record.
constexpr uintptr_t kSlotByte = equipment_link::kPadding;
constexpr uintptr_t kSlotMagicOff = equipment_link::kPadding + 1;
constexpr uint16_t kSlotMagic = 0x5652;  // 'VR'
constexpr uint8_t kSlotBits = 0x03, kKindBits = 0x0c, kHeldBit = 0x10, kLeftBit = 0x80;
constexpr uint8_t kKindGun = 0x04, kKindSecondary = 0x08, kKindSupport = 0x0c;
constexpr int kMaxOwned = 16;

// Each hand's trigger (the stock controller's RT state, per hand; the edges
// are the interaction core's fire input).
struct Trigger {
    bool could_fire;  // the controller's +0x25: could fire while held (a dry click once it can't)
    uint32_t gun;     // the gun it last acted on
};
Trigger g_trigger[kHands] = {};

// The hand the next temporary equip of the VR player goes into (the support
// slot's grab, before its activation; -1 = none: the right, the stock hand).
int g_expected_temporary = -1;

// Entering cinematic mode (the script PlayerMode) empties the hands like Lua
// DisableWeapons does. Off until a live run shows whether the vehicle-hijack
// QTE enters it: its `script` camera class is built by the script PlayerMode
// and by one other, unidentified owner (docs/weapons.md#scenes), and
// vehicles must not take the guns. Until then entering it is logged with
// what it would do.
constexpr bool kCinematicModeEmptiesHand = false;

Window &w = g_window.w;

} // namespace

namespace engine {

uint8_t *find(uintptr_t store, uint32_t handle)
{
    return handle != 0 ? ComponentStore_FindData(reinterpret_cast<const void *>(store), handle) : nullptr;
}

unsigned long long frame() { return (unsigned long long)hooks::frame_count(); }

uint32_t vr_player()
{
    const uint8_t *player = Player_GetByIndex(0);
    return player != nullptr ? u32(player, player::kHuman) : 0;
}

// The VR player while its hands follow the controllers (the hand interactions).
uint32_t tracked_human()
{
    const uint32_t human = vr_player();
    return human != 0 && human == full_body::tracked_character() ? human : 0;
}

uint32_t ammo_type(uint32_t weapon)
{
    uint8_t *wpb = find(g_Store_WeaponProjectileBase, weapon);
    return wpb != nullptr ? u32(wpb, weapon_projectile_base::kAmmoTemplate) : 0;
}

uint8_t *equipment_link(uint32_t weapon, uint32_t human)
{
    return static_cast<uint8_t *>(
        Relation_FindRecord(reinterpret_cast<const void *>(g_Rel_RuntimeEquipmentLink), weapon, human));
}

bool hidden(uint32_t weapon)
{
    const uint8_t *rec = Object_GetSceneInstance(weapon);
    return rec != nullptr && (*reinterpret_cast<const uint16_t *>(rec + kInstanceFlags) & 1) != 0;
}

RuntimeWeapon *runtime_weapon(uint32_t weapon)
{
    return reinterpret_cast<RuntimeWeapon *>(find(g_Store_RuntimeWeapon, weapon));
}

// ---- the VR record -------------------------------------------------------------

bool has_record(const uint8_t *link) { return *reinterpret_cast<const uint16_t *>(link + kSlotMagicOff) == kSlotMagic; }

int recorded_slot(const uint8_t *link)
{
    if (!has_record(link)) return 0;
    const int slot = link[kSlotByte] & kSlotBits;
    return slot >= 1 && slot <= kSlots ? slot : 0;
}

void write_record(uint8_t *link, uint8_t byte)
{
    link[kSlotByte] = byte;
    *reinterpret_cast<uint16_t *>(link + kSlotMagicOff) = byte != 0 ? kSlotMagic : 0;
}

// The slot (holstered, or an explicit stow's target); the hand part cleared
// (not held).
void record_slot(uint8_t *link, int slot) { write_record(link, static_cast<uint8_t>(slot)); }

uint8_t record_byte(const uint8_t *link) { return link != nullptr && has_record(link) ? link[kSlotByte] : 0; }

bool in_hand(const uint8_t *link) { return (link[equipment_link::kFlags] & equipment_link::kInHand) != 0; }

// In VR slot `slot`: the slot recorded, in no holster (+4 = 0, the no-slot
// attach) and not in hand.
bool in_slot(const uint8_t *link, int slot)
{
    return recorded_slot(link) == slot && u32(link, equipment_link::kHardpoint) == 0 && !in_hand(link);
}

// Every weapon the human owns (its EquipmentLink records), the way
// LuaHuman_GetAllWeapons walks them; returns the count (at most max).
int owned_weapons(uint32_t human, uint32_t *out, int max)
{
    RelationIter it{};
    RelationIter_Begin(human, &it, reinterpret_cast<const void *>(g_Rel_RuntimeEquipmentLink), 0, 1);
    int n = 0;
    while (it.index >= 0) {
        if (n < max) out[n++] = RelationIter_Child(it);
        RelationIter_Next(&it);
    }
    RelationIter_End(it);
    return n;
}

// The gun in VR slot `slot` (1, 2) of the human, 0 = empty. except[0, n):
// guns that don't count (the ones being placed / returned).
uint32_t slot_weapon(uint32_t human, int slot, const uint32_t *except, int n_except)
{
    uint32_t owned[kMaxOwned];
    const int n = owned_weapons(human, owned, kMaxOwned);
    for (int k = 0; k < n && k < kMaxOwned; k++) {
        bool skip = false;
        for (int e = 0; e < n_except && !skip; e++) skip = owned[k] == except[e];
        if (skip) continue;
        const uint8_t *link = equipment_link(owned[k], human);
        if (link != nullptr && in_slot(link, slot)) return owned[k];
    }
    return 0;
}

uint32_t slot_weapon(uint32_t human, int slot, uint32_t except) { return slot_weapon(human, slot, &except, 1); }

// The hand record names a VR hand holding the weapon: its held bit, and for
// a gun the engine's in-hand flag too (the engine's holsters and unequips
// clear that one; the hand record goes with the next take or slot record).
bool record_held(const uint8_t *link)
{
    const uint8_t b = record_byte(link);
    if ((b & kHeldBit) == 0) return false;
    return (b & kKindBits) != kKindGun || in_hand(link);
}

// The VR player's in-hand VR slot guns, out[hand] (0 = empty hand): the guns
// the hand record names as held.
void hand_guns(uint32_t human, uint32_t out[kHands])
{
    out[0] = out[1] = 0;
    if (!is_vr_player(human)) return;
    for (int h = 0; h < kHands; h++) {
        const Held x = held(human, h);
        if (x.source == Source::kSlot1 || x.source == Source::kSlot2 || x.source == Source::kGround) out[h] = x.weapon;
    }
}

// The active weapon (inv +0) is a temporary weapon (an airstrike designator,
// held by the support slot's hand): its link, else nullptr.
const uint8_t *temporary_active_link(uint32_t human, const uint8_t *inv)
{
    const uint32_t active = u32(inv, runtime_inventory::kPrimary);
    const uint8_t *link = active != 0 ? equipment_link(active, human) : nullptr;
    return link != nullptr && (link[equipment_link::kFlags] & equipment_link::kTemporary) != 0 ? link : nullptr;
}

// ---- the return-to-slot rule (docs/weapons.md: VR slots) ----------------------

// Where an automatic return puts a gun: slot (1, 2; 0 = none) and the slot
// its link's tag names (0 = untagged).
struct SlotReturn {
    int slot;
    int own;
};

// Every automatic return of guns to the slots (the holster placement, a
// scene start, the save list), for the guns returned together, guns[0, n):
//   - a gun whose link carries a slot tag (the slot it was taken from, kept
//     while it's held) returns only to that slot, if it's free; else none
//     (it never takes the other slot);
//   - an untagged gun (grabbed from the ground) takes the first free slot
//     (1, then 2) that no tagged gun of the batch returns to; else none.
// Tagged guns are served first, so each returns to its own slot whatever
// the order; two guns tagged with the same slot: the first wins.
void return_slots(uint32_t human, const uint32_t *guns, int n, SlotReturn *out)
{
    bool taken[kSlots];
    for (int s = 0; s < kSlots; s++) taken[s] = slot_weapon(human, s + 1, guns, n) != 0;
    for (int i = 0; i < n; i++) {
        const uint8_t *link = equipment_link(guns[i], human);
        out[i] = {0, link != nullptr ? recorded_slot(link) : 0};
        if (out[i].own != 0 && !taken[out[i].own - 1]) {
            out[i].slot = out[i].own;
            taken[out[i].own - 1] = true;
        }
    }
    for (int i = 0; i < n; i++) {
        for (int s = 0; s < kSlots && out[i].own == 0 && out[i].slot == 0; s++) {
            if (!taken[s]) {
                out[i].slot = s + 1;
                taken[s] = true;
            }
        }
    }
}

SlotReturn return_slot(uint32_t human, uint32_t weapon)
{
    SlotReturn r;
    return_slots(human, &weapon, 1, &r);
    return r;
}

// The rule that applied, for the logs: "own slot N", "own slot N taken",
// "first free N", "no free slot".
const char *return_rule(const SlotReturn &r, char *buf, size_t n)
{
    if (r.own != 0) snprintf(buf, n, r.slot != 0 ? "own slot %d" : "own slot %d taken", r.own);
    else if (r.slot != 0) snprintf(buf, n, "first free %d", r.slot);
    else snprintf(buf, n, "no free slot");
    return buf;
}

// The human's VR inventory: the hands, the active and busy guns, the slots,
// and the slot guns in none of them (no free slot: hidden, unreachable).
struct Contents {
    uint32_t hand[kHands];
    uint32_t active, busy;
    uint32_t slot[kSlots];
    int unslotted;
    uint32_t first_unslotted;
};

Contents contents(uint32_t human, const uint8_t *inv)
{
    Contents c{};
    c.active = u32(inv, runtime_inventory::kPrimary);
    c.busy = u32(inv, runtime_inventory::kBusyWeapon);
    uint32_t owned[kMaxOwned];
    const int n = owned_weapons(human, owned, kMaxOwned);
    for (int k = 0; k < n && k < kMaxOwned; k++) {
        const uint32_t weapon = owned[k];
        const uint8_t *link = equipment_link(weapon, human);
        if (link == nullptr) continue;
        const bool gun = slot_gun(human, find(g_Store_Equipment, weapon), link);
        if (in_hand(link)) {
            if (gun && c.hand[link_hand(link)] == 0) c.hand[link_hand(link)] = weapon;
            continue;
        }
        bool placed = false;
        for (int i = 0; i < kSlots; i++) {
            if (c.slot[i] == 0 && in_slot(link, i + 1)) {
                c.slot[i] = weapon;
                placed = true;
                break;
            }
        }
        if (!placed && gun) {
            if (c.unslotted++ == 0) c.first_unslotted = weapon;
        }
    }
    return c;
}

// After the engine took a gun out of the inventory (Inventory_DropWeapon /
// Inventory_DetachWeapon clear inv +0 and +0x20 when it's that gun): the
// other hand's gun becomes the active gun, and the busy one if it still fires
// or reloads (the same rule as the reimplemented Inventory_OnHolsterDone and
// Weapon_ReleaseTrigger).
void reelect(uint32_t human, uint8_t *inv, uint32_t removed, const char *why)
{
    uint32_t &active = u32(inv, runtime_inventory::kPrimary);
    if (active == 0) {
        active = other_hand_gun(human, removed);
        if (active != 0) on_active_changed(human, removed, active, why);
    }
    if (u32(inv, runtime_inventory::kBusyWeapon) == 0) on_busy_released(human, inv);
}

// ---- the hand actions' engine calls -------------------------------------------

// Stow: the gun's link names the zone's slot, then the engine's instant
// unequip (Inventory_OnHolsterDone -> Inventory_Unequip, no animation, no
// picker), whose holster placement puts it there; the other hand's gun (if
// any) becomes the active one.
bool stow(uint32_t human, uint8_t *inv, int slot, uint32_t weapon, int hand)
{
    uint8_t *link = equipment_link(weapon, human);
    if (link == nullptr) return false;
    record_slot(link, slot);
    reimpl::Inventory_OnHolsterDone(human, weapon);
    if (in_hand(link)) {
        // Still in hand: refused (locked, or this gun busy and not reloading);
        // the hand record goes back on.
        take_in_hand(human, link, hand, slot == 1 ? Source::kSlot1 : Source::kSlot2);
        w.refused++;
        MC2VR_LOG("weapons: %s stow %08X into slot %d refused by the unequip (inv flags %02X busy %08X)",
                  kHandName[hand], weapon, slot, inv[runtime_inventory::kFlags],
                  u32(inv, runtime_inventory::kBusyWeapon));
        return false;
    }
    w.stows[hand]++;
    MC2VR_LOG("weapons: %s stowed %08X: slot %d holds %08X, hidden %d, active %08X | frame %llu", kHandName[hand],
              weapon, slot, slot_weapon(human, slot), hidden(weapon) ? 1 : 0, u32(inv, runtime_inventory::kPrimary),
              frame());
    return true;
}

// Same-type stow: the held gun's ammo goes to the slotted gun, the held gun
// is consumed. Magazines = its reserve + its clip when full (a partial clip
// is dropped, docs/weapons.md).
bool add_ammo(uint32_t human, uint8_t *inv, uint32_t held, int slot, uint32_t slotted, int hand)
{
    const auto *rw = runtime_weapon(held);
    const uint8_t *wpb = find(g_Store_WeaponProjectileBase, held);
    auto *srw = runtime_weapon(slotted);
    if (rw == nullptr || wpb == nullptr || srw == nullptr) return false;
    const uint16_t max_clip = *reinterpret_cast<const uint16_t *>(wpb + weapon_projectile_base::kMaxClip);
    const int magazines = rw->reserve + (rw->clip == max_clip ? 1 : 0);
    const unsigned clip = rw->clip, reserve = rw->reserve, before = srw->reserve;
    if (!Inventory_DetachWeapon(held, human)) {
        w.refused++;
        MC2VR_LOG("weapons: %s ammo add %08X -> slot %d refused by the detach", kHandName[hand], held, slot);
        return false;
    }
    if (magazines > 0) Weapon_AddAmmo(slotted, magazines);
    Object_DestroyPickup(held);
    w.ammo_adds++;
    MC2VR_LOG("weapons: %s ammo add %08X (clip %u/%u reserve %u -> %d magazines) into slot %d %08X: reserve %u -> "
              "%u, %08X destroyed | frame %llu",
              kHandName[hand], held, clip, max_clip, reserve, magazines, slot, slotted, before, srw->reserve, held,
              frame());
    reelect(human, inv, held, "ammo add");
    return true;
}

// The player's equip into a hand (the stock equip, reimpl/weapons/inventory_draw.hpp).
bool equip(uint32_t human, uint8_t *inv, uint32_t weapon, int hand, const char *what)
{
    uint8_t *link = equipment_link(weapon, human);
    if (link == nullptr) {
        MC2VR_LOG("weapons: %s %s %08X: no EquipmentLink", kHandName[hand], what, weapon);
        return false;
    }
    if (!reimpl::Inventory_EquipWeaponByPlayer(human, weapon, link, hand)) {
        w.refused++;
        MC2VR_LOG("weapons: %s %s %08X refused by the equip (inv flags %02X busy %08X)", kHandName[hand], what, weapon,
                  inv[runtime_inventory::kFlags], u32(inv, runtime_inventory::kBusyWeapon));
        return false;
    }
    return true;
}

void draw(uint32_t human, uint8_t *inv, int slot, uint32_t weapon, int hand)
{
    if (!equip(human, inv, weapon, hand, "draw")) return;
    w.draws[hand]++;
    MC2VR_LOG("weapons: %s drew %08X from slot %d (hardpoint %08X) | frame %llu", kHandName[hand], weapon, slot,
              kPalmHardpoint[hand], frame());
}

// The slot holding a gun of the held gun's type: the zone's own first.
int same_type_slot(uint32_t human, uint32_t held, int zone, uint32_t *slotted)
{
    const uint32_t type = ammo_type(held);
    if (type == 0) return 0;
    for (int k = 0; k < kSlots; k++) {
        const int slot = k == 0 ? zone : kSlots + 1 - zone;
        const uint32_t weapon = slot_weapon(human, slot);
        if (weapon != 0 && ammo_type(weapon) == type) {
            *slotted = weapon;
            return slot;
        }
    }
    return 0;
}

// An unowned primary gun on the ground (a grab candidate): from the player's
// nearby pickup candidates (the list the stock pickup prompt reads).
bool ground_gun(uint32_t h)
{
    const auto *rw = runtime_weapon(h);
    if (rw == nullptr || rw->owner != 0 || (rw->flags26 & 3) != 0) return false;  // owned, or not a gun
    uint8_t *eq = find(g_Store_Equipment, h);
    return eq != nullptr && u32(eq, equipment::kType) == 0;  // primaries
}

// A hardpoint of the gun in weapon space (Object_GetHardpointLocalMatrix).
bool hardpoint_local(uint32_t gun, uint32_t hash, Vec3 *out)
{
    alignas(16) float m[16];
    if (hash == 0 || Object_GetHardpointLocalMatrix(hash, gun, m) == 0) return false;
    *out = math::load3(&m[12]);
    return true;
}

uint32_t gun_template(uint32_t gun)
{
    const uint8_t *so = find(g_Store_SceneObject, gun);
    return so != nullptr ? u32(so, scene_object::kTemplate) : 0;
}

void grab(uint32_t human, uint8_t *inv, uint32_t weapon, int hand)
{
    // Off the dynamic-object sweep's list while it's ours (the drop marks it again).
    SceneObject_ClearDynamicFlagTree(weapon);
    Inventory_AddWeapon(weapon, human);
    if (!equip(human, inv, weapon, hand, "grab")) return;
    w.grabs[hand]++;
    MC2VR_LOG("weapons: %s grabbed %08X | frame %llu", kHandName[hand], weapon, frame());
}

void drop(uint32_t human, uint8_t *inv, uint32_t weapon, int hand)
{
    Inventory_DropWeapon(human, weapon);
    w.drops[hand]++;
    MC2VR_LOG("weapons: %s dropped %08X | frame %llu", kHandName[hand], weapon, frame());
    reelect(human, inv, weapon, "drop");
}

void release_trigger(uint32_t weapon)
{
    const auto *rw = runtime_weapon(weapon);
    if (rw != nullptr && (rw->flags26 & 0x10) != 0) {
        reimpl::Weapon_ReleaseTrigger(weapon, g_WeaponFloat_MinusOne::get(), 0);
    }
}

// A scene starts (on_weapons_disabled, on_cinematic_mode): the VR slot guns in
// both hands return to slots by the return rule (return_slots, as one batch:
// each tagged gun only to its own slot, an untagged one to the first free
// slot no tagged gun of the batch owns; the normal stow), the rest to the
// ground. Held triggers are released first (Weapon_ReleaseTrigger, as the
// stock switch does), since the unequip refuses while a gun is the busy
// weapon; if a stow is refused anyway, the gun is dropped (the detach clears
// the busy weapon): never left in a hand.
void empty_hands_for_scene(uint32_t human, const char *trigger)
{
    uint8_t *inv = find(g_Store_RuntimeInventory, human);
    if (inv == nullptr) return;
    uint32_t hands[kHands];
    hand_guns(human, hands);
    uint32_t guns[kHands];
    int hand_of[kHands];
    int n = 0;
    for (int h = kHands - 1; h >= 0; h--) {
        if (hands[h] != 0) {
            hand_of[n] = h;
            guns[n++] = hands[h];
        }
    }
    const uint32_t active = u32(inv, runtime_inventory::kPrimary);
    if (n == 0) {
        if (active != 0) {
            const uint8_t *link = equipment_link(active, human);
            MC2VR_LOG("weapons: scene start (%s): %08X in hand isn't a VR slot gun (link flags %02X), left to the "
                      "engine | frame %llu",
                      trigger, active, link != nullptr ? link[equipment_link::kFlags] : 0, frame());
        } else {
            MC2VR_LOG("weapons: scene start (%s): hands empty | frame %llu", trigger, frame());
        }
        return;
    }
    for (int i = 0; i < n; i++) release_trigger(guns[i]);
    SlotReturn r[kHands];
    return_slots(human, guns, n, r);
    for (int i = 0; i < n; i++) {
        char rule[32];
        return_rule(r[i], rule, sizeof rule);
        const int hand = hand_of[i];
        if (r[i].slot != 0 && stow(human, inv, r[i].slot, guns[i], hand)) {
            w.scene_stows++;
            MC2VR_LOG("weapons: scene start (%s): %s %s -> stowed %08X into slot %d | frame %llu", trigger,
                      kHandName[hand], rule, guns[i], r[i].slot, frame());
            continue;
        }
        drop(human, inv, guns[i], hand);
        w.scene_drops++;
        MC2VR_LOG("weapons: scene start (%s): %s %s -> dropped %08X%s, active %08X, visibility mode %u | frame %llu",
                  trigger, kHandName[hand], rule, guns[i], r[i].slot != 0 ? " (stow refused)" : "",
                  u32(inv, runtime_inventory::kPrimary), u32(inv, runtime_inventory::kVisibilityMode), frame());
    }
}

// The player is in cinematic mode (the script PlayerMode, player +0x1b4).
bool in_cinematic_mode(const uint8_t *player) { return player != nullptr && u32(player, player::kCinematicMode) != 0; }

// ---- the inventory log (vehicles, scripts, loads: docs/weapons.md OPEN) ------

struct InvLog {
    uint32_t human;
    Contents c;
    uint32_t visibility;  // inv +0x28
    uint8_t flags;        // inv +0x2c
    uint8_t hand_flags[kHands];  // the in-hand links' +8
    bool hand_hidden[kHands];
};
InvLog g_inv_log{};

void log_inventory(uint32_t human, const uint8_t *inv)
{
    InvLog now;
    std::memset(&now, 0, sizeof now);  // compared bytewise, padding included
    now.human = human;
    now.c = contents(human, inv);
    now.visibility = u32(inv, runtime_inventory::kVisibilityMode);
    now.flags = inv[runtime_inventory::kFlags];
    for (int h = 0; h < kHands; h++) {
        if (now.c.hand[h] == 0) continue;
        const uint8_t *link = equipment_link(now.c.hand[h], human);
        now.hand_flags[h] = link != nullptr ? link[equipment_link::kFlags] : 0;
        now.hand_hidden[h] = hidden(now.c.hand[h]);
    }
    if (std::memcmp(&now, &g_inv_log, sizeof now) == 0) return;
    g_inv_log = now;
    MC2VR_LOG("weapons: inventory of %08X: right %08X (link flags %02X hidden %d) | left %08X (link flags %02X hidden "
              "%d) | active %08X busy %08X | slot 1 %08X | slot 2 %08X | unslotted %d (%08X) | visibility mode %u, "
              "inv flags %02X | frame %llu",
              human, now.c.hand[kRightHand], now.hand_flags[kRightHand], now.hand_hidden[kRightHand] ? 1 : 0,
              now.c.hand[kLeftHand], now.hand_flags[kLeftHand], now.hand_hidden[kLeftHand] ? 1 : 0, now.c.active,
              now.c.busy, now.c.slot[0], now.c.slot[1], now.c.unslotted, now.c.first_unslotted, now.visibility,
              now.flags, frame());
}

// ---- the per-hand trigger (weapon_fire.md "Controller RT block") -------------

// The controller's stance raise: character command 3, extra 2 (raised).
void stance_raise(uint32_t human)
{
    struct {
        uint32_t human, id, f[3], extra;
    } cmd{human, 3, {}, 2};
    std::memcpy(cmd.f, reinterpret_cast<const void *>(g_StanceCommandFloats), sizeof cmd.f);
    CharCmdQueue_Post(&cmd);
}

// The controller's dry-fire event (radius 50, every frame the dry branch runs).
void dry_fire_event(uint32_t human, uint32_t weapon)
{
    alignas(4) uint8_t rec[0x30] = {};
    FUN_004f1260(Event_BuildRecord30(human, rec, kEventDryFireNoise, human, human, weapon, 0, 0, 0, 50.0f));
}

// The gun becomes the active one (inv +0): fired last. A temporary weapon
// (the designator in the other hand) keeps inv +0 (temporary_active).
void make_active(uint32_t human, uint8_t *inv, uint32_t weapon, const char *why)
{
    uint32_t &active = u32(inv, runtime_inventory::kPrimary);
    if (active == weapon) return;
    if (temporary_active_link(human, inv) != nullptr) {
        w.kept_temporary_active++;
        return;
    }
    const uint32_t from = active;
    active = weapon;
    on_active_changed(human, from, weapon, why);
}

// One hand's trigger held this frame, for its gun: the stock RT block's
// logic with the hand's own state (could_fire), calling the same engine
// functions; the reload is instant (Weapon_Reload bForce, docs/weapons.md).
void trigger_held(uint32_t human, uint8_t *inv, int hand, uint32_t gun, bool pressed)
{
    Trigger &t = g_trigger[hand];
    RuntimeWeapon *rw = runtime_weapon(gun);
    if (rw == nullptr) return;
    if (reimpl::Weapon_CanFire(gun)) {
        t.could_fire = true;
        if ((rw->flags26 & 3) == 0) {
            if (rw->flags32 & 1) {
                const uint32_t msg[3] = {human, kAnimEventFireWhileReloading, 0};
                EventQueue12_Post(msg);
            }
            stance_raise(human);
            if (pressed) return;  // the stock second-held-frame rule
        }
        if (reimpl::Weapon_PullTrigger(gun, 0)) {
            w.pulls[hand]++;
            make_active(human, inv, gun, "fired");
        }
    } else if (Weapon_CanReload(gun)) {
        const unsigned clip = rw->clip, reserve = rw->reserve;
        const bool ok = Weapon_Reload(gun, 1);
        w.reloads[hand]++;
        MC2VR_LOG("weapons: %s reload %08X (instant): clip %u reserve %u -> clip %u reserve %u%s | frame %llu",
                  kHandName[hand], gun, clip, reserve, rw->clip, rw->reserve, ok ? "" : " (refused)", frame());
    } else if (Weapon_IsOutOfAmmo(gun)) {
        if (pressed || t.could_fire) {
            t.could_fire = false;
            Weapon_DryFire(gun);
            w.dry_fires[hand]++;
            MC2VR_LOG("weapons: %s dry fire %08X (clip %u reserve %u) | frame %llu", kHandName[hand], gun, rw->clip,
                      rw->reserve, frame());
        }
        stance_raise(human);
        dry_fire_event(human, gun);
    }
}

void update_trigger(uint32_t human, uint8_t *inv, int hand, uint32_t gun, const interaction::Edge &fire)
{
    Trigger &t = g_trigger[hand];
    if (gun != t.gun) {
        // Another gun in this hand (or none): its trigger state starts afresh.
        t.gun = gun;
        t.could_fire = false;
    }
    if (gun == 0) return;
    if (fire.down && inv != nullptr) {
        w.trigger_frames[hand]++;
        trigger_held(human, inv, hand, gun, fire.pressed);
    } else if (fire.released) {
        reimpl::Weapon_ReleaseTrigger(gun, g_WeaponFloat_MinusOne::get(), 0);
    }
}

void reset_trigger(int hand) { g_trigger[hand] = Trigger{}; }

} // namespace engine

bool is_vr_player(uint32_t human) { return human != 0 && human == vr_player(); }

bool slot_gun(uint32_t human, const uint8_t *equipment, const uint8_t *link)
{
    return equipment != nullptr && link != nullptr && u32(equipment, equipment::kType) == 0 &&
           (link[equipment_link::kFlags] & equipment_link::kTemporary) == 0 && is_vr_player(human);
}

uint32_t stow_parent()
{
    static const uint32_t hash = bone_name_hash("Bone_Chest");
    return hash;
}

int link_slot(const uint8_t *link) { return link != nullptr ? recorded_slot(link) : 0; }

int link_hand(const uint8_t *link) { return (record_byte(link) & kLeftBit) != 0 ? kLeftHand : kRightHand; }

void take_in_hand(uint32_t human, uint8_t *link, int hand, Source source)
{
    if (!is_vr_player(human) || link == nullptr) return;
    // One item per hand: whatever the record named in that hand before is let go.
    uint32_t owned[kMaxOwned];
    const int n = owned_weapons(human, owned, kMaxOwned);
    for (int k = 0; k < n && k < kMaxOwned; k++) {
        uint8_t *other = equipment_link(owned[k], human);
        const uint8_t b = record_byte(other);
        if (other == link || (b & kHeldBit) == 0 || ((b & kLeftBit) != 0) != (hand == kLeftHand)) continue;
        write_record(other, static_cast<uint8_t>(b & kSlotBits));
    }
    const uint8_t kind = source == Source::kSecondary ? kKindSecondary
                         : source == Source::kSupport ? kKindSupport
                                                      : kKindGun;
    write_record(link, static_cast<uint8_t>((record_byte(link) & kSlotBits) | kind | kHeldBit |
                                            (hand == kLeftHand ? kLeftBit : 0)));
}

void take_in_hand(uint32_t human, uint32_t weapon, int hand, Source source)
{
    if (weapon != 0) take_in_hand(human, equipment_link(weapon, human), hand, source);
}

void let_go(uint32_t human, uint32_t weapon)
{
    uint8_t *link = weapon != 0 ? equipment_link(weapon, human) : nullptr;
    if (link == nullptr || (record_byte(link) & kHeldBit) == 0) return;
    write_record(link, static_cast<uint8_t>(record_byte(link) & kSlotBits));
}

Held held(uint32_t human, int hand)
{
    Held out;
    if (!is_vr_player(human) || hand < 0 || hand >= kHands) return out;
    uint32_t owned[kMaxOwned];
    const int n = owned_weapons(human, owned, kMaxOwned);
    for (int k = 0; k < n && k < kMaxOwned && out.weapon == 0; k++) {
        const uint8_t *link = equipment_link(owned[k], human);
        if (!record_held(link) || link_hand(link) != hand) continue;
        out.weapon = owned[k];
        const uint8_t b = record_byte(link);
        switch (b & kKindBits) {
        case kKindSecondary: out.source = Source::kSecondary; break;
        case kKindSupport: out.source = Source::kSupport; break;
        default: {
            const int slot = recorded_slot(link);
            out.source = slot == 1 ? Source::kSlot1 : slot == 2 ? Source::kSlot2 : Source::kGround;
            break;
        }
        }
    }
    // Its projectile in this hand: the held weapon is the busy one, with a
    // projectile spawned for its throw (inv +0x1c) and not yet released.
    const uint8_t *inv = out.weapon != 0 ? find(g_Store_RuntimeInventory, human) : nullptr;
    if (inv != nullptr && u32(inv, runtime_inventory::kBusyWeapon) == out.weapon)
        out.projectile = u32(inv, runtime_inventory::kHeldProjectile);
    return out;
}

void expect_temporary(uint32_t human, int hand)
{
    g_expected_temporary = is_vr_player(human) ? hand : -1;
}

int take_expected_temporary()
{
    const int hand = g_expected_temporary;
    g_expected_temporary = -1;
    return hand;
}

uint32_t hand_hardpoint(uint32_t human, const uint8_t *equipment, const uint8_t *link)
{
    // A VR hand's item: the palm the hand record names (the left palm helper
    // for the left hand; the right's is every gun's EquipRemote), also for a
    // designator without an EquipRemote (the thrown ones).
    // (Secondaries keep the stock rule: the dock rule places them, the
    // secondary slot links a held one to its palm.)
    if (is_vr_player(human) && (record_byte(link) & kHeldBit) != 0 && u32(equipment, equipment::kType) == 0)
        return kPalmHardpoint[link_hand(link)];
    return u32(equipment, equipment::kRemoteHardpoint);
}

uint32_t gun_in_hand(uint32_t human, int hand, uint32_t except)
{
    uint32_t hands[kHands];
    hand_guns(human, hands);
    return hands[hand] != except ? hands[hand] : 0;
}

bool held_in_hand(uint32_t human, uint32_t weapon)
{
    if (weapon == 0 || !is_vr_player(human)) return false;
    return record_held(equipment_link(weapon, human));
}

void hand_trigger(int hand, uint32_t gun, const interaction::Edge &fire)
{
    const uint32_t human = vr_player();
    update_trigger(human, find(g_Store_RuntimeInventory, human), hand, gun, fire);
}

bool hand_aimed(uint32_t gun)
{
    if (!render_size::hmd_in_use()) return false;
    const uint32_t human = vr_player();
    if (human == 0) return false;
    return game::Rider_GetSeat(human) == 0 || held_in_hand(human, gun);
}

bool hud_hand_guns(uint32_t owner, uint32_t out[kHands])
{
    out[kLeftHand] = out[kRightHand] = 0;
    if (!render_size::hmd_in_use() || owner == 0 || owner != vr_player()) return false;
    hand_guns(owner, out);
    return true;
}

uint32_t other_hand_gun(uint32_t human, uint32_t weapon)
{
    uint32_t hands[kHands];
    hand_guns(human, hands);
    for (int h = kHands - 1; h >= 0; h--) {
        if (hands[h] != 0 && hands[h] != weapon) return hands[h];
    }
    return 0;
}

bool other_hand_busy(uint32_t human, uint32_t busy, uint32_t affected)
{
    return busy != 0 && busy != affected && held_in_hand(human, busy);
}

void on_busy_released(uint32_t human, uint8_t *inv)
{
    if (!is_vr_player(human) || u32(inv, runtime_inventory::kBusyWeapon) != 0) return;
    for (int h = kHands - 1; h >= 0; h--) {
        const uint32_t weapon = held(human, h).weapon;
        const auto *rw = runtime_weapon(weapon);
        if (rw == nullptr || ((rw->flags26 & 0x10) == 0 && (rw->flags32 & 1) == 0)) continue;
        u32(inv, runtime_inventory::kBusyWeapon) = weapon;
        w.busy_handovers++;
        MC2VR_LOG("weapons: busy weapon -> %s %08X (trigger %d reloading %d) | frame %llu", kHandName[h], weapon,
                  (rw->flags26 & 0x10) ? 1 : 0, rw->flags32 & 1, frame());
        return;
    }
}

void on_active_changed(uint32_t human, uint32_t from, uint32_t to, const char *why)
{
    if (!is_vr_player(human)) return;
    w.active_changes++;
    const uint8_t *link = to != 0 ? equipment_link(to, human) : nullptr;
    MC2VR_LOG("weapons: active gun %08X -> %08X (%s%s) | frame %llu", from, to, why,
              to == 0 ? "" : link_hand(link) == kLeftHand ? ", left" : ", right", frame());
}

int place_in_slot(uint32_t human, uint32_t weapon, const uint8_t *equipment, uint8_t *link)
{
    if (!slot_gun(human, equipment, link)) return -1;
    const SlotReturn r = return_slot(human, weapon);
    char rule[32];
    record_slot(link, r.slot);
    w.placements[r.slot]++;
    MC2VR_LOG("weapons: holster %08X -> %s%d (%s) | frame %llu", weapon, r.slot != 0 ? "slot " : "no slot ", r.slot,
              return_rule(r, rule, sizeof rule), frame());
    return r.slot;
}

void on_engine_equip_holstered(uint32_t human, uint32_t weapon)
{
    w.engine_equips_holstered++;
    MC2VR_LOG("weapons: game code's equip of %08X (character %08X) holstered it instead: only the player draws",
              weapon, human);
}

bool barrel_aim(uint32_t owner)
{
    return owner != 0 && owner == full_body::tracked_character();
}

ScatterRange scatter_range(uint32_t gun, const void *record, ScatterRange normal, ScatterRange aim)
{
    enum Case { kNoGrip, kOneHand, kBothHands };
    TwoHandGrip grip{};
    const Case c = !has_two_hand_grip(gun)                      ? kNoGrip
                   : two_hand_grip(&grip) && grip.gun == gun ? kBothHands
                                                                : kOneHand;
    const ScatterRange aimed{std::fmin(normal.min, aim.min), std::fmin(normal.max, aim.max)};
    const ScatterRange r = c == kOneHand ? normal : aimed;
    static const void *s_record = nullptr;  // the last logged weapon type and case
    static Case s_case = kNoGrip;
    if (record != s_record || c != s_case) {
        s_record = record;
        s_case = c;
        static const char *const kNames[] = {"no front grip", "one hand", "front grip"};
        MC2VR_LOG("weapons: scatter range %.3g-%.3g deg (%s; normal %.3g-%.3g, aim mode %.3g-%.3g) gun %08X | frame %llu",
                  r.min, r.max, kNames[c], normal.min, normal.max, aim.min, aim.max, gun, frame());
    }
    return r;
}

void on_weapons_disabled(uint32_t human)
{
    const bool vr = is_vr_player(human);
    MC2VR_LOG("weapons: Lua DisableWeapons(%08X)%s | frame %llu", human, vr ? " (the VR player)" : "", frame());
    if (vr) empty_hands_for_scene(human, "Lua DisableWeapons");
}

void on_cinematic_mode(const uint8_t *player, bool enable, const char *site)
{
    if (player == nullptr) return;
    const bool local = player == Player_GetByIndex(0);
    const bool entering = enable && !in_cinematic_mode(player);
    MC2VR_LOG("weapons: Player_SetCinematicMode(%s) at %s, player %s (character %08X)%s | frame %llu",
              enable ? "on" : "off", site, local ? "0" : "other", u32(player, player::kHuman),
              enable && !entering ? ", already in it" : "", frame());
    if (!local || !entering) return;
    const uint32_t human = u32(player, player::kHuman);
    if (kCinematicModeEmptiesHand) {
        empty_hands_for_scene(human, "cinematic mode");
        return;
    }
    // Pending the live check (docs/weapons.md#scenes): what it would do.
    const uint8_t *inv = find(g_Store_RuntimeInventory, human);
    uint32_t hands[kHands];
    hand_guns(human, hands);
    uint32_t guns[kHands];
    int hand_of[kHands];
    int n = 0;
    for (int h = kHands - 1; h >= 0; h--) {
        if (hands[h] != 0) {
            hand_of[n] = h;
            guns[n++] = hands[h];
        }
    }
    SlotReturn r[kHands] = {};
    return_slots(human, guns, n, r);
    if (n == 0) MC2VR_LOG("weapons: cinematic mode entered (not acted on yet): hands empty");
    for (int i = 0; i < n; i++) {
        char rule[32];
        MC2VR_LOG("weapons: cinematic mode entered (not acted on yet): %s hand %08X would %s (%s), visibility mode %u, "
                  "inv flags %02X",
                  kHandName[hand_of[i]], guns[i],
                  r[i].slot == 1 ? "stow into slot 1" : r[i].slot == 2 ? "stow into slot 2" : "drop",
                  return_rule(r[i], rule, sizeof rule), inv != nullptr ? u32(inv, runtime_inventory::kVisibilityMode) : 0,
                  inv != nullptr ? inv[runtime_inventory::kFlags] : 0);
    }
}

bool on_list_primaries(uint32_t human, uint32_t *primaries, int n, int *in_hand)
{
    if (!is_vr_player(human)) return false;
    uint32_t slot[kSlots] = {slot_weapon(human, 1), slot_weapon(human, 2)};
    // Both held guns are saved where a batch return would put them (0 = lost).
    uint32_t hands[kHands];
    hand_guns(human, hands);
    uint32_t held[kHands];
    int n_held = 0;
    for (int h = kHands - 1; h >= 0; h--) {
        if (hands[h] != 0) held[n_held++] = hands[h];
    }
    SlotReturn to[kHands] = {};
    return_slots(human, held, n_held, to);
    for (int i = 0; i < n_held; i++) {
        if (to[i].slot != 0) slot[to[i].slot - 1] = held[i];
    }
    auto other = [&](uint32_t weapon) {
        return weapon != 0 && !slot_gun(human, find(g_Store_Equipment, weapon), equipment_link(weapon, human));
    };
    if (n > kMaxOwned) n = kMaxOwned;
    uint32_t out[kMaxOwned] = {};
    int k = 0;
    for (int i = 0; i < kSlots; i++) {
        if (slot[i] != 0 && k < n) out[k++] = slot[i];
    }
    int unslotted = 0;
    // The rest: weapons that aren't VR slot guns, the stock in-hand one first.
    if (*in_hand >= 0 && *in_hand < n && other(primaries[*in_hand]) && k < n) out[k++] = primaries[*in_hand];
    for (int i = 0; i < n; i++) {
        const uint32_t weapon = primaries[i];
        if (weapon == 0 || (i == *in_hand && other(weapon))) continue;
        if (other(weapon)) {
            if (k < n) out[k++] = weapon;
        } else if (weapon != slot[0] && weapon != slot[1] && weapon != hands[0] && weapon != hands[1]) {
            unslotted++;
        }
    }
    for (int i = 0; i < n; i++) primaries[i] = out[i];
    *in_hand = -1;
    char held_text[2][80] = {"-", "-"};
    for (int i = 0; i < n_held; i++) {
        char rule[32];
        snprintf(held_text[i], sizeof held_text[i], "%s %08X %s (%s)", link_hand(equipment_link(held[i], human)) ==
                 kLeftHand ? "left" : "right", held[i], to[i].slot == 1 ? "saved as slot 1" : to[i].slot == 2 ?
                 "saved as slot 2" : "left out", return_rule(to[i], rule, sizeof rule));
    }
    MC2VR_LOG("weapons: save list: slot 1 %08X, slot 2 %08X; held: %s; %s; %d unslotted left out; %d listed | frame "
              "%llu",
              slot[0], slot[1], held_text[0], held_text[1], unslotted, k, frame());
    return true;
}

bool picker_locked(uint32_t human)
{
    if (!is_vr_player(human)) return false;
    // A temporary weapon in hand (the designator) may be put away.
    const uint8_t *inv = find(g_Store_RuntimeInventory, human);
    return inv == nullptr || !temporary_active_link(human, inv);
}

bool on_context_offer(const uint8_t *player, int *id, uint32_t *target)
{
    const uint32_t human = *reinterpret_cast<const uint32_t *>(player + player::kHuman);
    const interaction::Result &r = interaction::result();
    if (human == 0 || !r.active || human != r.character) return false;
    // Vanilla's pickup goes straight into the inventory; VR grabs instead.
    if (*id != context_action::kPickupWeapon && *id != context_action::kTakeAmmo) return false;
    *id = 0;
    *target = 0;
    return true;
}

namespace {

// The VR player's aim ray source: -1 = the camera, else the hand whose gun.
struct AimRayState {
    int source = -1;
    uint32_t gun = 0;
    bool vr = false;     // this frame's call took the barrel
    float origin[3] = {};
};
AimRayState g_ray;

const char *ray_source_name(int source) { return source < 0 ? "camera" : kHandName[source]; }

}  // namespace

bool aim_ray(const uint8_t *player, bool riding, float origin[3], float dir[3])
{
    if (player == nullptr || player != Player_GetByIndex(0)) return false;
    g_ray.vr = false;
    const uint32_t human = tracked_human();
    int source = -1;
    uint32_t gun = 0;
    Pose pose{};
    if (human != 0 && human == u32(player, player::kHuman) && !riding && !in_cinematic_mode(player)) {
        const uint8_t *inv = find(g_Store_RuntimeInventory, human);
        const uint32_t active = inv != nullptr ? u32(inv, runtime_inventory::kPrimary) : 0;
        // The active weapon in a VR hand (a gun, or the support slot's
        // designator; a hidden gun is in no hand's view): its muzzle.
        const uint8_t *link = active != 0 ? equipment_link(active, human) : nullptr;
        const bool designator = link != nullptr && (link[equipment_link::kFlags] & equipment_link::kTemporary) != 0;
        if (held_in_hand(human, active) && (designator || !hidden(active)) &&
            Weapon_GetMuzzlePose(nullptr, &pose, active, 0) != 0) {
            gun = active;
            source = link_hand(link);
        }
    }
    if (source != g_ray.source || gun != g_ray.gun) {
        MC2VR_LOG("weapons: aim ray from %s -> %s%s (gun %08X)%s | frame %llu", ray_source_name(g_ray.source),
                  ray_source_name(source), source >= 0 ? " gun's muzzle" : "", gun,
                  source < 0 && human == 0 ? ", body not tracked" : riding ? ", riding" : "", frame());
        g_ray.source = source;
        g_ray.gun = gun;
    }
    if (source < 0) {
        if (human != 0) w.ray_head_frames++;
        return false;
    }
    float fwd[3];
    Pose_Forward(fwd, &pose);
    for (int i = 0; i < 3; i++) {
        origin[i] = pose.pos[i];
        dir[i] = fwd[i];
        g_ray.origin[i] = pose.pos[i];
    }
    g_ray.vr = true;
    w.ray_frames[source]++;
    return true;
}

void on_aim_ray(const uint8_t *player, const float *aim_point)
{
    if (!g_ray.vr || aim_point == nullptr || player != Player_GetByIndex(0)) return;
    const float dx = aim_point[0] - g_ray.origin[0], dy = aim_point[1] - g_ray.origin[1],
                dz = aim_point[2] - g_ray.origin[2];
    const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (w.ray_dist_n == 0 || d < w.ray_dist_min) w.ray_dist_min = d;
    if (d > w.ray_dist_max) w.ray_dist_max = d;
    w.ray_dist_sum += d;
    w.ray_dist_n++;
}

namespace {
void log_window(const Window &s);
}

void on_before_attachments()
{
    {
        Window s;
        if (g_window.take(&s)) log_window(s);
    }
    hand_panels::on_before_attachments();
    pda_handheld::on_before_attachments();
    satellite_designator::on_before_attachments();
    const uint32_t human = tracked_human();
    if (human == 0) return;
    Pose pose{};
    if (!PoseStore_GetPoseByHandle(human, &pose)) return;
    AttachSys_QueueRoot(&pose, human);
    w.queued++;
}

void report_window() { g_window.request(); }

namespace {

// The window, logged from the frame tick (on_before_attachments).
void log_window(const Window &s)
{
    const uint32_t trig = s.trigger_frames[0] + s.trigger_frames[1];
    const uint32_t acts = s.grabs[0] + s.grabs[1] + s.drops[0] + s.drops[1] + s.stows[0] + s.stows[1] + s.draws[0] +
                          s.draws[1] + s.ammo_adds + s.refused;
    if (acts == 0 && trig == 0 && s.queued == 0 && s.placements[0] + s.placements[1] + s.placements[2] == 0 &&
        s.scene_stows + s.scene_drops == 0 && s.two_hand_frames == 0 &&
        s.ray_frames[0] + s.ray_frames[1] + s.ray_head_frames == 0)
        return;
    MC2VR_LOG("weapons: R/L grabs=%u/%u drops=%u/%u stows=%u/%u draws=%u/%u ammo adds=%u refused=%u | placements: slot "
              "1=%u slot 2=%u no slot=%u, game equips holstered=%u | attachment queued frames=%u",
              s.grabs[1], s.grabs[0], s.drops[1], s.drops[0], s.stows[1], s.stows[0], s.draws[1], s.draws[0],
              s.ammo_adds, s.refused, s.placements[1], s.placements[2], s.placements[0], s.engine_equips_holstered,
              s.queued);
    MC2VR_LOG("weapons: triggers R/L: held frames=%u/%u pulls=%u/%u reloads=%u/%u dry fires=%u/%u | active changes=%u "
              "busy handovers=%u kept temporary active=%u",
              s.trigger_frames[1], s.trigger_frames[0], s.pulls[1], s.pulls[0], s.reloads[1], s.reloads[0],
              s.dry_fires[1], s.dry_fires[0], s.active_changes, s.busy_handovers, s.kept_temporary_active);
    MC2VR_LOG("weapons: two-hand grips: starts by support hand R/L=%u/%u ends=%u held frames=%u%s",
              s.two_hand_starts[1], s.two_hand_starts[0], s.two_hand_ends, s.two_hand_frames,
              support_on() ? " (holding)" : "");
    MC2VR_LOG("weapons: aim ray frames: barrel R/L=%u/%u camera=%u | aim point dist avg %.1f min %.1f max %.1f m (%s)",
              s.ray_frames[1], s.ray_frames[0], s.ray_head_frames,
              s.ray_dist_n != 0 ? s.ray_dist_sum / (float)s.ray_dist_n : 0.0f, s.ray_dist_min, s.ray_dist_max,
              ray_source_name(g_ray.source));
    MC2VR_LOG("weapons: scene starts: stowed=%u dropped=%u | slot 1 %08X (a hand in zone %u frames) | slot 2 %08X "
              "(zone %u frames) | no tracked frame %u",
              s.scene_stows, s.scene_drops, g_inv_log.c.slot[0], s.zone_frames[0], g_inv_log.c.slot[1],
              s.zone_frames[1], s.no_stage);
}

} // namespace

bool temporary_active(uint32_t human, const uint8_t *inv)
{
    return is_vr_player(human) && inv != nullptr && temporary_active_link(human, inv) != nullptr;
}

} // namespace mc2vr::weapons
