// MovieWidget_Draw (0x006219a0) — reimplementation.
//
// Ghidra plate: MovieWidget_Draw. Notes: docs/menus.md,
// docs/reverse_engineering/menus.md.
// Original: thiscall(Widget *w, void *screenInfo), ret 4; build thread,
// MovieWidget_vtbl (0x00bbc9d8) +0x04 Draw. Looks up the widget's Bink slot
// by handle (w+0x138) and submits it through Bink_DrawSlot (0x0070a4d0).
//
// VR: while hud::layout_16x9() is active, keeps the Bink slot's cached pixel
// rect synced with the widget's laid-out 1920x1080 pixelRect (MovieWidget_Play
// only copies it once at playback start, and Bink_RescaleOverlayRects rescales
// it on resize).
#pragma once

#include "game/gui.hpp"

namespace mc2vr::reimpl {

void MovieWidget_Draw(game::Widget *w, void *screenInfo);

}  // namespace mc2vr::reimpl
