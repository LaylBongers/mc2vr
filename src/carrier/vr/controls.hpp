// VR controls (docs/input_injection.md, docs/weapons.md): the motion
// controllers' buttons as the game's logical pad input.
#pragma once

#include "game/input.hpp"

namespace mc2vr::controls {

// PadState_UpdateMasks (reimpl/input/pad_masks.cpp), update thread, before the
// masks are built from the pad's bytes: merges the controllers' buttons into
// the primary player's pad (each byte the larger of the pad's and ours), so a
// gamepad keeps working beside them. In first person with an HMD only.
//   - right trigger -> RT, only while the weapon in hand is one VR doesn't
//     fire itself (the airstrike designator, weapons::stock_trigger); the
//     VR slot guns are fired per hand by vr/weapons.cpp
void on_pad_bytes(game::PadState *pad);

// 10 s window report.
void report_window();

} // namespace mc2vr::controls
