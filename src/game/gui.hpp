// The GUI manager's widgets (docs/reverse_engineering/gui_widgets.md; Ghidra
// plates: Widget_ctor, GuiWidgetTable_Update, GuiMgr_DrawViewWidgets).
// Widgets are created by the HUD scripts (LuaGuiInternal_CreateWidget) and
// drawn per view on the build thread by GuiMgr_DrawViewWidgets.
#pragma once

#include <windows.h>

#include <cstddef>
#include <cstdint>

#include "game/function.hpp"

namespace mc2vr::game {

struct Widget;

// A node of the widget lists ({next, prev, owner}); a list's head is a node
// whose owner is null (the sentinel the walks stop at).
struct WidgetListNode {
    WidgetListNode *next;  // +0
    WidgetListNode *prev;  // +4
    Widget *self;          // +8
};
static_assert(sizeof(WidgetListNode) == 0xc);

// Widget types (+0x10).
inline constexpr int32_t kWidgetContainer = 0, kWidgetImage = 1, kWidgetText = 2, kWidgetMinimap = 3,
                         kWidgetFlash = 6, kWidgetSprite = 7;

// The base widget (Widget_ctor 0x00626c40, vtable 0x00bbced8, 0x130 bytes);
// subclasses extend it. Only the fields the draw walk and the layers read.
struct Widget {
    void **vtbl;              // +0x00
    uint8_t x04[0x0c];
    int32_t type;             // +0x10 kWidget*
    uint8_t highlighted;      // +0x14 set by Widget_CheckMouseHit
    uint8_t highlightable;    // +0x15 SetWidgetHighlightable (vtbl +0x3c)
    uint8_t x16[2];
    int32_t uId;              // +0x18 index in the table's +0x44
    uint32_t view;            // +0x1c
    uint8_t visible;          // +0x20 (vtbl +0x58)
    uint8_t flag21;           // +0x21 (vtbl +0x6c)
    uint8_t x22[0x40 - 0x22];
    float pixelRect[4];       // +0x40 x1, y1, x2, y2: the cached pixel rect (vtbl +0x20)
    float rgba[4];            // +0x50 (vtbl +0x4c)
    uint8_t x60[4];
    uint8_t asleep;           // +0x64
    uint8_t x65[0xe0 - 0x65];
    uint8_t skipDraw;         // +0xe0
    uint8_t xe1[0xec - 0xe1];
    Widget *parent;           // +0xec
    uint8_t xf0[0x100 - 0xf0];
    WidgetListNode drawNode;  // +0x100 in the table's draw list
    uint8_t x10c[0x130 - 0x10c];
};
static_assert(offsetof(Widget, type) == 0x10 && offsetof(Widget, highlighted) == 0x14 &&
              offsetof(Widget, highlightable) == 0x15 && offsetof(Widget, uId) == 0x18 && offsetof(Widget, view) == 0x1c &&
              offsetof(Widget, visible) == 0x20 && offsetof(Widget, flag21) == 0x21 &&
              offsetof(Widget, pixelRect) == 0x40 && offsetof(Widget, rgba) == 0x50 &&
              offsetof(Widget, asleep) == 0x64 && offsetof(Widget, skipDraw) == 0xe0 &&
              offsetof(Widget, parent) == 0xec && offsetof(Widget, drawNode) == 0x100 && sizeof(Widget) == 0x130);
// The draw walk's batch key: an image / sprite's texture, a text widget's font
// (subclass fields).
inline constexpr uintptr_t kWidgetTexture = 0x130, kWidgetFont = 0x138;

// The GUI manager's widget table ([g_GuiMgr+0x68]).
struct GuiWidgetTable {
    WidgetListNode drawList;  // +0x00 head (sentinel): draw order = activation order (GuiWidgetTable_Update appends)
    int32_t drawCount;        // +0x0c
    uint8_t x10[0x44 - 0x10];
    Widget **byUid;           // +0x44
    uint8_t x48[4];
    int32_t lastUid;          // +0x4c the highest valid uId
    CRITICAL_SECTION cs;      // +0x50 held by the draw walk (build thread)
};
static_assert(offsetof(GuiWidgetTable, drawCount) == 0x0c && offsetof(GuiWidgetTable, byUid) == 0x44 &&
              offsetof(GuiWidgetTable, lastUid) == 0x4c && offsetof(GuiWidgetTable, cs) == 0x50);
inline constexpr uintptr_t kGuiMgrWidgetTable = 0x68, kGuiMgrScreenInfo = 0x60;

// The uId lookup the Lua bindings do (LuaGuiInternal_SetWidgetVisible
// 0x005b5840): null outside [0, lastUid] or for a free slot.
inline Widget *widget_by_uid(const GuiWidgetTable *table, int32_t uid)
{
    if (table == nullptr || uid < 0 || uid > table->lastUid) return nullptr;
    return table->byUid[uid];
}

// ---- widget virtuals (thiscall) ----
inline constexpr Method<void(Widget *w, void *screenInfo)> Widget_Draw{"Widget vtbl +0x04 (Draw)", 0x04, {ECX, STK}};
// Returns &w->pixelRect in the base (0x00974d20).
inline constexpr Method<const float *(Widget *w)> Widget_GetPixelRect{"Widget vtbl +0x20 (pixel rect)", 0x20, {ECX}};
// Returns width / height in 640x480 design units (base: designRect x2-x1 / y2-y1;
// TextWidget overrides to measure glyph runs / line count).
inline constexpr Method<float(Widget *w)> Widget_GetWidth{"Widget vtbl +0x30 (width)", 0x30, {ECX}, RET_ST0};
inline constexpr Method<float(Widget *w)> Widget_GetHeight{"Widget vtbl +0x34 (height)", 0x34, {ECX}, RET_ST0};
// Returns &w->rgba in the base (0x0061af10).
inline constexpr Method<const float *(Widget *w)> Widget_GetColor{"Widget vtbl +0x4c (colour)", 0x4c, {ECX}};
// Returns w->visible in the base (0x0061af20).
inline constexpr Method<bool(Widget *w)> Widget_IsVisible{"Widget vtbl +0x58 (visible)", 0x58, {ECX}};
// Returns w->flag21 in the base (FUN_0061af60); set: not drawn.
inline constexpr Method<bool(Widget *w)> Widget_GetFlag21{"Widget vtbl +0x6c (byte +0x21)", 0x6c, {ECX}};
// Minimap widgets only (type 3; the base vtable ends at +0x78).
inline constexpr Method<void(Widget *w, void *screenInfo)> MinimapWidget_DrawBorder{"MinimapWidget_DrawBorder",
                                                                                     0x7c, {ECX, STK}};

// ---- the render shell's sort groups (g_RenderShellPtrB, LtiRenderer_vtbl 0x00bd38e8) ----
// Slot 8: ++the view id (0x0116374e, the records' major sort key) = a new sort
// group (LtiRenderer_BeginSortGroup 0x00852fb0). Slot 9: VirtHook_NoOp.
inline constexpr Method<void(void *shell)> LtiRenderer_BeginSortGroup{"LtiRenderer_BeginSortGroup", 0x20, {ECX}};
inline constexpr Method<void(void *shell)> LtiRenderer_EndSortGroup{"LtiRenderer vtbl slot 9 (no-op)", 0x24, {ECX}};

// GuiMgr_DrawViewWidgets (0x006196a0..0x00619a83): stdcall(widget table =
// [mgr+0x68], view, screen info = [mgr+0x60]), ret 0xc; build thread, from
// GuiMgr_DrawView. Reimplemented: reimpl/gui/draw_view_widgets.hpp.
inline constexpr Function<void(GuiWidgetTable *table, uint32_t view, void *screenInfo)> GuiMgr_DrawViewWidgets{
    "GuiMgr_DrawViewWidgets", 0x006196a0u, {STK, STK, STK}, Pops{0xc}};

// Widget_CheckMouseHit (0x00626f40..0x00627005): thiscall(Widget *w, void *screenInfo),
// ret 4; update thread, from GuiWidgetTable_Update. Reimplemented: reimpl/gui/widget_mouse_hit.hpp.
inline constexpr Function<void(Widget *w, void *screenInfo)> Widget_CheckMouseHit{
    "Widget_CheckMouseHit", 0x00626f40u, {ECX, STK}, Pops{4}};

} // namespace mc2vr::game
