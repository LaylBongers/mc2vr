// VR controls (docs/interaction.md "Input", docs/input_injection.md): the
// game commands that have no VR-native form, as the game's logical pad input.
//
// VR-native interactions (grab, hold, stow, draw, support grip, per-hand
// fire; later steering, grenades, the PDA) are the interaction system's
// (vr/interaction.hpp): it reads the semantic actions directly and calls the
// engine functions that own each decision. Everything else reaches the game
// through its own logical pad layer, by a table of semantic action ->
// logical pad id (kBindings in controls.cpp), each under a condition. Today
// one entry: the right fire action -> RT while the interaction system has the
// right hand suspended by a stock item (the airstrike designator, a temporary
// weapon), until it gets a VR interaction.
#pragma once

#include "game/input.hpp"

namespace mc2vr::controls {

// PadState_UpdateMasks (reimpl/input/pad_masks.cpp), update thread, before the
// masks are built from the pad's bytes: merges each binding whose condition
// holds into the primary player's pad (each byte the larger of the pad's and
// ours), so a gamepad keeps working beside them. While the body follows the
// trackers only.
void on_pad_bytes(game::PadState *pad);

// 10 s window report.
void report_window();

} // namespace mc2vr::controls
