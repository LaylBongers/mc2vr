// GuiRenderer_BeginDisplay (0x004aefd0..0x004af479) — reimplementation.
//
// Ghidra plate: GuiRenderer_BeginDisplay. Notes: docs/hud.md,
// docs/reverse_engineering/gui_renderer.md, docs/reverse_engineering/view_blocks.md.
// Original: thiscall(GuiRenderer *self, uint32_t bg, const GViewport *vp,
//                    float x0, float x1, float y0, float y1), ret 0x18;
// build thread, Scaleform GFx 2.x GRenderer vtable slot 5 (0x00bad18c).
//
// Copies the current view's rect into self->viewRect (+0x6c048..+0x6c054),
// builds the 2D ortho frame matrix (+0x6c1d4..+0x6c1e8, with aspect-mode-3
// pillarbox when vp->width == self->viewRect[2]), composes it with
// self->userMatrix (+0x6c1bc..+0x6c1d0), clears/reserves the blend-mode stack
// (+0x6c244), resets blend/renderer state, emits the op-8 SetScreenConstants
// viewport command from vp, and submits the setup draw record.
//
// VR: when hud::layout_16x9() is active, sets self->viewRect to the HUD
// layer's fixed 1920x1080 rect {0, 0, hud::kLayoutW, hud::kLayoutH} before the
// aspect-mode-3 check (retiring the MC2_BEGINDISPLAY_VIEWRECT MidHook).
#pragma once

#include <cstdint>

#include "game/gui.hpp"

namespace mc2vr::reimpl {

void GuiRenderer_BeginDisplay(game::GuiRenderer *self, uint32_t bg, const game::GViewport *vp, float x0, float x1,
                              float y0, float y1);

}  // namespace mc2vr::reimpl
