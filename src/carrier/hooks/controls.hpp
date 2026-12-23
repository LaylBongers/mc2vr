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

// Input_WasPressed / Input_WasReleased / Input_IsDown of the ids the VR button
// commands stand in for, at the sites where the id means that command (id 5:
// use; id 0x13: sprint): the pad's state or the command's.
bool Button_WasPressed(game::InputBinding *binding, int id);
bool Button_WasReleased(game::InputBinding *binding, int id);
bool Button_IsDown(game::InputBinding *binding, int id);

} // namespace mc2vr::hooks
