// VR weapons, internal: the engine inventory glue (weapons.cpp) as the
// weapons interaction provider (weapons_provider.cpp) uses it. Not for other
// code: the public surface is weapons.hpp. Update thread.
//
// weapons.cpp owns the engine side: the VR record in the EquipmentLink, the
// slot queries, the return rule, the placement and save hooks, the active and
// busy gun, and the engine calls behind every hand action (equip, stow, ammo
// add, drop, the per-hand trigger). The provider owns the hand side: what a
// hand can grab, the zones, the two-handed grip, and which engine call a
// grab or release makes.
#pragma once

#include <cstddef>
#include <cstdint>

#include "game/weapons.hpp"
#include "vr/interaction.hpp"
#include "vr/vec_math.hpp"
#include "vr/weapons.hpp"
#include "window_report.hpp"

namespace mc2vr::weapons::engine {

inline constexpr int kHands = 2;  // tracking's indices: 0 left, 1 right (kLeftHand, kRightHand)
static_assert(kHands == interaction::kHands && kLeftHand == interaction::kLeft && kRightHand == interaction::kRight);
inline constexpr int kSlots = 2;  // slot 1 over the right shoulder, slot 2 over the left
inline const char *const kHandName[kHands] = {"left", "right"};

// The 10 s window, per hand where it applies (update thread; weapons.cpp
// logs it from its frame tick when the poller asks).
struct Window {
    uint32_t grabs[kHands], drops[kHands];
    uint32_t stows[kHands], draws[kHands], ammo_adds, refused;
    uint32_t pulls[kHands], dry_fires[kHands], reloads[kHands], trigger_frames[kHands];
    uint32_t active_changes, busy_handovers, kept_temporary_active;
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
extern WindowReport<Window> g_window;
inline Window &window() { return g_window.w; }

// ---- engine access ----
uint8_t *find(uintptr_t store, uint32_t handle);
inline uint32_t u32(const uint8_t *p, uintptr_t off) { return *reinterpret_cast<const uint32_t *>(p + off); }
inline uint32_t &u32(uint8_t *p, uintptr_t off) { return *reinterpret_cast<uint32_t *>(p + off); }
unsigned long long frame();
// The local player's character (player 0's +0x20).
uint32_t vr_player();
// The VR player while its hands follow the controllers, else 0.
uint32_t tracked_human();
game::RuntimeWeapon *runtime_weapon(uint32_t weapon);
uint8_t *equipment_link(uint32_t weapon, uint32_t human);
bool hidden(uint32_t weapon);
// A hardpoint of the gun in weapon space (Object_GetHardpointLocalMatrix).
bool hardpoint_local(uint32_t gun, uint32_t hash, math::Vec3 *out);
uint32_t gun_template(uint32_t gun);
// The player is in cinematic mode (the script PlayerMode, player +0x1b4).
bool in_cinematic_mode(const uint8_t *player);

// ---- the inventory ----
// The VR player's in-hand VR slot guns, out[hand] (0 = empty hand): the
// hand record's gun sources.
void hand_guns(uint32_t human, uint32_t out[kHands]);
// The gun in VR slot `slot` (1, 2), 0 = empty; except doesn't count.
uint32_t slot_weapon(uint32_t human, int slot, uint32_t except = 0);
// The slot holding a gun of the held gun's type, the zone's own first; 0 =
// none (*slotted = that gun).
int same_type_slot(uint32_t human, uint32_t held, int zone, uint32_t *slotted);
// The active weapon (inv +0) is a temporary weapon (an airstrike designator,
// held by the support slot's hand): its link, or nullptr.
const uint8_t *temporary_active_link(uint32_t human, const uint8_t *inv);
// An unowned primary gun (a ground grab candidate).
bool ground_gun(uint32_t weapon);
// Logs the VR inventory when it changed (both hands, the active and busy
// guns, slots, unslotted guns, visibility mode, flags).
void log_inventory(uint32_t human, const uint8_t *inv);

// ---- the hand actions' engine calls (each logs) ----
// Into the hand through the player's equip (the ground gun added first).
void grab(uint32_t human, uint8_t *inv, uint32_t weapon, int hand);
void draw(uint32_t human, uint8_t *inv, int slot, uint32_t weapon, int hand);
// The link names the slot, then the engine's instant unequip; false = refused.
bool stow(uint32_t human, uint8_t *inv, int slot, uint32_t weapon, int hand);
// The held gun's ammo into the slotted one, the held gun consumed; false = refused.
bool add_ammo(uint32_t human, uint8_t *inv, uint32_t held, int slot, uint32_t slotted, int hand);
void drop(uint32_t human, uint8_t *inv, uint32_t weapon, int hand);
// Weapon_ReleaseTrigger if the gun's trigger is held.
void release_trigger(uint32_t weapon);
// One hand's fire edges for the gun it holds (gun 0: none, the hand's
// trigger state starts afresh): the stock RT block per hand. inv may be null
// (an inactive frame's release edge).
void update_trigger(uint32_t human, uint8_t *inv, int hand, uint32_t gun, const interaction::Edge &fire);
// An empty hand: its trigger state starts afresh.
void reset_trigger(int hand);

// ---- from the provider (weapons_provider.cpp) ----
// A support grip is held (the window's "holding").
bool support_on();

} // namespace mc2vr::weapons::engine
