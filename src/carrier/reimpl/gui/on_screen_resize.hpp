// GuiMgr_OnScreenResize (0x00609ef0 -> GuiMgr_OnScreenResize_Gate 0x00544338 ->
// 0x00609ef8) — reimplementation.
//
// Ghidra plates: GuiMgr_OnScreenResize, GuiMgr_OnScreenResize_Gate,
// GuiMgr_OnScreenResize_Body. Notes: docs/hud.md,
// docs/reverse_engineering/gui_widgets.md,
// docs/reverse_engineering/view_blocks.md.
// Original: stdcall(uint8_t *mgr), ret 4. Mutated entry (0x00609ef0 jumps to
// GuiMgr_OnScreenResize_Gate 0x00544338 to load g_RenderShellPtrB, then jumps
// to 0x00609ef8); never hooked directly — replaced at its 4 plaintext direct
// call sites in hooks/reimpl.cpp (0x007494a3, 0x0060ad52, 0x0060adc0, 0x004bd016).
//
// Reads the current view's rect (x, y, W, H) from g_RenderShellPtrB; if W or H
// differs from the cached screen info ([mgr+0x60]+4/+8), queues a GUI event
// (type 8) with NewScreenWidth, NewScreenHeight, NewPixelWidth (1.0),
// NewPixelHeight (1.0), NewScreenPositionX, NewScreenPositionY onto [mgr+0x5c],
// and caches the new W/H floats into [mgr+0x60]+4/+8.
//
// VR: when hud::layout_16x9() is active, substitutes the HUD layer's fixed
// 1920x1080 layout screen (hud::kLayoutW x hud::kLayoutH) for the view's W/H
// (retiring the MC2_GUI_RESIZE_W and MC2_GUI_RESIZE_H MidHooks).
#pragma once

#include <cstdint>

namespace mc2vr::reimpl {

void GuiMgr_OnScreenResize(uint8_t *mgr);

}  // namespace mc2vr::reimpl
