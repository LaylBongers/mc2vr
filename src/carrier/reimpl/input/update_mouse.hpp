// Input_UpdateMouse (0x004fda70) — reimplementation.
//
// Ghidra plate: Input_UpdateMouse. Notes: docs/menus.md,
// docs/reverse_engineering/menus.md.
// Original: stdcall(float dt), ret 4; called once per frame from
// InGameShellState_FramePipeline (0x004c9714, right after Input_FrameUpdate
// and before PlayerList_FrameUpdate). Polls MouseDevice_Poll, decrements the
// UI cursor-mode countdown, and queues an "OnMouseMove" Lua event into
// g_GuiMgr+0x5c when mouse deltas are nonzero.
//
// VR: runs ui_stage::on_mouse_poll() right after MouseDevice_Poll and posts
// "OnMouseMove" when either the physical mouse or the VR UI pointer moved
// (or 2D widget hover changed), without poking fake DI8 deltas or mode bits.
#pragma once

namespace mc2vr::reimpl {

void Input_UpdateMouse(float dt);

}  // namespace mc2vr::reimpl
