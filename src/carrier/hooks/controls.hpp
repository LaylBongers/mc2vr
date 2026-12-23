// The player's input queries answered with the VR commands (vr/controls.hpp,
// docs/input_injection.md). Each has the engine query's signature and
// replaces it at the call sites where the query means that command
// (hooks/reimpl.cpp kCallSites): it asks the original, then adds the VR
// command when the binding is the VR player's and enables the ids, as the
// original gates the pad.
#pragma once

#include "game/input.hpp"

namespace mc2vr::hooks {

// Input_GetAxis at ControllerPlayer_UpdateOnFoot's move-stick reads: the
// pad's axis plus the move command, clamped to -1..1.
float OnFoot_MoveAxis(game::InputBinding *binding, int id_pos, int id_neg);

// Input_WasPressed / Input_WasReleased of id 5 where it means "use": the
// pad's edge or the use command's.
bool Use_WasPressed(game::InputBinding *binding, int id);
bool Use_WasReleased(game::InputBinding *binding, int id);

} // namespace mc2vr::hooks
