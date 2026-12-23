// PadState_UpdateMasks (0x004fb2b0) — reimplementation.
//
// STATUS: transcribed (2026-12-22) from the disassembly; not live-verified yet.
// Ghidra plate: PadState_UpdateMasks. Notes: docs/reverse_engineering/pad_input.md.
// Original: ESI = pad state, no stack arguments; called per pad (4) per frame
// from Input_FrameUpdate (0x004fb723), after the pad's bytes are read from
// its device and the keyboard mapping.
// Entry: game::PadState_UpdateMasks (hooks/reimpl.cpp).
//
// Builds the pad's held mask from its bytes (> 0x80 = down), the pressed and
// released masks against the previous held mask, copies the any-input flag,
// and latches which input device is active (g_PadInputActive /
// g_PadInputDevice) when something besides id 0 is pressed.
//
// VR: before the masks, controls::on_pad_bytes samples this frame's VR
// commands and merges the designator's RT binding into the primary player's
// pad (docs/input_injection.md).
//
// Calls (original): __allshl (native 64-bit shifts here).
// Writes: the pad state's masks and any-input byte; g_PadInputActive,
// g_PadInputDevice.
#pragma once

#include "game/input.hpp"

namespace mc2vr::reimpl {

void PadState_UpdateMasks(game::PadState *pad);

} // namespace mc2vr::reimpl
