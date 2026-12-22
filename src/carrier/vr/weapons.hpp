// VR weapons (docs/weapons.md): weapons held in the tracked hand, kept in two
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

namespace mc2vr::weapons {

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

// Inventory_EquipWeapon from game code holstered a VR slot gun instead of
// drawing it (log).
void on_engine_equip_holstered(uint32_t human, uint32_t weapon);

// Weapon_UpdateFire, update thread: the weapon's owner holds it in a tracked
// hand, so the weapon aims along its own barrel. Its shot direction is the
// muzzle's forward axis, and it fires on the trigger without waiting for the
// stance-raise animation (the stance and aim-ready gates are for the stock
// upper-body aim, which the tracked body replaces).
bool barrel_aim(uint32_t owner);

// Inventory_SwitchPrimary (reimplemented): the VR player's weapons change
// only by grab, stow, draw and drop; the stock picker (RB, D-pad right,
// scripts, commands) is refused, except while a temporary weapon (the
// airstrike designator) is in hand, so its removal can put it away.
bool picker_locked(uint32_t human);

// No gun in hand through a scene (docs/weapons.md#scenes). When a scene
// starts for the VR player while it holds a VR slot gun, the gun goes into a
// VR slot by the return rule (place_in_slot; the normal stow): its own slot
// if tagged and free, the first free one if untagged; else it's dropped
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
// slot 2's, the held VR slot gun where the return rule would put it (its own
// slot if tagged and free, the first free one if untagged) or left out (lost,
// like a drop); unslotted guns
// are left out (unreachable, the same rule); weapons that aren't VR slot
// guns (temporary links) follow in stock order. *in_hand becomes -1.
// Returns false (list untouched) for every other human. Live state isn't
// changed.
bool on_list_primaries(uint32_t human, uint32_t *primaries, int n, int *in_hand);

// Update thread, before Player_FrameUpdate.
//   - Logs the VR player's inventory on change (hand, slots, unslotted guns,
//     visibility mode inv +0x28, flags inv +0x2c, the held link's flags).
//   - The tracked right hand's grip (hold). The slot zones (stow and draw
//     alike) test the tracked right controller against the tracked head:
//     above roughly shoulder height and behind the eyes' plane, the side
//     picking slot 1 (right) or 2 (left).
//     - Press with an empty hand: draw the gun in the zone's slot, else grab
//       the nearest unowned gun within reach of the palm.
//     - Release while holding: in a zone, add its ammo to a same-type
//       slotted gun (consuming it), else stow it into the zone's slot if
//       that's empty; anywhere else (or the slot taken by another type) drop it.
//   - Decides this frame's weapon prompt (on_context_action).
//   - In cinematic mode (player +0x1b4) the hand doesn't draw or grab: the
//     scene started with it emptied (on_cinematic_mode).
void on_before_player_update();

// Player_SetContextAction (reimplemented), update thread, for each player
// before its prompt is stored. For the player whose body follows the
// trackers: drops the vanilla weapon pickup (ids 2 / 3) and, when the
// tracked hand has a prompt, puts it in their place under id 18 (which the
// on-foot press ignores) and writes its display text ("Stow <gun>",
// "Draw <gun>", "Take ammo", "Grab <gun>"; literal words around a name tag)
// into text; returns true then. resend: the text changed while (id, target)
// may not have, so the prompt must be sent again.
bool on_context_action(const uint8_t *player, int *id, uint32_t *target, char *text, size_t text_size, bool *resend);

// Update thread, after the animation, before the attachment pass: queues the
// tracked character, so its attached weapon follows the hand every frame (the
// stock queue follows the character's world pose only).
void on_before_attachments();

// 10 s window report.
void report_window();

} // namespace mc2vr::weapons
