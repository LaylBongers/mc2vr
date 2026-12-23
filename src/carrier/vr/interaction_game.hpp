// VR interactions, the game side (docs/interaction.md): the core
// (vr/interaction.hpp) fed from the game and tracking, and its prompt handed
// to the game. The provider list is in interaction_game.cpp.
#pragma once

#include <cstddef>
#include <cstdint>

namespace mc2vr::interaction {

// The player's situation (Frame::situation): its base PlayerMode, the one
// mode of the player's list every situation has
// (docs/reverse_engineering/player_modes.md). Providers declare the ones
// they serve.
enum Situation : uint32_t {
    kSituationNone = 0,      // no base mode in the list (a player being set up)
    kSituationOnFoot,        // PlayerModeOnFoot
    kSituationVehicleEnter,  // PlayerModeVehicleEnter: getting in or out
    kSituationVehicle,       // PlayerModeVehicle: in a seat (situation_detail: the vehicle, the seat controller)
};
const char *situation_name(uint32_t situation);

// The stage's engine facts of the latest step (update thread).
struct SituationDetail {
    uint32_t situation = kSituationNone;
    const uint8_t *mode = nullptr;  // the base PlayerMode
    uint32_t subscription = 0;      // a seat: PlayerModeVehicle +0x0c, its event subscription (changes with the seat)
    uintptr_t seat_vtbl = 0;        // a seat: its controller's vtable (the VehicleSeatController_Create variant)
    uint32_t mask = 0;              // the ids the base mode's controls see this frame (the engine's rule)
};
const SituationDetail &situation_detail();

// The VR interaction stage of the player update (update thread):
// Player_FrameUpdate for player 0, right after its prologue (ahead of its early
// exits, so it runs on every player update; inactive without a character; before Player_UpdateModeControls
// (the modes' controls pass). Reads the situation and the per-action enables
// from the player's mode list by the engine's own rule (each mode sees the
// ids it claims that no higher mode claimed; none while input is disabled;
// the PMC strip on foot), builds the frame's input (the tracked character,
// its palms, the stage poses, the actions; fire held = the pad layer's
// threshold) and runs step over the provider list. So a grab or draw is in
// the inventory before the stock controller reads it, as it was when the
// step ran before the player update.
void on_player_update(uint8_t *player);


// Player_SetContextAction (reimplemented), update thread, for each player
// before its prompt is stored, with the game's offer (*id, 0 = none; the
// vanilla weapon pickup already dropped, weapons::on_context_offer). For the
// tracked character with a prompt and no game offer: puts the prompt under
// id 18 (StowHVT, which the on-foot press ignores) and writes its text; true
// then. A game offer (enter vehicle, grapple...) wins: false. resend: the
// prompt changed while (id, target) may not have, so it must be sent again.
bool on_context_action(const uint8_t *player, int *id, uint32_t *target, char *text, size_t text_size, bool *resend);

} // namespace mc2vr::interaction
