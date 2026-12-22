// VR weapons' frame hooks (docs/weapons.md frame placement).
#pragma once

namespace mc2vr::hooks {

// InGameShellState_FramePipeline call sites: Player_FrameUpdate (0x004c9811;
// grab and drop, before the controller reads the inventory) and
// CameraTable_FillLoop (0x004c993a; after the animation, before the
// attachment pass: queue the player's attachments).
void install_weapons();

} // namespace mc2vr::hooks
