// Widget_CheckMouseHit (0x00626f40) — reimplementation.
//
// Ghidra plate: Widget_CheckMouseHit. Notes: docs/menus.md,
// docs/reverse_engineering/menus.md.
// Original: thiscall(Widget *w, void *screenInfo), ret 4; update thread,
// called from GuiWidgetTable_Update (0x00618ff0) for every visible
// highlightable widget (widget+0x15 != 0).
//
// Fix (stock bug): the original compared g_MousePosX/Y (in layout pixels,
// 1920x1080 in VR) against [pixelRect.x1, pixelRect.x1 + GetWidth()] and
// [pixelRect.y1, pixelRect.y1 + GetHeight()], where GetWidth/GetHeight return
// 640x480 design units — shrinking every 2D widget hitbox by uiScale (2.25x at
// 1080p). We use pixelRect[0..3] directly, and when x2 <= x1 or y2 <= y1
// (e.g. mrxguidialogbox TextWidget options created with SetLocation(x1,y,x2,y))
// scale GetWidth/GetHeight by the view block's uiScale (and uiFactorH).
//
// VR: also runs whenever ui_pointer::active() is true (even if a dialog script
// omitted LTILibName.ChangeShellState(true)), without mutating g_UiMouseEnabled.
#pragma once

#include "game/gui.hpp"

namespace mc2vr::reimpl {

void Widget_CheckMouseHit(game::Widget *w, void *screenInfo);

}  // namespace mc2vr::reimpl
