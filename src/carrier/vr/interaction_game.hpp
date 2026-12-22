// VR interactions, the game side (docs/interaction.md): the core
// (vr/interaction.hpp) fed from the game and tracking, and its prompt handed
// to the game. The provider list is in interaction_game.cpp.
#pragma once

#include <cstddef>
#include <cstdint>

namespace mc2vr::interaction {

// Update thread, before Player_FrameUpdate: builds the frame's input (the
// tracked character, its palms, the stage poses, the actions; fire held =
// the pad layer's threshold) and runs step over the provider list.
void on_before_player_update();

// Player_SetContextAction (reimplemented), update thread, for each player
// before its prompt is stored, with the game's offer (*id, 0 = none; the
// vanilla weapon pickup already dropped, weapons::on_context_offer). For the
// tracked character with a prompt and no game offer: puts the prompt under
// id 18 (StowHVT, which the on-foot press ignores) and writes its text; true
// then. A game offer (enter vehicle, grapple...) wins: false. resend: the
// prompt changed while (id, target) may not have, so it must be sent again.
bool on_context_action(const uint8_t *player, int *id, uint32_t *target, char *text, size_t text_size, bool *resend);

} // namespace mc2vr::interaction
