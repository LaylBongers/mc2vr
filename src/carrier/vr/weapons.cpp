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
#include "vr/support_grip.hpp"
#include "vr/tracking.hpp"
#include "vr/vec_math.hpp"

namespace mc2vr::weapons {

namespace {

using namespace game;
using math::Quat;
using math::Vec3;

constexpr int kHands = 2;               // tracking's indices: 0 left, 1 right (kLeftHand, kRightHand)
constexpr float kGripPress = 0.6f;      // grip value that closes the hand
constexpr float kGripRelease = 0.35f;   // and that opens it again (hysteresis)
constexpr float kTriggerDown = 128.5f / 255.0f;  // the pad layer's "held" threshold (byte > 0x80)
constexpr float kReach = 0.15f;         // m from the palm hardpoint to a gun's origin (its grip)
constexpr int kMaxNearby = 32;
// The hand hardpoints (weapon_attachment.md): EquipRemote F450ED0D = bone 83,
// the right palm helper, for every gun seen live; the left palm helper
// FA761573 = bone 61 (the guns' Offhand Remote). The skeleton's reference
// pose has bone 61's frame the mirror image of bone 83's across the body's
// centre plane (R61 = S R83 S, S = diag(-1, 1, 1)), so the right hand's
// identity grip on bone 61 is the mirrored hold.
constexpr uint32_t kPalmHardpoint[kHands] = {0xFA761573u, 0xF450ED0Du};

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

bool g_grip_down[kHands] = {};

// Each hand's trigger (the stock controller's RT state, per hand).
struct Trigger {
    bool down;        // held last frame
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

// This frame's weapon prompt (on_before_player_update -> on_context_action).
enum class PromptKind : uint8_t { kNone, kStow, kDraw, kAmmo, kGrab };
struct Prompt {
    uint32_t human;  // the tracked character, 0 = none this frame
    PromptKind kind;
    uint32_t target;
};
Prompt g_prompt{};
PromptKind g_sent_kind = PromptKind::kNone;  // the kind last sent to the HUD
// Each hand's prompt and the frame it appeared (the newest one is shown).
struct HandPrompt {
    PromptKind kind;
    uint32_t target;
    unsigned long long since;
};
HandPrompt g_hand_prompt[kHands] = {};

// Window stats (update thread), per hand where it applies.
struct Window {
    uint32_t presses[kHands], releases[kHands], grabs[kHands], drops[kHands], no_candidate;
    float nearest_miss;  // closest gun beyond reach at a press with nothing in reach (m), 0 = none seen
    uint32_t stows[kHands], draws[kHands], ammo_adds, refused;
    uint32_t pulls[kHands], dry_fires[kHands], reloads[kHands], trigger_frames[kHands];
    uint32_t active_changes, busy_handovers;
    uint32_t scene_stows, scene_drops, scene_presses_ignored;
    uint32_t placements[kSlots + 1];  // VR placements into no slot, slot 1, slot 2
    uint32_t engine_equips_holstered;
    uint32_t zone_frames[kSlots], no_stage;
    uint32_t prompt_frames[5];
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

// A hand and its slot zone this frame.
struct Frame {
    int hand;
    bool palm_ok;  // the character's palm hardpoint (ground grabs: the gun lands on it)
    Vec3 palm;
    bool stage_ok;  // the tracked head and this hand's controller (the zones)
    Vec3 pos;       // the controller relative to the HMD in the head-yaw frame: x right, y up, z back (m)
    float dist;
    int zone;       // the slot (1, 2) whose zone the hand is in, 0 = none
};

Frame read_frame(uint32_t human, int hand, const full_body::StageFrame *sf)
{
    Frame f{};
    f.hand = hand;
    alignas(16) float m[16];
    if (Object_GetHardpointWorldMatrix(human, kPalmHardpoint[hand], m) > 0) {
        f.palm_ok = true;
        f.palm = math::load3(&m[12]);
    }
    if (sf == nullptr) return f;
    const Quat yaw = yaw_twist(math::normalized(sf->head.rot));
    const tracking::Pose &grip = sf->grip[hand];
    if ((grip.flags & tracking::kValid) == tracking::kValid) {
        f.stage_ok = true;
        f.pos = math::rotate(math::conj(yaw), grip.pos - sf->head.pos);
        f.dist = math::length(f.pos);
        if (f.pos.y > -kZoneBelowEyes && f.pos.z > kZoneBehindEyes && f.dist < kZoneReach) {
            f.zone = f.pos.x >= 0.0f ? 1 : 2;
        }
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

// The nearest unowned gun within reach of the hand's palm, from the player's
// nearby pickup candidates (the list the stock pickup prompt reads). miss:
// the closest one beyond reach (m), 0 = none.
uint32_t find_candidate(const uint8_t *player, const Frame &f, float *miss)
{
    *miss = 0.0f;
    if (!f.palm_ok) return 0;
    int n = *reinterpret_cast<const int *>(player + player::kNearbyCount);
    if (n <= 0) return 0;
    if (n > kMaxNearby) n = kMaxNearby;
    const uint32_t *nearby = reinterpret_cast<const uint32_t *>(player + player::kNearby);
    uint32_t best = 0;
    float best_d = kReach;
    for (int i = 0; i < n; i++) {
        const uint32_t h = nearby[i];
        const auto *rw = runtime_weapon(h);
        if (rw == nullptr || rw->owner != 0 || (rw->flags26 & 3) != 0) continue;  // owned, or not a gun
        uint8_t *eq = find(g_Store_Equipment, h);
        if (eq == nullptr || u32(eq, equipment::kType) != 0) continue;  // primaries
        Pose pose{};
        if (!PoseStore_GetPoseByHandle(h, &pose)) continue;
        const float d = math::distance(math::load3(pose.pos), f.palm);
        if (d < best_d) {
            best_d = d;
            best = h;
        } else if (*miss == 0.0f || d < *miss) {
            *miss = d;
        }
    }
    return best;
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
SupportHit support_hit(const Frame &f, uint32_t gun)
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

void start_support(const Frame &f, uint32_t gun, const SupportHit &hit)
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
void release(uint32_t human, uint8_t *inv, const Frame &f, uint32_t held)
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

void log_grip(const char *what, const Frame &f, uint32_t held)
{
    if (!f.stage_ok) {
        MC2VR_LOG("weapons: %s grip %s (held %08X): no tracked frame | frame %llu", kHandName[f.hand], what, held,
                  frame());
        return;
    }
    MC2VR_LOG("weapons: %s grip %s (held %08X): zone %s | hand from HMD right %.2f up %.2f back %.2f dist %.2f m "
              "(zone: up > %.2f, back > %.2f, dist < %.2f) | frame %llu",
              kHandName[f.hand], what, held, zone_name(f.zone), f.pos.x, f.pos.y, f.pos.z, f.dist, -kZoneBelowEyes,
              kZoneBehindEyes, kZoneReach, frame());
}

// The prompt's display text: literal words around the gun's name tag
// (docs/reverse_engineering/context_action.md: the expander copies text
// outside brackets verbatim and resolves a top-level [0x<hash>] name tag).
// False = no text (no prompt).
bool prompt_text(PromptKind kind, uint32_t target, char *out, size_t n)
{
    const char *verb = nullptr;
    switch (kind) {
    case PromptKind::kStow: verb = "Stow"; break;
    case PromptKind::kDraw: verb = "Draw"; break;
    case PromptKind::kGrab: verb = "Grab"; break;
    case PromptKind::kAmmo: snprintf(out, n, "%s", "Take ammo"); return true;
    case PromptKind::kNone: return false;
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

void update_trigger(uint32_t human, uint8_t *inv, int hand, uint32_t gun, bool blocked)
{
    Trigger &t = g_trigger[hand];
    const bool down = !blocked && tracking::trigger(hand) > kTriggerDown;
    const bool pressed = down && !t.down;
    const bool released = !down && t.down;
    if (gun != t.gun) {
        // Another gun in this hand (or none): its trigger state starts afresh.
        t.gun = gun;
        t.could_fire = false;
    }
    t.down = down;
    if (gun == 0) return;
    if (down) {
        w.trigger_frames[hand]++;
        trigger_held(human, inv, hand, gun, pressed);
    } else if (released) {
        reimpl::Weapon_ReleaseTrigger(gun, g_WeaponFloat_MinusOne::get(), 0);
    }
}

// ---- one hand's grip and prompt ------------------------------------------------

void update_grip(uint32_t human, uint8_t *inv, const uint8_t *player, const Frame &f, uint32_t held, bool blocked,
                 const char *block_reason)
{
    const int hand = f.hand;
    const float g = tracking::grip(hand);
    const bool was = g_grip_down[hand];
    g_grip_down[hand] = was ? g > kGripRelease : g > kGripPress;
    if (g_grip_down[hand] == was) return;
    log_grip(g_grip_down[hand] ? "press" : "release", f, held);
    if (!g_grip_down[hand]) {
        w.releases[hand]++;
        if (g_support.on && g_support.hand == hand) end_support("released");
        if (held != 0) release(human, inv, f, held);
        return;
    }
    if (blocked) {
        // The scene started with the hands emptied; they stay empty.
        w.scene_presses_ignored++;
        MC2VR_LOG("weapons: %s grip press ignored: %s", kHandName[hand], block_reason);
        return;
    }
    w.presses[hand]++;
    if (held != 0) return;
    // The other hand's gun within reach of the palm: a two-handed grip. It
    // wins over a slot draw and a ground grab (a hand at the barrel means
    // the gun in front of it).
    if (const uint32_t other = gun_in_hand(human, 1 - hand)) {
        const SupportHit hit = support_hit(f, other);
        if (hit.h.ok) {
            start_support(f, other, hit);
            return;
        }
        if (hit.valid) {
            MC2VR_LOG("weapons: %s grip press: the %s hand's %08X %s %.3f m away (reach %.2f) | frame %llu",
                      kHandName[hand], kHandName[1 - hand], other, support_grip::kind_name(hit.kind), hit.h.dist,
                      hit.h.reach, frame());
        }
    }
    const uint32_t slotted = f.zone != 0 ? slot_weapon(human, f.zone) : 0;
    if (slotted != 0) {
        draw(human, inv, f.zone, slotted, hand);  // a slot draw has priority over ground guns
        return;
    }
    float miss;
    const uint32_t weapon = find_candidate(player, f, &miss);
    if (weapon != 0) {
        grab(human, inv, weapon, hand);
    } else {
        w.no_candidate++;
        if (miss > 0.0f && (w.nearest_miss == 0.0f || miss < w.nearest_miss)) w.nearest_miss = miss;
    }
}

// What releasing (or gripping) would do now with this hand.
HandPrompt hand_prompt(uint32_t human, const uint8_t *player, const Frame &f, uint32_t held)
{
    HandPrompt p{};
    if (held == 0) {
        // Supporting, or would support on a press (barrel proximity wins): no prompt.
        if (g_support.on && g_support.hand == f.hand) return p;
        const uint32_t other = gun_in_hand(human, 1 - f.hand);
        if (other != 0 && support_hit(f, other).h.ok) return p;
    }
    if (held != 0) {
        if (f.zone != 0) {
            uint32_t slotted = 0;
            if (same_type_slot(human, held, f.zone, &slotted) != 0) {
                p.kind = PromptKind::kAmmo;
                p.target = slotted;
            } else if (slot_weapon(human, f.zone) == 0) {
                p.kind = PromptKind::kStow;
                p.target = held;
            }
        }
    } else if (const uint32_t slotted = f.zone != 0 ? slot_weapon(human, f.zone) : 0) {
        p.kind = PromptKind::kDraw;
        p.target = slotted;
    } else {
        float miss;
        if (const uint32_t ground = find_candidate(player, f, &miss)) {
            p.kind = PromptKind::kGrab;
            p.target = ground;
        }
    }
    return p;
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

void on_before_player_update()
{
    g_prompt = Prompt{};
    const uint32_t player_human = vr_player();
    uint8_t *inv = find(g_Store_RuntimeInventory, player_human);
    if (inv == nullptr) return;
    log_inventory(player_human, inv);

    const uint32_t human = tracked_human();
    if (human == 0) {
        end_support("hands not tracked");
        // Re-armed when the hands follow the controllers again.
        for (int h = 0; h < kHands; h++) {
            g_grip_down[h] = false;
            g_hand_prompt[h] = HandPrompt{};
        }
        return;
    }
    g_prompt.human = human;
    full_body::StageFrame sf;
    const bool stage = full_body::stage_frame(&sf);
    if (!stage) w.no_stage++;
    const uint8_t *player = Player_GetByIndex(0);
    const bool cinematic = in_cinematic_mode(player);
    // The designator (a temporary weapon in hand) is the stock controller's.
    const bool temporary = temporary_in_hand(human, inv);
    const bool blocked = cinematic || temporary;
    const char *block_reason = cinematic ? "cinematic mode" : "temporary weapon in hand";

    // Grips, right then left.
    Frame f[kHands];
    for (int h = kHands - 1; h >= 0; h--) {
        f[h] = read_frame(human, h, stage ? &sf : nullptr);
        if (f[h].zone != 0) w.zone_frames[f[h].zone - 1]++;
        update_grip(human, inv, player, f[h], gun_in_hand(human, h), blocked, block_reason);
    }
    // The two-handed grip ends with its gun leaving the main hand (dropped,
    // stowed, a scene), a block, or either hand's tracking.
    if (g_support.on) {
        const int sh = g_support.hand, mh = 1 - sh;
        const char *why = nullptr;
        if (blocked) why = block_reason;
        else if (gun_in_hand(human, mh) != g_support.gun) why = "the gun left the main hand";
        else if (gun_in_hand(human, sh) != 0) why = "the support hand holds a gun";
        else if (!f[sh].stage_ok || !f[mh].stage_ok) why = "tracking lost";
        if (why != nullptr) end_support(why);
        else w.two_hand_frames++;
    }

    // Triggers, each hand's gun (after this frame's grabs and stows).
    uint32_t hands[kHands];
    hand_guns(human, hands);
    for (int h = kHands - 1; h >= 0; h--) update_trigger(human, inv, h, hands[h], blocked);
    for (int h = 0; h < kHands; h++) {
        if (hands[h] == 0) continue;
        support_geometry(hands[h]);       // its support-grip rule, logged once per template
        weapon_nodes::observe(hands[h]);  // debug tap (off by default)
    }

    // The prompt: the hand whose prompt appeared last.
    const unsigned long long now = frame();
    for (int h = 0; h < kHands; h++) {
        const HandPrompt p = blocked ? HandPrompt{} : hand_prompt(human, player, f[h], hands[h]);
        HandPrompt &cur = g_hand_prompt[h];
        if (p.kind != cur.kind || p.target != cur.target) cur = {p.kind, p.target, now};
    }
    const HandPrompt &r = g_hand_prompt[kRightHand], &l = g_hand_prompt[kLeftHand];
    const HandPrompt &shown = l.kind != PromptKind::kNone && (r.kind == PromptKind::kNone || l.since > r.since) ? l : r;
    g_prompt.kind = shown.kind;
    g_prompt.target = shown.target;
}

bool on_context_action(const uint8_t *player, int *id, uint32_t *target, char *text, size_t text_size, bool *resend)
{
    *resend = false;
    const uint32_t human = *reinterpret_cast<const uint32_t *>(player + player::kHuman);
    if (human == 0 || human != g_prompt.human) return false;
    // Vanilla's pickup goes straight into the inventory; VR grabs instead.
    if (*id == context_action::kPickupWeapon || *id == context_action::kTakeAmmo) {
        *id = 0;
        *target = 0;
    }
    if (g_prompt.kind == PromptKind::kNone || !prompt_text(g_prompt.kind, g_prompt.target, text, text_size)) {
        g_sent_kind = PromptKind::kNone;
        return false;
    }
    // The hand's prompt wins over any other offer while it's up.
    *id = context_action::kStowHvt;
    *target = g_prompt.target;
    w.prompt_frames[static_cast<int>(g_prompt.kind)]++;
    if (g_prompt.kind != g_sent_kind) {
        // Another kind on the same target (an ammo add, then a draw of the
        // gun it went into) must still re-send: the store compares (id, target).
        g_sent_kind = g_prompt.kind;
        *resend = true;
    }
    return true;
}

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
    const uint32_t presses = s.presses[0] + s.presses[1], releases = s.releases[0] + s.releases[1];
    const uint32_t trig = s.trigger_frames[0] + s.trigger_frames[1];
    if (presses == 0 && releases == 0 && trig == 0 && s.queued == 0 &&
        s.placements[0] + s.placements[1] + s.placements[2] == 0 &&
        s.scene_stows + s.scene_drops + s.scene_presses_ignored == 0 && s.two_hand_frames == 0 &&
        s.ray_frames[0] + s.ray_frames[1] + s.ray_head_frames == 0)
        return;
    MC2VR_LOG("weapons: grip presses R/L=%u/%u releases=%u/%u | grabs=%u/%u drops=%u/%u nothing in reach=%u (nearest "
              "beyond reach %.2f m) | stows=%u/%u draws=%u/%u ammo adds=%u refused=%u | placements: slot 1=%u slot "
              "2=%u no slot=%u, game equips holstered=%u | attachment queued frames=%u",
              s.presses[1], s.presses[0], s.releases[1], s.releases[0], s.grabs[1], s.grabs[0], s.drops[1], s.drops[0],
              s.no_candidate, s.nearest_miss, s.stows[1], s.stows[0], s.draws[1], s.draws[0], s.ammo_adds, s.refused,
              s.placements[1], s.placements[2], s.placements[0], s.engine_equips_holstered, s.queued);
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
    MC2VR_LOG("weapons: scene starts: stowed=%u dropped=%u | grip presses ignored (cinematic / temporary weapon)=%u",
              s.scene_stows, s.scene_drops, s.scene_presses_ignored);
    MC2VR_LOG("weapons: slot 1 %08X (a hand in zone %u frames) | slot 2 %08X (zone %u frames) | no tracked frame %u | "
              "prompt frames: stow %u draw %u ammo %u grab %u",
              g_inv_log.c.slot[0], s.zone_frames[0], g_inv_log.c.slot[1], s.zone_frames[1], s.no_stage,
              s.prompt_frames[static_cast<int>(PromptKind::kStow)], s.prompt_frames[static_cast<int>(PromptKind::kDraw)],
              s.prompt_frames[static_cast<int>(PromptKind::kAmmo)], s.prompt_frames[static_cast<int>(PromptKind::kGrab)]);
}

} // namespace mc2vr::weapons
