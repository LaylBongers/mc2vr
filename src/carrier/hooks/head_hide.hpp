// The first-person head hide's frame hook (docs/head_hiding.md).
#pragma once

namespace mc2vr::hooks {

// InGameShellState_FramePipeline right after its call of CameraTable_FillLoop
// returns (0x004c993f, the next call): the cameras, CamHuman_Update's
// first-person view among them, have run for the frame (vr/head_hide.hpp).
void install_head_hide();

} // namespace mc2vr::hooks
