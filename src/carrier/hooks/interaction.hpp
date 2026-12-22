// The VR interactions' place in the player update (docs/interaction.md
// "Where in the frame").
#pragma once

namespace mc2vr::hooks {

// Player_FrameUpdate's call of Player_UpdateModeControls (0x006a0839; EDI =
// player): the interaction stage, for player 0, before the modes' controls
// pass. InGameShellState_FramePipeline right after its players' update
// (0x004c9816): the inactive step on frames the stage didn't run.
void install_interaction();

} // namespace mc2vr::hooks
