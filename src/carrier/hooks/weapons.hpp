// VR weapons' frame hooks (docs/weapons.md frame placement).
#pragma once

namespace mc2vr::hooks {

// InGameShellState_FramePipeline's call of CameraTable_FillLoop (0x004c993a;
// after the animation, before the attachment pass: queue the player's
// attachments) and the two Player_SetCinematicMode call sites (the scene
// rule). The hands' grab, stow, draw and drop run in the interaction stage
// (hooks/interaction.hpp); the slots themselves live in the reimplemented
// inventory functions (hooks/reimpl.cpp).
void install_weapons();

} // namespace mc2vr::hooks
