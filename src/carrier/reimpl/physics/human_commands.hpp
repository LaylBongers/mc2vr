// HumanPhysics_ApplyCommand's dispatch, with the commands the engine lacks
// (game/character.hpp char_cmd): at its one call site
// (PhysicsActor_DispatchMessages 0x00404a16, hooks/reimpl.cpp kCallSites).
//   - kSprintOff: clears the actor's sprint flag (+0x15d), the opposite of
//     command 5's case (the VR sprint toggle, vr/controls.hpp);
//   - every other command: the original.
// Also notes the VR player's human actor as its commands are applied (the
// controller posts some every frame on foot), for the sprint flag's reader.
#pragma once

#include <cstdint>

#include "game/character.hpp"

namespace mc2vr::reimpl {

void HumanPhysics_ApplyCommand(uint8_t *actor, const game::CharCmd *cmd);

// The VR player's sprint flag, from its human actor as last seen applying a
// command for it within the last few frames; false when not seen.
bool player_sprinting();

// The VR player's human physics actor, as last seen applying a command for it
// within the last few frames (still the player's character); null when not seen.
uint8_t *player_actor();

}  // namespace mc2vr::reimpl
