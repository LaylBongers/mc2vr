// VR weapons — see weapons.hpp.

#include "vr/weapons.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>

#include "debug/weapon_nodes.hpp"
#include "game/animation.hpp"
#include "game/camera.hpp"
#include "game/player.hpp"
#include "game/weapons.hpp"
#include "hooks/frame_tick.hpp"
#include "log.hpp"
#include "reimpl/weapons/inventory_draw.hpp"
#include "reimpl/weapons/inventory_holster_done.hpp"
#include "reimpl/weapons/weapon_trigger.hpp"
#include "vr/full_body.hpp"
#include "vr/interaction.hpp"
#include "vr/support_grip.hpp"
#include "vr/vec_math.hpp"

namespace mc2vr::weapons {

namespace {

using namespace game;
using math::Quat;
using math::Vec3;

constexpr int kHands = 2;               // tracking's indices: 0 left, 1 right (kLeftHand, kRightHand)
static_assert(kHands == interaction::kHands && kLeftHand == interaction::kLeft && kRightHand == interaction::kRight);
constexpr float kReach = 0.30f;         // m from the palm hardpoint to a gun's origin (its grip); doubled 2026-12-22 (comfort)
constexpr int kMaxNearby = 32;
// The hand hardpoints (game::human_hardpoint): the right palm helper (bone
// 83, every gun's EquipRemote) and the left (bone 61), whose reference frame
// is the right one's mirror image, so the right hand's identity grip on bone
// 61 is the mirrored hold.
constexpr uint32_t kPalmHardpoint[kHands] = {human_hardpoint::kLeftPalm, human_hardpoint::kRightPalm};

// The interactions (vr/interaction.hpp) this provider publishes and holds.
// Priorities: a hand at the other hand's barrel means the gun in front of it
// (support), then a slot draw, then the nearest ground gun.
enum Kind : uint16_t {
    kHeldGun = 1,  // hold: a VR slot gun in the hand
    kSupport,      // hold / interactable: the other hand's gun, gripped as its support hand
    kGroundGun,    // interactable: an unowned gun within reach (grab)
    kSlotGun,      // interactable: the gun in the slot whose zone the hand is in (draw)
    kStow,         // prompt: releasing stows into the zone's slot
    kAmmo,         // prompt: releasing adds the ammo to a same-type slotted gun
};
constexpr int kPrioritySupport = 30, kPrioritySlot = 20, kPriorityGround = 10;

// ---- VR slots (docs/weapons.md; comfort tuning OPEN) ------------------------
// Slot 1 over the right shoulder, slot 2 over the left.
constexpr int kSlots = 2;
// Zones (stow and draw alike, either hand) test that hand's tracked
// controller against the tracked head, in real (player) metres, in the head's
// yaw frame (right, up, back; STAGE): no character dimensions enter, so the
// playspace scale doesn't either. A hand is in a zone when it is
//   - no lower than kZoneBelowEyes under the HMD (roughly shoulder height),
//   - at least kZoneBehindEyes behind the HMD's eye plane (the vertical
//     plane through the HMD, across its yaw), and
//   - within kZoneReach of the HMD (a hand, not a tracking glitch);
// its side of the head's centre line picks the slot (right: slot 1).
constexpr float kZoneBelowEyes = 0.30f;
constexpr float kZoneBehindEyes = 0.0f;
constexpr float kZoneReach = 0.85f;

// The VR record in the EquipmentLink's padding (game::equipment_link::kPadding,
// +9..+0xb, which the engine never initialises or reads): +9 bits 0-1 = slot
// (1, 2: the slot while holstered, the "taken from" tag while held), bit 7 =
// held by the left hand; +0xa = u16 kSlotMagic. The magic keeps stale or
// garbage padding (a record rebuilt by FUN_00672fc0 carries stack bytes
// there) from reading as a record.
constexpr uintptr_t kSlotByte = equipment_link::kPadding;
constexpr uintptr_t kSlotMagicOff = equipment_link::kPadding + 1;
constexpr uint16_t kSlotMagic = 0x5652;  // 'VR'
constexpr uint8_t kSlotBits = 0x03, kLeftBit = 0x80;
constexpr int kMaxOwned = 16;

const char *const kHandName[kHands] = {"left", "right"};

// Each hand's trigger (the stock controller's RT state, per hand; the edges
// are the interaction core's fire action).
struct Trigger {
    bool could_fire;  // the controller's +0x25: could fire while held (a dry click once it can't)
    uint32_t gun;     // the gun it last acted on
};
Trigger g_trigger[kHands] = {};

// Entering cinematic mode (the script PlayerMode) empties the hands like Lua
// DisableWeapons does. Off until a live run shows whether the vehicle-hijack
// QTE enters it: its `script` camera class is built by the script PlayerMode
// and by one other, unidentified owner (docs/weapons.md#scenes), and
// vehicles must not take the guns. Until then entering it is logged with
// what it would do.
constexpr bool kCinematicModeEmptiesHand = false;

// Window stats (update thread), per hand where it applies.
struct Window {
    uint32_t grabs[kHands], drops[kHands];
    uint32_t stows[kHands], draws[kHands], ammo_adds, refused;
    uint32_t pulls[kHands], dry_fires[kHands], reloads[kHands], trigger_frames[kHands];
    uint32_t active_changes, busy_handovers;
    uint32_t scene_stows, scene_drops;
    uint32_t placements[kSlots + 1];  // VR placements into no slot, slot 1, slot 2
    uint32_t engine_equips_holstered;
    uint32_t zone_frames[kSlots], no_stage;
    uint32_t queued;
    uint32_t two_hand_starts[kHands], two_hand_ends, two_hand_frames;  // starts by support hand
    uint32_t ray_frames[kHands], ray_head_frames;  // the VR player's aim ray: from each hand's gun, the camera
    uint32_t ray_dist_n;
    float ray_dist_sum, ray_dist_min, ray_dist_max;  // origin -> aim point (m), barrel frames
};
Window w{};

// ---- two-handed grip (docs/weapons.md "Two-handed grip") -----------------------
// Where a support hand grips the other hand's gun: vr/support_grip.hpp (none
// for a one-handed class, else an off-hand point, else the barrel segment).
//
// The gun's class (Equipment +0x04): Lti_LazyNameHash of a category word.
// support_grip::kOneHandedClasses hashed once; and the words known or guessed,
// to name a class in the log (unknown ones are logged as hex).
struct ClassHashes {
    uint32_t h[sizeof support_grip::kOneHandedClasses / sizeof support_grip::kOneHandedClasses[0]];
    ClassHashes()
    {
        for (size_t i = 0; i < sizeof h / sizeof h[0]; i++) h[i] = bone_name_hash(support_grip::kOneHandedClasses[i]);
    }
};
const ClassHashes kOneHandedHashes;
constexpr const char *kClassWords[] = {
    "rifle", "rocket", "pistol", "smg", "shotgun", "sniper",
    "machinegun", "mg", "grenadelauncher", "launcher", "submachinegun", "handgun",
};

bool one_handed_class(uint32_t cls)
{
    for (const uint32_t h : kOneHandedHashes.h) {
        if (cls == h) return true;
    }
    return false;
}

// The class word, or its hash in hex (buf) when unknown.
const char *class_name(uint32_t cls, char *buf, size_t n)
{
    for (const char *word : kClassWords) {
        if (bone_name_hash(word) == cls) return word;
    }
    snprintf(buf, n, "unknown %08X", cls);
    return buf;
}

// The gun's off-hand point, by its hardpoint hash: the Equipment's Offhand
// Local (+0x14; 0 on every gun seen so far), else the first of these node
// names / hashes that resolves on the gun (Object_GetHardpointLocalMatrix).
// No constant off-hand hash exists in the code (the stock left hand follows
// its animated offset from the right hand, the "Hand Fixup" node,
// docs/reverse_engineering/weapon_attachment.md), so these are candidates:
// add the node debug_weapon_nodes reports at the foregrip as
// {"<label>", 0x<hash>}.
struct OffhandNode {
    const char *name;
    uint32_t hash;  // 0 = bone_name_hash(name)
};
constexpr OffhandNode kOffhandNodes[] = {
    {"Offhand", 0},          {"Hardpoint_Offhand", 0}, {"HP_Offhand", 0},  {"OffhandGrip", 0},
    {"Offhand_Grip", 0},     {"Foregrip", 0},          {"HP_Foregrip", 0}, {"Hardpoint_Foregrip", 0},
    {"Bone_Foregrip", 0},    {"LeftHand", 0},          {"Left_Hand", 0},   {"HP_LeftHand", 0},
    {"Hardpoint_LeftHand", 0}, {"SupportHand", 0},
};
// The support grip held: the support hand, the gun (in the other hand), the
// grab point (weapon space; fixed along the segment while held).
struct Support {
    bool on;
    int hand;
    uint32_t gun;
    Vec3 grab;
    unsigned long long since;
};
Support g_support{};

uint8_t *find(uintptr_t store, uint32_t handle)
{
    return handle != 0 ? ComponentStore_FindData(reinterpret_cast<const void *>(store), handle) : nullptr;
}

uint32_t u32(const uint8_t *p, uintptr_t off) { return *reinterpret_cast<const uint32_t *>(p + off); }
uint32_t &u32(uint8_t *p, uintptr_t off) { return *reinterpret_cast<uint32_t *>(p + off); }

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
    const uint8_t *rec = FUN_00649bf0(weapon);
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

// The slot (holstered, or an explicit stow's target); clears the hand bit.
void record_slot(uint8_t *link, int slot)
{
    link[kSlotByte] = static_cast<uint8_t>(slot);
    *reinterpret_cast<uint16_t *>(link + kSlotMagicOff) = slot != 0 ? kSlotMagic : 0;
}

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

uint32_t slot_weapon(uint32_t human, int slot, uint32_t except = 0) { return slot_weapon(human, slot, &except, 1); }

// The VR player's in-hand VR slot guns, out[hand] (0 = empty hand).
void hand_guns(uint32_t human, uint32_t out[kHands])
{
    out[0] = out[1] = 0;
    if (!is_vr_player(human)) return;
    uint32_t owned[kMaxOwned];
    const int n = owned_weapons(human, owned, kMaxOwned);
    for (int k = 0; k < n && k < kMaxOwned; k++) {
        const uint8_t *link = equipment_link(owned[k], human);
        if (link == nullptr || !in_hand(link) || !slot_gun(human, find(g_Store_Equipment, owned[k]), link)) continue;
        uint32_t &slot = out[link_hand(link)];
        if (slot == 0) slot = owned[k];
    }
}

// A temporary weapon (the airstrike designator) is in hand: the stock
// handles it, the VR hands leave it alone.
bool temporary_in_hand(uint32_t human, const uint8_t *inv)
{
    const uint32_t active = u32(inv, runtime_inventory::kPrimary);
    const uint8_t *link = active != 0 ? equipment_link(active, human) : nullptr;
    return link != nullptr && (link[equipment_link::kFlags] & equipment_link::kTemporary) != 0;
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

// ---- the hands -----------------------------------------------------------------

// The yaw part of a STAGE rotation (its twist about +Y).
Quat yaw_twist(Quat q)
{
    const float n = q.y * q.y + q.w * q.w;
    if (n < 1e-8f) return Quat{};
    const float k = 1.0f / std::sqrt(n);
    return {0.0f, q.y * k, 0.0f, q.w * k};
}

// A hand and its slot zone this frame (from the interaction frame).
struct HandView {
    int hand;
    bool palm_ok;  // the character's palm hardpoint (ground grabs: the gun lands on it)
    Vec3 palm;
    bool stage_ok;  // the tracked head and this hand's controller (the zones)
    Vec3 pos;       // the controller relative to the HMD in the head-yaw frame: x right, y up, z back (m)
    float dist;
    int zone;       // the slot (1, 2) whose zone the hand is in, 0 = none
};
HandView g_view[kHands] = {};  // this frame's, set in begin_frame

HandView read_view(const interaction::Frame &fr, int hand)
{
    HandView f{};
    f.hand = hand;
    f.palm_ok = fr.hand[hand].palm_ok;
    f.palm = fr.hand[hand].palm;
    if (!fr.grip_ok(hand)) return f;
    const Quat yaw = yaw_twist(math::normalized(fr.head.rot));
    f.stage_ok = true;
    f.pos = math::rotate(math::conj(yaw), fr.hand[hand].grip.pos - fr.head.pos);
    f.dist = math::length(f.pos);
    if (f.pos.y > -kZoneBelowEyes && f.pos.z > kZoneBehindEyes && f.dist < kZoneReach) {
        f.zone = f.pos.x >= 0.0f ? 1 : 2;
    }
    return f;
}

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
        // the hand bit goes back on.
        set_link_hand(link, hand);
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

// The gun's support geometry (vr/support_grip.hpp), cached for the last few
// guns; logged once per gun template.
const support_grip::Geometry &support_geometry(uint32_t gun)
{
    struct Entry {
        uint32_t gun;
        support_grip::Geometry g;
    };
    static Entry cache[4];
    static int next = 0;
    static uint32_t logged[32];
    static int n_logged = 0;
    for (const Entry &e : cache) {
        if (e.gun == gun) return e.g;
    }
    Vec3 point{}, muzzle{};
    const char *source = nullptr;
    const uint32_t point_hash = offhand_point(gun, &point.x, &source);
    const uint8_t *wc = find(g_Store_WeaponComponent, gun);
    const uint32_t muzzle_hash = wc != nullptr ? u32(wc, weapon_component::kMuzzleHash) : 0;
    const bool has_muzzle = hardpoint_local(gun, muzzle_hash, &muzzle);
    const uint8_t *eq = find(g_Store_Equipment, gun);
    const uint32_t cls = eq != nullptr ? u32(eq, equipment::kClass) : 0;
    const bool one_handed = one_handed_class(cls);
    Entry &e = cache[next];
    next = (next + 1) % 4;
    e = {gun, support_grip::classify(one_handed, point_hash != 0, point, has_muzzle, muzzle)};

    const uint32_t tmpl = gun_template(gun);
    bool seen = false;
    for (int i = 0; i < n_logged && !seen; i++) seen = logged[i] == tmpl;
    if (!seen) {
        if (n_logged < 32) logged[n_logged++] = tmpl;
        char pt[96] = "none";
        if (point_hash != 0)
            snprintf(pt, sizeof(pt), "%08X (%s) (%.3f %.3f %.3f)", point_hash, source, point.x, point.y, point.z);
        char hex[24];
        MC2VR_LOG("weapons: support grip of %08X (template %08X): class %s (%08X)%s: %s%s | off-hand point %s | muzzle "
                  "%08X%s (%.3f %.3f %.3f) %.3f m",
                  gun, tmpl, class_name(cls, hex, sizeof hex), cls, one_handed ? ", one-handed" : "",
                  support_grip::kind_name(e.g.kind), e.g.kind == support_grip::Kind::kNone ? ": no two-handed grip" : "",
                  pt, muzzle_hash, has_muzzle ? "" : " (unresolved)", muzzle.x, muzzle.y, muzzle.z,
                  math::length(muzzle));
    }
    return e.g;
}

// The support hand's palm against the gun's support geometry (weapon space).
struct SupportHit {
    support_grip::Hit h;
    support_grip::Kind kind;
    bool valid;  // measured (palm, geometry and gun pose known)
};
SupportHit support_hit(const HandView &f, uint32_t gun)
{
    SupportHit r{};
    if (!f.palm_ok || gun == 0) return r;
    const support_grip::Geometry &g = support_geometry(gun);
    r.kind = g.kind;
    if (g.kind == support_grip::Kind::kNone) return r;
    Pose pose{};
    if (!PoseStore_GetPoseByHandle(gun, &pose)) return r;
    const Quat q = math::normalized({pose.quat[0], pose.quat[1], pose.quat[2], pose.quat[3]});
    const Vec3 palm = math::rotate(math::conj(q), f.palm - math::load3(pose.pos));
    r.h = support_grip::hit(g, palm);
    r.valid = true;
    return r;
}

void start_support(const HandView &f, uint32_t gun, const SupportHit &hit)
{
    g_support = {true, f.hand, gun, hit.h.grab, frame()};
    w.two_hand_starts[f.hand]++;
    char where[64];
    if (hit.kind == support_grip::Kind::kSegment)
        snprintf(where, sizeof(where), "%.2f of grip->muzzle (%.2f..%.2f)", hit.h.t, support_grip::kSegmentStart,
                 support_grip::kSegmentEnd);
    else
        snprintf(where, sizeof(where), "fixed");
    MC2VR_LOG("weapons: two-hand grip start: %s hand supports the %s hand's %08X on its %s | grab point (%.3f %.3f "
              "%.3f) m weapon space, %s | palm %.3f m from it (reach %.2f) | frame %llu",
              kHandName[f.hand], kHandName[1 - f.hand], gun, support_grip::kind_name(hit.kind), hit.h.grab.x,
              hit.h.grab.y, hit.h.grab.z, where, hit.h.dist, hit.h.reach, frame());
}

void end_support(const char *why)
{
    if (!g_support.on) return;
    MC2VR_LOG("weapons: two-hand grip end (%s): %s hand off the %s hand's %08X after %llu frames | frame %llu", why,
              kHandName[g_support.hand], kHandName[1 - g_support.hand], g_support.gun, frame() - g_support.since,
              frame());
    g_support = Support{};
    w.two_hand_ends++;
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

void release_trigger(uint32_t weapon);

// Releasing a hand's gun: ammo add, stow, or drop. A held trigger is let go
// first (the hand let go of the gun; the stock switch does the same).
void release(uint32_t human, uint8_t *inv, const HandView &f, uint32_t held)
{
    release_trigger(held);
    if (f.zone != 0) {
        uint32_t slotted = 0;
        if (const int same = same_type_slot(human, held, f.zone, &slotted)) {
            if (add_ammo(human, inv, held, same, slotted, f.hand)) return;
        } else if (slot_weapon(human, f.zone) == 0) {
            if (stow(human, inv, f.zone, held, f.hand)) return;
        }
    }
    // Never left in an open hand: a refused ammo add / stow drops too.
    drop(human, inv, held, f.hand);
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

const char *zone_name(int zone) { return zone == 1 ? "slot 1 (right)" : zone == 2 ? "slot 2 (left)" : "none"; }

// The prompt's display text: literal words around the gun's name tag
// (docs/reverse_engineering/context_action.md: the expander copies text
// outside brackets verbatim and resolves a top-level [0x<hash>] name tag).
// False = no text (no prompt).
bool prompt_text(uint16_t kind, uint32_t target, char *out, size_t n)
{
    const char *verb = nullptr;
    switch (kind) {
    case kStow: verb = "Stow"; break;
    case kSlotGun: verb = "Draw"; break;
    case kGroundGun: verb = "Grab"; break;
    case kAmmo: snprintf(out, n, "%s", "Take ammo"); return true;
    default: return false;
    }
    const auto *rec = reinterpret_cast<const uint32_t *>(find(g_Store_DisplayName, target));
    if (rec != nullptr && *rec != 0) snprintf(out, n, "%s [0x%08X]", verb, *rec);
    else snprintf(out, n, "%s", verb);
    return true;
}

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

// The gun becomes the active one (inv +0): fired last.
void make_active(uint32_t human, uint8_t *inv, uint32_t weapon, const char *why)
{
    uint32_t &active = u32(inv, runtime_inventory::kPrimary);
    if (active == weapon) return;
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
                FUN_00423e50(msg);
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
    } else if (FUN_0051de40(gun)) {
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

// The hand's fire action (the core's edges; released while suspended) for
// the gun it holds; gun 0 = none (the state starts afresh).
void update_trigger(uint32_t human, uint8_t *inv, int hand, uint32_t gun, const interaction::Fire &fire)
{
    Trigger &t = g_trigger[hand];
    if (gun != t.gun) {
        // Another gun in this hand (or none): its trigger state starts afresh.
        t.gun = gun;
        t.could_fire = false;
    }
    if (gun == 0) return;
    if (fire.down) {
        w.trigger_frames[hand]++;
        trigger_held(human, inv, hand, gun, fire.pressed);
    } else if (fire.released) {
        reimpl::Weapon_ReleaseTrigger(gun, g_WeaponFloat_MinusOne::get(), 0);
    }
}

} // namespace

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

int link_hand(const uint8_t *link)
{
    return link != nullptr && has_record(link) && (link[kSlotByte] & kLeftBit) != 0 ? kLeftHand : kRightHand;
}

void set_link_hand(uint8_t *link, int hand)
{
    const uint8_t slot = has_record(link) ? static_cast<uint8_t>(link[kSlotByte] & kSlotBits) : 0;
    link[kSlotByte] = static_cast<uint8_t>(slot | (hand == kLeftHand ? kLeftBit : 0));
    *reinterpret_cast<uint16_t *>(link + kSlotMagicOff) = link[kSlotByte] != 0 ? kSlotMagic : 0;
}

uint32_t hand_hardpoint(uint32_t human, const uint8_t *equipment, const uint8_t *link)
{
    if (slot_gun(human, equipment, link) && link_hand(link) == kLeftHand) return kPalmHardpoint[kLeftHand];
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
    const uint8_t *link = equipment_link(weapon, human);
    return link != nullptr && in_hand(link) && slot_gun(human, find(g_Store_Equipment, weapon), link);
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
    uint32_t hands[kHands];
    hand_guns(human, hands);
    for (int h = kHands - 1; h >= 0; h--) {
        const auto *rw = runtime_weapon(hands[h]);
        if (rw == nullptr || ((rw->flags26 & 0x10) == 0 && (rw->flags32 & 1) == 0)) continue;
        u32(inv, runtime_inventory::kBusyWeapon) = hands[h];
        w.busy_handovers++;
        MC2VR_LOG("weapons: busy weapon -> %s %08X (trigger %d reloading %d) | frame %llu", kHandName[h], hands[h],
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

bool stock_trigger()
{
    const uint32_t human = vr_player();
    const uint8_t *inv = find(g_Store_RuntimeInventory, human);
    return inv != nullptr && temporary_in_hand(human, inv);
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
    return inv == nullptr || !temporary_in_hand(human, inv);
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

// ---- the interaction provider (vr/interaction.hpp) ---------------------------------
// The hands' weapon interactions: grab a ground gun, draw from a slot zone,
// grip the other hand's gun as its support hand; release to stow, add ammo
// or drop; each hand's fire action on its gun.

class Provider final : public interaction::Provider {
public:
    const char *name() const override { return "weapons"; }

    const char *kind_name(uint16_t kind) const override
    {
        switch (kind) {
        case kHeldGun: return "gun";
        case kSupport: return "support";
        case kGroundGun: return "grab";
        case kSlotGun: return "draw";
        case kStow: return "stow";
        case kAmmo: return "ammo";
        default: return "?";
        }
    }

    void begin_frame(const interaction::Frame &f) override
    {
        const uint32_t player_human = vr_player();
        if (const uint8_t *inv = find(g_Store_RuntimeInventory, player_human)) log_inventory(player_human, inv);
        if (!f.active) {
            end_support("hands not tracked");
            return;
        }
        if (!f.stage) w.no_stage++;
        for (int h = 0; h < kHands; h++) {
            g_view[h] = read_view(f, h);
            if (g_view[h].zone != 0) w.zone_frames[g_view[h].zone - 1]++;
        }
    }

    const char *suspended(const interaction::Frame &f) override
    {
        // The scene started with the hands emptied (on_cinematic_mode).
        if (in_cinematic_mode(Player_GetByIndex(0))) return "cinematic mode";
        const uint8_t *inv = find(g_Store_RuntimeInventory, f.character);
        if (inv == nullptr) return "no inventory";
        // The designator (a temporary weapon in hand) is the stock controller's.
        if (temporary_in_hand(f.character, inv)) return "temporary weapon in hand";
        return nullptr;
    }

    void publish(const interaction::Frame &f, interaction::Publisher &out) override
    {
        const uint32_t human = f.character;
        uint32_t hands[kHands];
        hand_guns(human, hands);
        // The other hand's gun: its support geometry (none for one-handed classes).
        for (int m = 0; m < kHands; m++) {
            if (hands[m] != 0) publish_support(out, m, hands[m]);
        }
        // The slots' guns, drawn by a hand in the slot's zone (no world point:
        // the zones are relative to the head, no ring).
        for (int s = 1; s <= kSlots; s++) {
            const uint32_t gun = slot_weapon(human, s);
            if (gun == 0) continue;
            interaction::Interactable it;
            it.kind = kSlotGun;
            it.id = gun;
            it.priority = kPrioritySlot;
            it.prompt = true;
            for (int h = 0; h < kHands; h++) it.hand[h].ok = g_view[h].zone == s;
            out.add(it);
        }
        // Ground guns, at their grip (the object's origin).
        const uint8_t *player = Player_GetByIndex(0);
        int n = player != nullptr ? *reinterpret_cast<const int *>(player + player::kNearbyCount) : 0;
        if (n > kMaxNearby) n = kMaxNearby;
        const uint32_t *nearby = n > 0 ? reinterpret_cast<const uint32_t *>(player + player::kNearby) : nullptr;
        for (int i = 0; i < n; i++) {
            const uint32_t gun = nearby[i];
            Pose pose{};
            if (!ground_gun(gun) || !PoseStore_GetPoseByHandle(gun, &pose)) continue;
            interaction::Interactable it;
            it.kind = kGroundGun;
            it.id = gun;
            it.priority = kPriorityGround;
            it.has_point = true;
            it.point = math::load3(pose.pos);
            it.indicator = true;
            it.prompt = true;
            it.reach = kReach;
            for (int h = 0; h < kHands; h++) {
                if (!g_view[h].palm_ok) continue;
                it.hand[h].dist = math::distance(it.point, g_view[h].palm);
                it.hand[h].ok = it.hand[h].dist < kReach;
                it.hand[h].has_point = true;
                it.hand[h].point = it.point;
            }
            out.add(it);
        }
    }

    bool held(const interaction::Frame &f, int hand, interaction::Hold *out) override
    {
        if (const uint32_t gun = gun_in_hand(f.character, hand)) {
            out->kind = kHeldGun;
            out->id = gun;
            return true;
        }
        if (g_support.on && g_support.hand == hand) {
            out->kind = kSupport;
            out->id = g_support.gun;
            return true;
        }
        return false;
    }

    void activate(const interaction::Frame &f, int hand, const interaction::Interactable &it) override
    {
        const uint32_t human = f.character;
        uint8_t *inv = find(g_Store_RuntimeInventory, human);
        if (inv == nullptr) return;
        switch (it.kind) {
        case kSupport: {
            const SupportHit hit = support_hit(g_view[hand], it.id);
            if (hit.h.ok) start_support(g_view[hand], it.id, hit);
            break;
        }
        case kSlotGun: draw(human, inv, g_view[hand].zone, it.id, hand); break;
        case kGroundGun: grab(human, inv, it.id, hand); break;
        default: break;
        }
    }

    void release(const interaction::Frame &f, int hand, const interaction::Hold &hold) override
    {
        if (hold.kind == kSupport) {
            end_support("released");
            return;
        }
        uint8_t *inv = find(g_Store_RuntimeInventory, f.character);
        if (hold.kind == kHeldGun && inv != nullptr) weapons::release(f.character, inv, g_view[hand], hold.id);
    }

    void use(const interaction::Frame &f, int hand, const interaction::Hold &hold, const interaction::Fire &fire) override
    {
        // The trigger stays with the main hand's gun: a support hand's fire does nothing.
        uint8_t *inv = find(g_Store_RuntimeInventory, f.character);
        if (inv != nullptr) update_trigger(f.character, inv, hand, hold.kind == kHeldGun ? hold.id : 0, fire);
    }

    void end_frame(const interaction::Frame &f) override
    {
        const uint32_t human = f.character;
        uint32_t hands[kHands];
        hand_guns(human, hands);
        // The two-handed grip ends with its gun leaving the main hand (dropped,
        // stowed, a scene), a suspension, or either hand's tracking.
        if (g_support.on) {
            const int sh = g_support.hand, mh = 1 - sh;
            const char *why = nullptr;
            if (f.suspended != nullptr) why = f.suspended;
            else if (hands[mh] != g_support.gun) why = "the gun left the main hand";
            else if (hands[sh] != 0) why = "the support hand holds a gun";
            else if (!g_view[sh].stage_ok || !g_view[mh].stage_ok) why = "tracking lost";
            if (why != nullptr) end_support(why);
            else w.two_hand_frames++;
        }
        for (int h = 0; h < kHands; h++) {
            if (hands[h] == 0) {
                g_trigger[h] = Trigger{};  // an empty hand's trigger state starts afresh
                continue;
            }
            support_geometry(hands[h]);       // its support-grip rule, logged once per template
            weapon_nodes::observe(hands[h]);  // debug tap (off by default)
        }
    }

    bool release_prompt(const interaction::Frame &f, int hand, const interaction::Hold &hold,
                        interaction::Prompt *out) override
    {
        const int zone = g_view[hand].zone;
        if (hold.kind != kHeldGun || zone == 0) return false;  // a release that would drop: no prompt
        uint32_t slotted = 0;
        if (same_type_slot(f.character, hold.id, zone, &slotted) != 0) {
            out->kind = kAmmo;
            out->target = slotted;
            return true;
        }
        if (slot_weapon(f.character, zone) == 0) {
            out->kind = kStow;
            out->target = hold.id;
            return true;
        }
        return false;
    }

    bool prompt_text(uint16_t kind, uint32_t target, char *out, size_t n) const override
    {
        return weapons::prompt_text(kind, target, out, n);
    }

    void hand_note(const interaction::Frame &, int hand, char *out, size_t n) const override
    {
        const HandView &v = g_view[hand];
        if (!v.stage_ok) {
            snprintf(out, n, "no tracked frame");
            return;
        }
        snprintf(out, n, "zone %s | hand from HMD right %.2f up %.2f back %.2f dist %.2f m (zone: up > %.2f, back > %.2f, "
                 "dist < %.2f)", zone_name(v.zone), v.pos.x, v.pos.y, v.pos.z, v.dist, -kZoneBelowEyes,
                 kZoneBehindEyes, kZoneReach);
    }

private:
    // The support interactable of the gun in hand m, for the other hand.
    static void publish_support(interaction::Publisher &out, int m, uint32_t gun)
    {
        const support_grip::Geometry &g = support_geometry(gun);
        if (g.kind == support_grip::Kind::kNone) return;
        Pose pose{};
        if (!PoseStore_GetPoseByHandle(gun, &pose)) return;
        const Quat q = math::normalized({pose.quat[0], pose.quat[1], pose.quat[2], pose.quat[3]});
        const Vec3 origin = math::load3(pose.pos);
        interaction::Interactable it;
        it.kind = kSupport;
        it.id = gun;
        it.priority = kPrioritySupport;
        it.has_point = true;
        // The representative point: the off-hand point, else the segment's middle.
        const Vec3 local = g.kind == support_grip::Kind::kPoint
                               ? g.point
                               : g.muzzle * (0.5f * (support_grip::kSegmentStart + support_grip::kSegmentEnd));
        it.point = origin + math::rotate(q, local);
        it.indicator = true;
        it.indicator_when_active = true;  // the support point shows only once the free hand is in reach
        it.reach = g.kind == support_grip::Kind::kPoint ? support_grip::kPointReach : support_grip::kSegmentReach;
        const int s = 1 - m;
        const SupportHit hit = support_hit(g_view[s], gun);
        if (hit.valid) {
            it.hand[s].ok = hit.h.ok;
            it.hand[s].dist = hit.h.dist;
            it.hand[s].has_point = true;
            it.hand[s].point = origin + math::rotate(q, hit.h.grab);
        }
        out.add(it);
    }
};

Provider g_provider;

}  // namespace

interaction::Provider &interaction_provider() { return g_provider; }

uint32_t offhand_point(uint32_t gun, float out[3], const char **source)
{
    if (gun == 0) return 0;
    Vec3 p{};
    const uint8_t *eq = find(g_Store_Equipment, gun);
    const uint32_t off = eq != nullptr ? u32(eq, equipment::kOffhandLocal) : 0;
    uint32_t found = 0;
    const char *src = nullptr;
    if (hardpoint_local(gun, off, &p)) {
        found = off;
        src = "Equipment Offhand Local";
    } else {
        for (const OffhandNode &n : kOffhandNodes) {
            const uint32_t h = n.hash != 0 ? n.hash : bone_name_hash(n.name);
            if (!hardpoint_local(gun, h, &p)) continue;
            found = h;
            src = n.name;
            break;
        }
    }
    if (found == 0) return 0;
    out[0] = p.x;
    out[1] = p.y;
    out[2] = p.z;
    if (source != nullptr) *source = src;
    return found;
}

bool two_hand_grip(TwoHandGrip *out)
{
    if (!g_support.on) return false;
    const int mh = 1 - g_support.hand;
    const uint32_t human = tracked_human();
    if (human == 0 || gun_in_hand(human, mh) != g_support.gun) return false;
    out->main = mh;
    out->gun = g_support.gun;
    out->grab[0] = g_support.grab.x;
    out->grab[1] = g_support.grab.y;
    out->grab[2] = g_support.grab.z;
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
        if (held_in_hand(human, active) && !hidden(active) && Weapon_GetMuzzlePose(nullptr, &pose, active, 0) != 0) {
            gun = active;
            source = link_hand(equipment_link(active, human));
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

void on_before_attachments()
{
    const uint32_t human = tracked_human();
    if (human == 0) return;
    Pose pose{};
    if (!PoseStore_GetPoseByHandle(human, &pose)) return;
    AttachSys_QueueRoot(&pose, human);
    w.queued++;
}

void report_window()
{
    const Window s = w;
    w = Window{};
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
              "busy handovers=%u",
              s.trigger_frames[1], s.trigger_frames[0], s.pulls[1], s.pulls[0], s.reloads[1], s.reloads[0],
              s.dry_fires[1], s.dry_fires[0], s.active_changes, s.busy_handovers);
    MC2VR_LOG("weapons: two-hand grips: starts by support hand R/L=%u/%u ends=%u held frames=%u%s",
              s.two_hand_starts[1], s.two_hand_starts[0], s.two_hand_ends, s.two_hand_frames,
              g_support.on ? " (holding)" : "");
    MC2VR_LOG("weapons: aim ray frames: barrel R/L=%u/%u camera=%u | aim point dist avg %.1f min %.1f max %.1f m (%s)",
              s.ray_frames[1], s.ray_frames[0], s.ray_head_frames,
              s.ray_dist_n != 0 ? s.ray_dist_sum / (float)s.ray_dist_n : 0.0f, s.ray_dist_min, s.ray_dist_max,
              ray_source_name(g_ray.source));
    MC2VR_LOG("weapons: scene starts: stowed=%u dropped=%u | slot 1 %08X (a hand in zone %u frames) | slot 2 %08X "
              "(zone %u frames) | no tracked frame %u",
              s.scene_stows, s.scene_drops, g_inv_log.c.slot[0], s.zone_frames[0], g_inv_log.c.slot[1],
              s.zone_frames[1], s.no_stage);
}

} // namespace mc2vr::weapons
