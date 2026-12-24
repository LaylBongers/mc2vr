// VR weapons (docs/weapons.md): weapons held in the tracked hands, kept in two
// VR slots (right shoulder, left shoulder).
//
// The VR player is the local player's character (player 0's +0x20), always.
// Its guns (Equipment type 0, temporary links excepted: "VR slot guns") live
// in the engine's own state: owned (an EquipmentLink), and either in the hand
// or holstered. A holstered VR slot gun is in a VR slot: the reimplemented
// holster placement (reimpl/weapons/inventory_holster.hpp) gives it the stock
// no-slot attach (hidden, parent 0, link +4 = 0) and records its slot in the
// link's padding (+9 = slot 1 / 2, +0xa = u16 'VR'; never read or initialised
// by the engine, docs/reverse_engineering/weapon_inventory.md). A gun with no
// free slot stays hidden in no slot (stock no-slot), unreachable. Only the
// player draws: the reimplemented draw primitives (inventory_draw.hpp) don't
// draw the VR player's guns for game code. The hand interactions (zones,
// grab, stow, draw, drop) need the tracked hand.
#pragma once

#include <cstddef>
#include <cstdint>

namespace mc2vr::interaction {
class Provider;
}

namespace mc2vr::weapons {

// Two hands (docs/weapons.md "Two hands"): either hand grabs, draws, stows,
// drops and fires; each of the VR player's in-hand guns is flagged in hand
// (EquipmentLink +8 bit 1) and carries its hand in the link's padding (+9 bit
// 7 = left, next to the slot bits 0-1). inv +0 is the active gun: the one put
// into a hand or fired last. Hand indices are tracking's.
inline constexpr int kLeftHand = 0, kRightHand = 1;

// The local player's character (player 0's +0x20); no tracking condition.
bool is_vr_player(uint32_t human);

// A gun that lives in the VR slots: the VR player's, Equipment type 0, not a
// temporary link (flag 2).
bool slot_gun(uint32_t human, const uint8_t *equipment, const uint8_t *link);

// The holster placement (reimplemented Inventory_AttachToHardpoint's holster
// branch, Inventory_AttachToHolster), update thread: for a VR slot gun being
// holstered, chooses its VR slot by the return rule and records it in the
// link: a gun whose link names a slot (its "taken from" tag, kept while held;
// an explicit stow names the zone's slot) goes only to that slot if it's
// free, else none; an untagged gun takes the first free slot (1, then 2),
// else none (0, the record cleared). The caller then gives it the stock
// no-slot attach. -1 = not a VR slot gun: stock placement.
int place_in_slot(uint32_t human, uint32_t weapon, const uint8_t *equipment, uint8_t *link);

// The parent hardpoint a stowed (invisible) gun stays linked to: the chest
// bone, so it moves and hibernates with the character.
uint32_t stow_parent();

// ---- two hands, for the reimplemented engine functions ------------------------

// The hand a link in hand is held by (its padding's hand bit; right without
// a VR record).
int link_hand(const uint8_t *link);
// Records the hand in the link's padding (keeps the slot tag).
void set_link_hand(uint8_t *link, int hand);
// The human-side hardpoint of the hand attach (reimplemented equip and
// Inventory_AttachToHardpoint's hand branch): the left palm helper (FA761573,
// bone 61) for a VR slot gun whose link names the left hand, else the
// Equipment's EquipRemote (+0x10; bone 83, the right palm helper).
uint32_t hand_hardpoint(uint32_t human, const uint8_t *equipment, const uint8_t *link);
// The VR player's VR slot gun in hand `hand`, not counting except; 0 = none
// (and for every other human).
uint32_t gun_in_hand(uint32_t human, int hand, uint32_t except = 0);
// weapon is in one of the VR player's hands (link flag 1); false for every
// other human.
bool held_in_hand(uint32_t human, uint32_t weapon);
// The VR player's shots with gun follow a tracked hand rather than the view:
// the HMD is in use (render_size::hmd_in_use) and the VR player is on foot
// (every gun it can fire is in a hand), or it holds gun in a hand in a seat.
// False for seat weapons (camera-aimed) and without the HMD. For the HUD
// (reimpl/hud/hud_weapons_poll, the Vr script module); update thread.
bool hand_aimed(uint32_t gun);
// The HUD's per-hand weapon data (docs/gun_panels.md "Per-hand data"): true
// while the HMD is in use (render_size::hmd_in_use) and owner is the VR
// player, out[hand] = its VR slot gun in that hand (gun_in_hand; 0 = empty
// hand). False otherwise (out zeroed): the HUD publishes the stock vars only.
// For the reimplemented HUD publishers (reimpl/hud/ammo_state,
// reimpl/hud/hud_weapons_poll); update thread.
bool hud_hand_guns(uint32_t owner, uint32_t out[2]);
// The VR player's other in-hand gun (not weapon), 0 = none / other humans.
uint32_t other_hand_gun(uint32_t human, uint32_t weapon);
// The busy weapon (inv +0x20) is the VR player's in-hand gun in the OTHER
// hand than `affected` (0 = an operation affecting no in-hand gun), so an
// inventory or trigger operation on affected goes ahead (the per-weapon busy
// rule of two hands). False for every other human.
bool other_hand_busy(uint32_t human, uint32_t busy, uint32_t affected);
// Weapon_ReleaseTrigger cleared inv +0x20: the other in-hand gun, if its
// trigger is still held or it's reloading, becomes the busy weapon (log).
void on_busy_released(uint32_t human, uint8_t *inv);
// inv +0 (the active gun) changed from -> to in a reimplemented engine
// function (log).
void on_active_changed(uint32_t human, uint32_t from, uint32_t to, const char *why);
// The VR player's active weapon (inv +0) is a temporary weapon (the airstrike
// designator), which the stock controller drives: a VR slot gun put into or
// fired by the other hand doesn't take inv +0 from it (the reimplemented
// equip, the trigger module). False for every other human.
bool temporary_active(uint32_t human, const uint8_t *inv);

// Inventory_EquipWeapon from game code holstered a VR slot gun instead of
// drawing it (log).
void on_engine_equip_holstered(uint32_t human, uint32_t weapon);

// Weapon_UpdateFire, update thread: the weapon's owner holds it in a tracked
// hand, so the weapon aims along its own barrel. Its shot direction is the
// muzzle's forward axis, and it fires on the trigger without waiting for the
// stance-raise animation (the stance and aim-ready gates are for the stock
// upper-body aim, which the tracked body replaces).
bool barrel_aim(uint32_t owner);

// Weapon_UpdateScatter (reimplemented), update thread, for a weapon whose
// owner holds it in a tracked hand (barrel_aim; docs/weapons.md "Scatter"):
// the scatter clamp range. The VR player never enters aim mode (no LT, no
// physical-crouch detection); the front grip takes its place:
//   - a gun with a two-handed grip (support_grip: not a one-handed class),
//     held with both hands: the aimed range; in one hand: the normal range;
//   - a gun without one (pistol, SMG classes): always the aimed range.
// The aimed range is the tighter of the normal and the aim-mode range per
// bound, so the RPG and the coilgun, whose aim-mode pair is wider, never get
// worse than their normal one. record: the WeaponScatter record (logged on
// change, with the case).
struct ScatterRange {
    float min, max;
};
ScatterRange scatter_range(uint32_t gun, const void *record, ScatterRange normal, ScatterRange aim);

// Player_UpdateAimRay (reimplemented), update thread, once per player per
// frame (docs/weapons.md "Aim ray"): for the local player whose body follows
// the trackers, on foot (riding: the ray's ignore is a vehicle), out of
// cinematic mode, with a VR slot gun in hand as the active gun (inv +0, the
// one put into a hand or fired last; not hidden): writes the ray as that
// gun's muzzle and its forward axis (the barrel aim of Weapon_UpdateFire;
// last frame's attachment pose) and returns true. False: the stock camera
// ray (empty hands, the airstrike designator, no tracking, other players).
bool aim_ray(const uint8_t *player, bool riding, float origin[3], float dir[3]);
// After the ray's raycast was issued, with the aim point the call returned
// (*aim_point, last frame's hit along last frame's ray; may be null): the
// window's ray statistics and the source-change log.
void on_aim_ray(const uint8_t *player, const float *aim_point);

// Inventory_SwitchPrimary (reimplemented): the VR player's weapons change
// only by grab, stow, draw and drop; the stock picker (RB, D-pad right,
// scripts, commands) is refused, except while a temporary weapon (the
// airstrike designator) is in hand, so its removal can put it away.
bool picker_locked(uint32_t human);

// No gun in hand through a scene (docs/weapons.md#scenes). When a scene
// starts for the VR player, the VR slot guns in both hands go into VR slots
// by the return rule as one batch (return_slots; the normal stow): each
// tagged gun only to its own slot if free, an untagged one to the first free
// slot no tagged gun of the batch owns; the rest are dropped
// (Inventory_DropWeapon). A temporary weapon in hand (the designator) is left
// to the engine. The scene starts are the engine's own:
//   - Lua Human.DisableWeapons (the reimplemented LuaHuman_DisableWeapons,
//     before its body's instant unequip): the HQ, scripted sequences;
//   - Player_SetCinematicMode entering cinematic mode (the script PlayerMode;
//     its two call sites, before the call): cutscenes. Logged only (what it
//     would do) until a live run shows the vehicle-hijack QTE doesn't enter
//     it (kCinematicModeEmptiesHand).
// Vehicle seats call neither (a seat only changes the weapons' visibility).
void on_weapons_disabled(uint32_t human);
// player: the player record the call is for (EAX); enable: its first argument.
void on_cinematic_mode(const uint8_t *player, bool enable, const char *site);

// The save (docs/weapons.md#saves): LuaHuman_GetAllWeapons (reimplemented),
// the save script's only read of the player's weapons, lists primaries[0, n)
// (0 = empty) in the walk's order with *in_hand the held one's index (-1 =
// none), and the load gives list position 1 then 2 (slot 1, then slot 2).
// For the VR player this rewrites the list in slot order: slot 1's gun, then
// slot 2's, the held VR slot guns (both hands, one return_slots batch) where
// the return rule would put them (own slot if tagged and free, the first free
// one if untagged) or left out (lost, like a drop; never more than 2
// primaries); unslotted guns
// are left out (unreachable, the same rule); weapons that aren't VR slot
// guns (temporary links) follow in stock order. *in_hand becomes -1.
// Returns false (list untouched) for every other human. Live state isn't
// changed.
bool on_list_primaries(uint32_t human, uint32_t *primaries, int n, int *in_hand);

// The hands' weapon interactions, as a provider of the VR interaction system
// (vr/interaction.hpp; docs/weapons.md, docs/interaction.md), in
// weapons_provider.cpp; its engine calls are weapons.cpp's
// (vr/weapons_engine.hpp). Update thread.
//   - Interactables: the other hand's gun at its support geometry (its
//     off-hand point, else its barrel segment; none for one-handed classes,
//     vr/support_grip.hpp), priority 30; the gun in each VR slot, active for
//     a hand in that slot's shoulder zone (vr/body_zones.hpp: right shoulder
//     slot 1, left slot 2, whichever hand), priority 20; each unowned ground
//     gun at its grip, active within kReach of the palm, priority 10 (the
//     nearest wins).
//   - Activate: grip the other hand's gun with both hands (two_hand_grip),
//     draw the slot's gun into the hand, or grab the ground gun.
//   - Holds: the VR slot gun in a hand, with its release preview; a support
//     grip.
//   - Release while holding a gun: in a zone, add its ammo to a same-type
//     slotted gun (consuming it), else stow it into the zone's slot if that's
//     empty; anywhere else (or the slot taken by another type) drop it.
//     Releasing a support grip ends it.
//   - hold_update (the hand's fire): fires that hand's gun through the
//     engine's own trigger functions, as the stock controller's RT block does
//     for inv +0 (stance raise, Weapon_PullTrigger from the second held frame,
//     which makes the gun the active one; instant auto-reload; dry fire;
//     Weapon_ReleaseTrigger on release).
//   - Prompts: "Grab <gun>", "Draw <gun>"; releasing: "Stow <gun>", "Take ammo".
//   - Serves the on-foot situation only. The engine gates it like the
//     gamepad (grab by RB's enable, fire by RT's: binoculars, PDA, cinematic
//     mode, input disabled, the PMC; docs/interaction.md). Suspends both
//     hands with no inventory, and the hand holding a temporary weapon (the
//     designator, the stock controller's) as a stock item (vr/controls.cpp
//     feeds that hand's fire to RT).
//   - Logs the VR player's inventory on change (both hands, the active and
//     busy guns, slots, unslotted guns, visibility mode inv +0x28, flags inv
//     +0x2c), every frame.
interaction::Provider &interaction_provider();

// Player_SetContextAction (reimplemented), update thread, for each player
// before its prompt is stored: for the player whose hands follow the
// controllers, drops the vanilla weapon pickup offer (ids 2 / 3; VR grabs
// instead). True if it dropped one. The VR prompt itself is the interaction
// system's (interaction::on_context_action).
bool on_context_offer(const uint8_t *player, int *id, uint32_t *target);

// The two-handed grip (docs/weapons.md "Two-handed grip"), update thread: the
// free hand gripping the other hand's gun at its off-hand point or a point on
// its barrel. Pose only
// (vr/full_body realises it: the main hand aims the gun at the support hand,
// the support hand is pinned to the grab point); no inventory state. False
// when no support grip is held, or its gun is no longer in the main hand.
struct TwoHandGrip {
    int main;       // the hand holding the gun (kLeftHand / kRightHand); the other supports
    uint32_t gun;
    float grab[3];  // the grab point, weapon space (the gun frame == the main palm frame), m
};
bool two_hand_grip(TwoHandGrip *out);
// The gun has a two-handed grip at all (its support geometry isn't none: not a
// one-handed class, and an off-hand point or a resolved muzzle).
bool has_two_hand_grip(uint32_t gun);

// The gun's off-hand point (its second-hand hardpoint; docs/weapons.md
// "Two-handed grip"): the Equipment's Offhand Local (+0x14) if it resolves on
// the gun, else the first known off-hand node name / hash that does. Returns
// its hash (0 = none) and writes its weapon-space position and the source
// (the field, or the node's name). Update thread (hardpoint getters).
uint32_t offhand_point(uint32_t gun, float out[3], const char **source);

// Update thread, after the animation, before the attachment pass: queues the
// tracked character, so its attached weapon follows the hand every frame (the
// stock queue follows the character's world pose only).
void on_before_attachments();

// 10 s window report (poller: asks; the next on_before_attachments logs it).
void report_window();

} // namespace mc2vr::weapons
