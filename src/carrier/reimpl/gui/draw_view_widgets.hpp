// GuiMgr_DrawViewWidgets (0x006196a0) — reimplementation.
//
// STATUS: live-verified (2026-12-24, generalized 2026-12-29).
// Ghidra plate: GuiMgr_DrawViewWidgets. Notes: docs/gui_layers.md,
// docs/reverse_engineering/gui_widgets.md.
// Original: stdcall(widget table = [g_GuiMgr+0x68], view, screen info =
// [g_GuiMgr+0x60]), ret 0xc; build thread (RenderShell_EndSubView step 6, via
// GuiMgr_DrawView). Under the table's critical section, walks the draw list
// and draws each widget of the view that passes the filters (vtbl +4),
// batching consecutive widgets of one (type, texture / font, alpha) into one
// render-shell sort group (slot 8 opens one, slot 9 closes it). Minimaps
// (type 3) and Scaleform widgets (type 6) are deferred past the walk: the
// minimap borders, then the flash widgets, then the minimaps again. Entry:
// game::GuiMgr_DrawViewWidgets (hooks/reimpl.cpp).
//
// VR (gui_layers::active()): widgets in a layer (their nearest tagged
// ancestor's, vr/gui_layers.hpp) are left out of the walk and drawn after the
// stock deferred passes in stock relative order (2D walk -> minimap border ->
// Flash -> minimap blips), bracketed in one contiguous record range
// (gui_layers::on_layer_built). Supports image, text, sprite, minimap, and
// flash widgets.
//
// Calls (original): the widgets' virtuals, the shell's slots 8/9,
// Enter/LeaveCriticalSection. Writes: none directly (the view id 0x0116374e
// through slot 8).
#pragma once

#include <cstdint>

#include "game/gui.hpp"

namespace mc2vr::reimpl {

void GuiMgr_DrawViewWidgets(game::GuiWidgetTable *table, uint32_t view, void *screenInfo);

} // namespace mc2vr::reimpl
