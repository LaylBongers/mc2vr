// Widget_CorrectForResolution (0x00627cc0) — reimplementation.
//
// Ghidra plate: Widget_CorrectForResolution. Notes: docs/hud.md,
// docs/reverse_engineering/gui_widgets.md, docs/reverse_engineering/view_blocks.md.
// Original: thiscall(Widget *w), ret 0; update thread, shared by all 7 widget
// vtables at slot +0x70 (Widget, ImageWidget, SpriteWidget, TextWidget,
// MinimapWidget, FlashWidget, MovieWidget).
//
// Maps the widget's 640x480 design rect (+0x30..+0x3c) and anchor/scale mode
// (+0x60, +0x61, +0x68, +0x6c, +0x70) into a pixel rect using the view block's
// W/H and shell->uiFactorH (+0x2bd0), then hands it to vtbl +0x24 (SetRect).
//
// VR: when hud::layout_16x9() is active, substitutes the HUD layer's fixed
// 1920x1080 layout screen (hud::kLayoutW x hud::kLayoutH) for the view's W/H
// (retiring the MC2_WIDGET_LAYOUT_SIZE MidHook at 0x00627d19).
#pragma once

#include "game/gui.hpp"

namespace mc2vr::reimpl {

void Widget_CorrectForResolution(game::Widget *w);

}  // namespace mc2vr::reimpl
