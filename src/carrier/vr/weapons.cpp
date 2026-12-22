// VR weapons — see weapons.hpp.

#include "vr/weapons.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>

#include "game/camera.hpp"
#include "game/player.hpp"
#include "game/weapons.hpp"
#include "hooks/frame_tick.hpp"
#include "log.hpp"
#include "reimpl/weapons/inventory_draw.hpp"
#include "vr/full_body.hpp"
#include "vr/tracking.hpp"
#include "vr/vec_math.hpp"

namespace mc2vr::weapons {

namespace {

using namespace game;
using math::Quat;
using math::Vec3;

constexpr int kHand = 1;                // right: the weapons' hand hardpoint is the right palm (bone 83)
constexpr float kGripPress = 0.6f;      // grip value that closes the hand
constexpr float kGripRelease = 0.35f;   // and that opens it again (hysteresis)
constexpr float kReach = 0.15f;         // m from the palm hardpoint to a gun's origin (its grip)
constexpr int kMaxNearby = 32;
// The hand hardpoint: EquipRemote F450ED0D = bone 83, the right palm helper,
// for every gun seen live (weapon_attachment.md).
constexpr uint32_t kPalmHardpoint = 0xF450ED0Du;

// ---- VR slots (docs/weapons.md; comfort tuning OPEN) ------------------------
// Slot 1 over the right shoulder, slot 2 over the left.
constexpr int kSlots = 2;
// Zones (stow and draw alike) test the tracked right controller against the
// tracked head, in real (player) metres, in the head's yaw frame (right, up,
// back; STAGE): no character dimensions enter, so the playspace scale
// doesn't either. A hand is in a zone when it is
//   - no lower than kZoneBelowEyes under the HMD (roughly shoulder height),
//   - at least kZoneBehindEyes behind the HMD's eye plane (the vertical
//     plane through the HMD, across its yaw), and
//   - within kZoneReach of the HMD (a hand, not a tracking glitch);
// its side of the head's centre line picks the slot (right: slot 1).
constexpr float kZoneBelowEyes = 0.30f;
constexpr float kZoneBehindEyes = 0.0f;
constexpr float kZoneReach = 0.85f;

// The slot record in the EquipmentLink's padding (game::equipment_link::kPadding,
// +9..+0xb, which the engine never initialises or reads): +9 = slot (1, 2),
// +0xa = u16 kSlotMagic. The magic keeps stale or garbage padding (a record
// rebuilt by FUN_00672fc0 carries stack bytes there) from reading as a slot.
constexpr uintptr_t kSlotByte = equipment_link::kPadding;
constexpr uintptr_t kSlotMagicOff = equipment_link::kPadding + 1;
constexpr uint16_t kSlotMagic = 0x5652;  // 'VR'
constexpr int kMaxOwned = 16;

bool g_grip_down = false;

// Entering cinematic mode (the script PlayerMode) empties the hand like Lua
// DisableWeapons does. Off until a live run shows whether the vehicle-hijack
// QTE enters it: its `script` camera class is built by the script PlayerMode
// and by one other, unidentified owner (docs/weapons.md#scenes), and
// vehicles must not take the gun out of the hand. Until then entering it is
// logged with what it would do.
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

// Window stats (update thread).
struct Window {
    uint32_t presses, releases, grabs, drops, no_candidate;
    float nearest_miss;  // closest gun beyond reach at a press with nothing in reach (m), 0 = none seen
    uint32_t stows, draws, ammo_adds, refused;
    uint32_t scene_stows, scene_drops, scene_presses_ignored;
    uint32_t placements[kSlots + 1];  // VR placements into no slot, slot 1, slot 2
    uint32_t engine_equips_holstered;
    uint32_t zone_frames[kSlots], no_stage;
    uint32_t prompt_frames[5];
    uint32_t queued;
};
Window w{};

uint8_t *find(uintptr_t store, uint32_t handle)
{
    return handle != 0 ? ComponentStore_FindData(reinterpret_cast<const void *>(store), handle) : nullptr;
}

uint32_t u32(const uint8_t *p, uintptr_t off) { return *reinterpret_cast<const uint32_t *>(p + off); }
uint32_t &u32(uint8_t *p, uintptr_t off) { return *reinterpret_cast<uint32_t *>(p + off); }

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

// ---- the slot record ---------------------------------------------------------

int recorded_slot(const uint8_t *link)
{
    if (*reinterpret_cast<const uint16_t *>(link + kSlotMagicOff) != kSlotMagic) return 0;
    const int slot = link[kSlotByte];
    return slot >= 1 && slot <= kSlots ? slot : 0;
}

void record_slot(uint8_t *link, int slot)
{
    link[kSlotByte] = static_cast<uint8_t>(slot);
    *reinterpret_cast<uint16_t *>(link + kSlotMagicOff) = slot != 0 ? kSlotMagic : 0;
}

// In VR slot `slot`: the slot recorded, in no holster (+4 = 0, the no-slot
// attach) and not in hand.
bool in_slot(const uint8_t *link, int slot)
{
    return recorded_slot(link) == slot && u32(link, equipment_link::kHardpoint) == 0 &&
           (link[equipment_link::kFlags] & equipment_link::kInHand) == 0;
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

// The human's VR inventory: the hand, the slots, and the slot guns in
// neither (no free slot: hidden, unreachable).
struct Contents {
    uint32_t held;
    uint32_t slot[kSlots];
    int unslotted;
    uint32_t first_unslotted;
};

Contents contents(uint32_t human, const uint8_t *inv)
{
    Contents c{};
    c.held = u32(inv, runtime_inventory::kPrimary);
    uint32_t owned[kMaxOwned];
    const int n = owned_weapons(human, owned, kMaxOwned);
    for (int k = 0; k < n && k < kMaxOwned; k++) {
        const uint32_t weapon = owned[k];
        const uint8_t *link = equipment_link(weapon, human);
        if (link == nullptr || weapon == c.held) continue;
        bool placed = false;
        for (int i = 0; i < kSlots; i++) {
            if (c.slot[i] == 0 && in_slot(link, i + 1)) {
                c.slot[i] = weapon;
                placed = true;
                break;
            }
        }
        if (!placed && slot_gun(human, find(g_Store_Equipment, weapon), link) &&
            (link[equipment_link::kFlags] & equipment_link::kInHand) == 0) {
            if (c.unslotted++ == 0) c.first_unslotted = weapon;
        }
    }
    return c;
}

// ---- the hand ----------------------------------------------------------------

// The yaw part of a STAGE rotation (its twist about +Y).
Quat yaw_twist(Quat q)
{
    const float n = q.y * q.y + q.w * q.w;
    if (n < 1e-8f) return Quat{};
    const float k = 1.0f / std::sqrt(n);
    return {0.0f, q.y * k, 0.0f, q.w * k};
}

// The hand and the slot zones this frame.
struct Frame {
    bool palm_ok;  // the character's palm hardpoint (ground grabs: the gun lands on it)
    Vec3 palm;
    bool stage_ok;  // the tracked head and right controller (the zones)
    Vec3 hand;      // the controller relative to the HMD in the head-yaw frame: x right, y up, z back (m)
    float hand_dist;
    int zone;       // the slot (1, 2) whose zone the hand is in, 0 = none
};

Frame read_frame(uint32_t human)
{
    Frame f{};
    alignas(16) float m[16];
    if (Object_GetHardpointWorldMatrix(human, kPalmHardpoint, m) > 0) {
        f.palm_ok = true;
        f.palm = math::load3(&m[12]);
    }
    full_body::StageFrame sf;
    if (!full_body::stage_frame(&sf)) return f;
    const Quat yaw = yaw_twist(math::normalized(sf.head.rot));
    const tracking::Pose &grip = sf.grip[kHand];
    if ((grip.flags & tracking::kValid) == tracking::kValid) {
        f.stage_ok = true;
        f.hand = math::rotate(math::conj(yaw), grip.pos - sf.head.pos);
        f.hand_dist = math::length(f.hand);
        if (f.hand.y > -kZoneBelowEyes && f.hand.z > kZoneBehindEyes && f.hand_dist < kZoneReach) {
            f.zone = f.hand.x >= 0.0f ? 1 : 2;
        }
    }
    return f;
}

// Stow: the gun's link names the zone's slot, then the engine's instant
// unequip (Inventory_OnHolsterDone -> Inventory_Unequip, no animation, no
// picker), whose holster placement puts it there.
bool stow(uint32_t human, uint8_t *inv, int slot, uint32_t weapon)
{
    uint8_t *link = equipment_link(weapon, human);
    if (link == nullptr) return false;
    record_slot(link, slot);
    Inventory_OnHolsterDone(human, weapon);
    if (u32(inv, runtime_inventory::kPrimary) == weapon) {
        w.refused++;
        MC2VR_LOG("weapons: stow %08X into slot %d refused by the unequip (inv flags %02X busy %08X)", weapon, slot,
                  inv[runtime_inventory::kFlags], u32(inv, runtime_inventory::kBusyWeapon));
        return false;
    }
    w.stows++;
    MC2VR_LOG("weapons: stowed %08X: slot %d holds %08X, hidden %d | frame %llu", weapon, slot,
              slot_weapon(human, slot), hidden(weapon) ? 1 : 0, (unsigned long long)hooks::frame_count());
    return true;
}

// Same-type stow: the held gun's ammo goes to the slotted gun, the held gun
// is consumed. Magazines = its reserve + its clip when full (a partial clip
// is dropped, docs/weapons.md).
bool add_ammo(uint32_t human, uint32_t held, int slot, uint32_t slotted)
{
    const auto *rw = reinterpret_cast<const RuntimeWeapon *>(find(g_Store_RuntimeWeapon, held));
    const uint8_t *wpb = find(g_Store_WeaponProjectileBase, held);
    auto *srw = reinterpret_cast<const RuntimeWeapon *>(find(g_Store_RuntimeWeapon, slotted));
    if (rw == nullptr || wpb == nullptr || srw == nullptr) return false;
    const uint16_t max_clip = *reinterpret_cast<const uint16_t *>(wpb + weapon_projectile_base::kMaxClip);
    const int magazines = rw->reserve + (rw->clip == max_clip ? 1 : 0);
    const unsigned clip = rw->clip, reserve = rw->reserve, before = srw->reserve;
    if (!Inventory_DetachWeapon(held, human)) {
        w.refused++;
        MC2VR_LOG("weapons: ammo add %08X -> slot %d refused by the detach", held, slot);
        return false;
    }
    if (magazines > 0) Weapon_AddAmmo(slotted, magazines);
    Object_DestroyPickup(held);
    w.ammo_adds++;
    MC2VR_LOG("weapons: ammo add %08X (clip %u/%u reserve %u -> %d magazines) into slot %d %08X: reserve %u -> %u, "
              "%08X destroyed | frame %llu",
              held, clip, max_clip, reserve, magazines, slot, slotted, before, srw->reserve, held,
              (unsigned long long)hooks::frame_count());
    return true;
}

// The player's equip (the stock equip, reimpl/weapons/inventory_draw.hpp).
bool equip(uint32_t human, uint8_t *inv, uint32_t weapon, const char *what)
{
    uint8_t *link = equipment_link(weapon, human);
    if (link == nullptr) {
        MC2VR_LOG("weapons: %s %08X: no EquipmentLink", what, weapon);
        return false;
    }
    if (!reimpl::Inventory_EquipWeaponByPlayer(human, weapon, link)) {
        w.refused++;
        MC2VR_LOG("weapons: %s %08X refused by the equip (inv flags %02X busy %08X)", what, weapon,
                  inv[runtime_inventory::kFlags], u32(inv, runtime_inventory::kBusyWeapon));
        return false;
    }
    return true;
}

void draw(uint32_t human, uint8_t *inv, int slot, uint32_t weapon)
{
    if (!equip(human, inv, weapon, "draw")) return;
    w.draws++;
    MC2VR_LOG("weapons: drew %08X from slot %d | frame %llu", weapon, slot, (unsigned long long)hooks::frame_count());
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

// The nearest unowned gun within reach of the palm, from the player's nearby
// pickup candidates (the list the stock pickup prompt reads). miss: the
// closest one beyond reach (m), 0 = none.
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
        const auto *rw = reinterpret_cast<const RuntimeWeapon *>(find(g_Store_RuntimeWeapon, h));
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

void grab(uint32_t human, uint8_t *inv, uint32_t weapon)
{
    // Off the dynamic-object sweep's list while it's ours (the drop marks it again).
    SceneObject_ClearDynamicFlagTree(weapon);
    Inventory_AddWeapon(weapon, human);
    if (!equip(human, inv, weapon, "grab")) return;
    w.grabs++;
    MC2VR_LOG("weapons: grabbed %08X frame %llu", weapon, (unsigned long long)hooks::frame_count());
}

void drop(uint32_t human, uint32_t weapon)
{
    Inventory_DropWeapon(human, weapon);
    w.drops++;
    MC2VR_LOG("weapons: dropped %08X frame %llu", weapon, (unsigned long long)hooks::frame_count());
}

// Releasing the held gun: ammo add, stow, or drop.
void release(uint32_t human, uint8_t *inv, const Frame &f, uint32_t held)
{
    if (f.zone != 0) {
        uint32_t slotted = 0;
        if (const int same = same_type_slot(human, held, f.zone, &slotted)) {
            add_ammo(human, held, same, slotted);
            return;
        }
        if (slot_weapon(human, f.zone) == 0) {
            stow(human, inv, f.zone, held);
            return;
        }
    }
    drop(human, held);
}

// A scene starts (on_weapons_disabled, on_cinematic_mode): the VR slot gun in
// hand returns to a slot by the return rule (return_slots; the normal stow),
// else to the ground.
// A held trigger is released first (Weapon_ReleaseTrigger, as the stock
// switch does), since the unequip refuses while the gun is the busy weapon;
// if the stow is refused anyway, the gun is dropped (the detach clears the
// busy weapon): never left in hand.
void empty_hand_for_scene(uint32_t human, const char *trigger)
{
    uint8_t *inv = find(g_Store_RuntimeInventory, human);
    if (inv == nullptr) return;
    const uint32_t held = u32(inv, runtime_inventory::kPrimary);
    const unsigned long long frame = hooks::frame_count();
    if (held == 0) {
        MC2VR_LOG("weapons: scene start (%s): hand empty | frame %llu", trigger, frame);
        return;
    }
    const uint8_t *link = equipment_link(held, human);
    if (!slot_gun(human, find(g_Store_Equipment, held), link)) {
        MC2VR_LOG("weapons: scene start (%s): %08X in hand isn't a VR slot gun (link flags %02X), left to the "
                  "engine | frame %llu",
                  trigger, held, link != nullptr ? link[equipment_link::kFlags] : 0, frame);
        return;
    }
    const auto *rw = reinterpret_cast<const RuntimeWeapon *>(find(g_Store_RuntimeWeapon, held));
    if (rw != nullptr && (rw->flags26 & 0x10) != 0) {
        Weapon_ReleaseTrigger(held, g_WeaponFloat_MinusOne::get(), 0);
    }
    const SlotReturn r = return_slot(human, held);
    char rule[32];
    return_rule(r, rule, sizeof rule);
    if (r.slot != 0 && stow(human, inv, r.slot, held)) {
        w.scene_stows++;
        MC2VR_LOG("weapons: scene start (%s): %s -> stowed %08X into slot %d | frame %llu", trigger, rule, held, r.slot,
                  frame);
        return;
    }
    drop(human, held);
    w.scene_drops++;
    MC2VR_LOG("weapons: scene start (%s): %s -> dropped %08X%s, hand %08X, visibility mode %u | frame %llu", trigger,
              rule, held, r.slot != 0 ? " (stow refused)" : "", u32(inv, runtime_inventory::kPrimary), u32(inv, 0x28),
              frame);
}

// The player is in cinematic mode (the script PlayerMode, player +0x1b4).
bool in_cinematic_mode(const uint8_t *player) { return player != nullptr && u32(player, player::kCinematicMode) != 0; }

const char *zone_name(int zone) { return zone == 1 ? "slot 1 (right)" : zone == 2 ? "slot 2 (left)" : "none"; }

void log_grip(const char *what, const Frame &f, uint32_t held)
{
    if (!f.stage_ok) {
        MC2VR_LOG("weapons: grip %s (held %08X): no tracked frame | frame %llu", what, held,
                  (unsigned long long)hooks::frame_count());
        return;
    }
    MC2VR_LOG("weapons: grip %s (held %08X): zone %s | hand from HMD right %.2f up %.2f back %.2f dist %.2f m "
              "(zone: up > %.2f, back > %.2f, dist < %.2f) | frame %llu",
              what, held, zone_name(f.zone), f.hand.x, f.hand.y, f.hand.z, f.hand_dist, -kZoneBelowEyes,
              kZoneBehindEyes, kZoneReach, (unsigned long long)hooks::frame_count());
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
    uint8_t held_flags;   // the held link's +8
    bool held_hidden;
};
InvLog g_inv_log{};

void log_inventory(uint32_t human, const uint8_t *inv)
{
    InvLog now;
    std::memset(&now, 0, sizeof now);  // compared bytewise, padding included
    now.human = human;
    now.c = contents(human, inv);
    now.visibility = u32(inv, 0x28);
    now.flags = inv[runtime_inventory::kFlags];
    if (now.c.held != 0) {
        const uint8_t *link = equipment_link(now.c.held, human);
        now.held_flags = link != nullptr ? link[equipment_link::kFlags] : 0;
        now.held_hidden = hidden(now.c.held);
    }
    if (std::memcmp(&now, &g_inv_log, sizeof now) == 0) return;
    g_inv_log = now;
    MC2VR_LOG("weapons: inventory of %08X: hand %08X (link flags %02X hidden %d) | slot 1 %08X | slot 2 %08X | "
              "unslotted %d (%08X) | visibility mode %u, inv flags %02X | frame %llu",
              human, now.c.held, now.held_flags, now.held_hidden ? 1 : 0, now.c.slot[0], now.c.slot[1],
              now.c.unslotted, now.c.first_unslotted, now.visibility, now.flags,
              (unsigned long long)hooks::frame_count());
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

int place_in_slot(uint32_t human, uint32_t weapon, const uint8_t *equipment, uint8_t *link)
{
    if (!slot_gun(human, equipment, link)) return -1;
    const SlotReturn r = return_slot(human, weapon);
    char rule[32];
    record_slot(link, r.slot);
    w.placements[r.slot]++;
    MC2VR_LOG("weapons: holster %08X -> %s%d (%s) | frame %llu", weapon, r.slot != 0 ? "slot " : "no slot ", r.slot,
              return_rule(r, rule, sizeof rule), (unsigned long long)hooks::frame_count());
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
    MC2VR_LOG("weapons: Lua DisableWeapons(%08X)%s | frame %llu", human, vr ? " (the VR player)" : "",
              (unsigned long long)hooks::frame_count());
    if (vr) empty_hand_for_scene(human, "Lua DisableWeapons");
}

void on_cinematic_mode(const uint8_t *player, bool enable, const char *site)
{
    if (player == nullptr) return;
    const bool local = player == Player_GetByIndex(0);
    const bool entering = enable && !in_cinematic_mode(player);
    MC2VR_LOG("weapons: Player_SetCinematicMode(%s) at %s, player %s (character %08X)%s | frame %llu",
              enable ? "on" : "off", site, local ? "0" : "other", u32(player, player::kHuman),
              enable && !entering ? ", already in it" : "", (unsigned long long)hooks::frame_count());
    if (!local || !entering) return;
    const uint32_t human = u32(player, player::kHuman);
    if (kCinematicModeEmptiesHand) {
        empty_hand_for_scene(human, "cinematic mode");
        return;
    }
    // Pending the live check (docs/weapons.md#scenes): what it would do.
    const uint8_t *inv = find(g_Store_RuntimeInventory, human);
    const uint32_t held = inv != nullptr ? u32(inv, runtime_inventory::kPrimary) : 0;
    const SlotReturn r = held != 0 ? return_slot(human, held) : SlotReturn{};
    char rule[32];
    MC2VR_LOG("weapons: cinematic mode entered (not acted on yet): hand %08X would %s (%s), visibility mode %u, inv "
              "flags %02X",
              held, held == 0 ? "stay empty" : r.slot == 1 ? "stow into slot 1" : r.slot == 2 ? "stow into slot 2" : "drop",
              held != 0 ? return_rule(r, rule, sizeof rule) : "-", inv != nullptr ? u32(inv, 0x28) : 0,
              inv != nullptr ? inv[runtime_inventory::kFlags] : 0);
}

bool on_list_primaries(uint32_t human, uint32_t *primaries, int n, int *in_hand)
{
    if (!is_vr_player(human)) return false;
    const uint8_t *inv = find(g_Store_RuntimeInventory, human);
    const uint32_t held = inv != nullptr ? u32(inv, runtime_inventory::kPrimary) : 0;
    uint32_t slot[kSlots] = {slot_weapon(human, 1), slot_weapon(human, 2)};
    const bool held_slot_gun = held != 0 && slot_gun(human, find(g_Store_Equipment, held), equipment_link(held, human));
    // The held gun is saved where a return would put it (0 = lost / none).
    const SlotReturn held_to = held_slot_gun ? return_slot(human, held) : SlotReturn{};
    if (held_to.slot != 0) slot[held_to.slot - 1] = held;
    char rule[32];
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
        } else if (weapon != slot[0] && weapon != slot[1] && weapon != held) {
            unslotted++;
        }
    }
    for (int i = 0; i < n; i++) primaries[i] = out[i];
    *in_hand = -1;
    MC2VR_LOG("weapons: save list: slot 1 %08X, slot 2 %08X; hand %08X %s%s%s%s; %d unslotted left out; %d listed | "
              "frame %llu",
              slot[0], slot[1], held,
              held == 0             ? "(empty)"
              : !held_slot_gun      ? "(not a VR slot gun: stock)"
              : held_to.slot == 1   ? "saved as slot 1"
              : held_to.slot == 2   ? "saved as slot 2"
                                    : "left out",
              held_slot_gun ? " (" : "", held_slot_gun ? return_rule(held_to, rule, sizeof rule) : "",
              held_slot_gun ? ")" : "", unslotted, k,
              (unsigned long long)hooks::frame_count());
    return true;
}

bool picker_locked(uint32_t human)
{
    if (!is_vr_player(human)) return false;
    // A temporary weapon in hand (the designator) may be put away.
    const uint8_t *inv = find(g_Store_RuntimeInventory, human);
    const uint32_t held = inv != nullptr ? u32(inv, runtime_inventory::kPrimary) : 0;
    const uint8_t *link = held != 0 ? equipment_link(held, human) : nullptr;
    return link == nullptr || (link[equipment_link::kFlags] & equipment_link::kTemporary) == 0;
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
        g_grip_down = false;  // re-armed when the hands follow the controllers again
        return;
    }
    g_prompt.human = human;
    const Frame f = read_frame(human);
    if (f.zone != 0) w.zone_frames[f.zone - 1]++;
    if (!f.stage_ok) w.no_stage++;

    const uint8_t *player = Player_GetByIndex(0);
    const float g = tracking::grip(kHand);
    const bool was = g_grip_down;
    g_grip_down = was ? g > kGripRelease : g > kGripPress;
    if (g_grip_down != was) {
        const uint32_t held = u32(inv, runtime_inventory::kPrimary);
        log_grip(g_grip_down ? "press" : "release", f, held);
        if (g_grip_down && in_cinematic_mode(player)) {
            // The scene started with the hand emptied; it stays empty.
            w.scene_presses_ignored++;
            MC2VR_LOG("weapons: grip press ignored: cinematic mode");
        } else if (g_grip_down) {
            w.presses++;
            if (held == 0) {
                const uint32_t slotted = f.zone != 0 ? slot_weapon(human, f.zone) : 0;
                if (slotted != 0) {
                    draw(human, inv, f.zone, slotted);  // a slot draw has priority over ground guns
                } else {
                    float miss;
                    const uint32_t weapon = find_candidate(player, f, &miss);
                    if (weapon != 0) {
                        grab(human, inv, weapon);
                    } else {
                        w.no_candidate++;
                        if (miss > 0.0f && (w.nearest_miss == 0.0f || miss < w.nearest_miss)) w.nearest_miss = miss;
                    }
                }
            }
        } else {
            w.releases++;
            if (held != 0) release(human, inv, f, held);
        }
    }

    // What releasing (or gripping) would do now, for the context-action prompt.
    const uint32_t held = u32(inv, runtime_inventory::kPrimary);
    if (in_cinematic_mode(player)) {
        // No prompt in a scene.
    } else if (held != 0) {
        if (f.zone != 0) {
            uint32_t slotted = 0;
            if (same_type_slot(human, held, f.zone, &slotted) != 0) {
                g_prompt.kind = PromptKind::kAmmo;
                g_prompt.target = slotted;
            } else if (slot_weapon(human, f.zone) == 0) {
                g_prompt.kind = PromptKind::kStow;
                g_prompt.target = held;
            }
        }
    } else if (const uint32_t slotted = f.zone != 0 ? slot_weapon(human, f.zone) : 0) {
        g_prompt.kind = PromptKind::kDraw;
        g_prompt.target = slotted;
    } else {
        float miss;
        if (const uint32_t ground = find_candidate(player, f, &miss)) {
            g_prompt.kind = PromptKind::kGrab;
            g_prompt.target = ground;
        }
    }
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
    if (s.presses == 0 && s.releases == 0 && s.queued == 0 && s.placements[0] + s.placements[1] + s.placements[2] == 0 &&
        s.scene_stows + s.scene_drops + s.scene_presses_ignored == 0)
        return;
    MC2VR_LOG("weapons: grip presses=%u releases=%u | grabs=%u drops=%u nothing in reach=%u (nearest beyond reach "
              "%.2f m) | stows=%u draws=%u ammo adds=%u refused=%u | placements: slot 1=%u slot 2=%u no slot=%u, game "
              "equips holstered=%u | attachment queued frames=%u",
              s.presses, s.releases, s.grabs, s.drops, s.no_candidate, s.nearest_miss, s.stows, s.draws, s.ammo_adds,
              s.refused, s.placements[1], s.placements[2], s.placements[0], s.engine_equips_holstered, s.queued);
    MC2VR_LOG("weapons: scene starts: stowed=%u dropped=%u | grip presses ignored in cinematic mode=%u", s.scene_stows,
              s.scene_drops, s.scene_presses_ignored);
    MC2VR_LOG("weapons: slot 1 %08X (hand in zone %u frames) | slot 2 %08X (zone %u frames) | no tracked frame %u | "
              "prompt frames: stow %u draw %u ammo %u grab %u",
              g_inv_log.c.slot[0], s.zone_frames[0], g_inv_log.c.slot[1], s.zone_frames[1], s.no_stage,
              s.prompt_frames[static_cast<int>(PromptKind::kStow)], s.prompt_frames[static_cast<int>(PromptKind::kDraw)],
              s.prompt_frames[static_cast<int>(PromptKind::kAmmo)], s.prompt_frames[static_cast<int>(PromptKind::kGrab)]);
}

} // namespace mc2vr::weapons
