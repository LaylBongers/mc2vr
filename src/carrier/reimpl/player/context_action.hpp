// Player_SetContextAction (0x006a0be0) — reimplementation.
//
// STATUS: transcribed (2026-12-22) from the disassembly; not live-verified yet.
// Ghidra plate: Player_SetContextAction. Notes:
// docs/reverse_engineering/context_action.md, docs/weapons.md.
// Original: ESI = player, EAX = target, stack = action id, ret 4; one call
// site, 0x006a093e in Player_FrameUpdate, with the highest-priority offer of
// the player's PlayerModes.
// Entry: game::Player_SetContextAction (hooks/reimpl.cpp).
//
// Stores the player's context action (+0x88 id, +0x8c target) and, when it
// changed, withdraws the old prompt from the HUD script and sends the new one
// with its text: the localization tag for the id, with the target's name
// (display-name store record +0) for pickups, vehicles and exit, the
// "[neut]" prefix for an unarmed grapple, the script's own text for id 16.
//
// VR (the player whose body follows the trackers): the vanilla weapon pickup
// (2 / 3) isn't offered (weapons::on_context_offer); when the game offers
// nothing else, the hands' interaction prompt (interaction::on_context_action,
// docs/interaction.md "Prompt seam") fills the slot, stored under id 18
// (which the on-foot press ignores) and sent with its own text: literal words
// around
// the gun's [0x<hash>] name tag ("Stow [0x...]"), which the HUD's text
// expander passes through verbatim around the resolved name
// (docs/reverse_engineering/context_action.md). A change of the prompt's kind
// re-sends even when (id, target) are unchanged.
//
// Deviations: snprintf (C runtime) for _snprintf, into 0x100-byte buffers
// (the same 255-character limit); an armed grapple with a named target sends
// "" where the original sends its uninitialised buffer.
//
// Calls (original): ContextActionMessage_Remove, ContextAction_IsVehicle,
// FUN_0069b720 (VM stub), ComponentStore_Find, _snprintf,
// ContextActionMessage_Send.
// Writes: player +0x88, +0x8c.
#pragma once

#include <cstdint>

namespace mc2vr::reimpl {

void Player_SetContextAction(uint8_t *player, uint32_t target, int id);

} // namespace mc2vr::reimpl
