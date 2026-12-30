// The GUI manager's widgets (docs/reverse_engineering/gui_widgets.md; Ghidra
// plates: Widget_ctor, GuiWidgetTable_Update, GuiMgr_DrawViewWidgets).
// Widgets are created by the HUD scripts (LuaGuiInternal_CreateWidget) and
// drawn per view on the build thread by GuiMgr_DrawViewWidgets.
#pragma once

#include <windows.h>

#include <cstddef>
#include <cstdint>

#include "game/function.hpp"
#include "game/global.hpp"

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
    uint8_t x22[0x30 - 0x22];
    float designRect[4];      // +0x30 x1, y1, x2, y2 in 640x480 design units (vtbl +0x1c)
    float pixelRect[4];       // +0x40 x1, y1, x2, y2: the cached pixel rect (vtbl +0x20)
    float rgba[4];            // +0x50 (vtbl +0x4c)
    uint8_t scalePosition;    // +0x60 nonzero = map anchor position from design to pixel space
    uint8_t relativeToParent; // +0x61 nonzero = lay out relative to parent's design/pixel rects
    uint8_t x62[2];
    uint8_t asleep;           // +0x64
    uint8_t x65[3];
    int32_t scaleMode;        // +0x68 0 = anchored, 2 = 16:9 letterbox, 3 = overscan, other = fullscreen
    int32_t anchorH;          // +0x6c 0 = left, 1 = right, 2 = centre
    int32_t anchorV;          // +0x70 2 = centre, 3 = top, 4 = bottom
    uint8_t x74[0xe0 - 0x74];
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
              offsetof(Widget, designRect) == 0x30 && offsetof(Widget, pixelRect) == 0x40 &&
              offsetof(Widget, rgba) == 0x50 && offsetof(Widget, scalePosition) == 0x60 &&
              offsetof(Widget, relativeToParent) == 0x61 && offsetof(Widget, asleep) == 0x64 &&
              offsetof(Widget, scaleMode) == 0x68 && offsetof(Widget, anchorH) == 0x6c &&
              offsetof(Widget, anchorV) == 0x70 && offsetof(Widget, skipDraw) == 0xe0 &&
              offsetof(Widget, parent) == 0xec && offsetof(Widget, drawNode) == 0x100 && sizeof(Widget) == 0x130);
// The draw walk's batch key: an image / sprite's texture, a text widget's font
// (subclass fields).
inline constexpr uintptr_t kWidgetTexture = 0x130, kWidgetFont = 0x138;

// The GUI manager's Lua event queue ([g_GuiMgr+0x5c]; GuiMgr_OnScreenResize
// 0x00609ef8, GuiEvent_AddField 0x0060d440).
struct GuiEventField {
    char key[0x30];        // +0x00 null-terminated field name (max 47 chars)
    uint32_t type;         // +0x30 0 = unset, 1 = float (+0x94), 2 = string (+0x34)
    char stringVal[0x60];  // +0x34
    float floatVal;        // +0x94
    uint8_t x98[0x08];
    GuiEventField *next;   // +0xa0 singly-linked list (prepended by GuiEvent_AddField)
};
static_assert(offsetof(GuiEventField, type) == 0x30 && offsetof(GuiEventField, floatVal) == 0x94 &&
              offsetof(GuiEventField, next) == 0xa0 && sizeof(GuiEventField) == 0xa4);

struct GuiEvent {
    uint32_t type;          // +0x00 8 = screen resize
    uint32_t x04;           // +0x04
    GuiEventField *fields;  // +0x08 singly-linked list of fields
};
static_assert(offsetof(GuiEvent, fields) == 0x08 && sizeof(GuiEvent) == 0x0c);

struct GuiEventQueueNode {
    GuiEvent *event;          // +0x00
    GuiEventQueueNode *next;  // +0x04
};
static_assert(offsetof(GuiEventQueueNode, next) == 0x04 && sizeof(GuiEventQueueNode) == 0x08);

struct GuiEventQueue {
    GuiEventQueueNode *head;  // +0x00
    GuiEventQueueNode *tail;  // +0x04
    uint32_t count;           // +0x08
};
static_assert(offsetof(GuiEventQueue, tail) == 0x04 && offsetof(GuiEventQueue, count) == 0x08 &&
              sizeof(GuiEventQueue) == 0x0c);

// The GUI manager's screen info ([g_GuiMgr+0x60]; Ghidra plates:
// GuiMgr_CheckViewCount, GuiMgr_OnScreenResize, GuiMgr_CheckAspectMode).
struct GuiScreenInfo {
    uint32_t viewCount;  // +0x00 cached shell->viewCount (GuiMgr_CheckViewCount)
    float width;         // +0x04 cached view W (GuiMgr_OnScreenResize)
    float height;        // +0x08 cached view H (GuiMgr_OnScreenResize)
    int32_t aspectMode;  // +0x0c cached shell->aspectMode (GuiMgr_CheckAspectMode)
};
static_assert(offsetof(GuiScreenInfo, viewCount) == 0x00 && offsetof(GuiScreenInfo, width) == 0x04 &&
              offsetof(GuiScreenInfo, height) == 0x08 && offsetof(GuiScreenInfo, aspectMode) == 0x0c);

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
inline constexpr uintptr_t kGuiMgrEventQueue = 0x5c, kGuiMgrScreenInfo = 0x60, kGuiMgrWidgetTable = 0x68;

// The uId lookup the Lua bindings do (LuaGuiInternal_SetWidgetVisible
// 0x005b5840): null outside [0, lastUid] or for a free slot.
inline Widget *widget_by_uid(const GuiWidgetTable *table, int32_t uid)
{
    if (table == nullptr || uid < 0 || uid > table->lastUid) return nullptr;
    return table->byUid[uid];
}

// ---- widget virtuals (thiscall) ----
inline constexpr Method<void(Widget *w, void *screenInfo)> Widget_Draw{"Widget vtbl +0x04 (Draw)", 0x04, {ECX, STK}};
// Returns &w->designRect in the base (0x0061aea0).
inline constexpr Method<const float *(Widget *w)> Widget_GetDesignRect{"Widget vtbl +0x1c (design rect)", 0x1c, {ECX}};
// Returns &w->pixelRect in the base (0x00974d20).
inline constexpr Method<const float *(Widget *w)> Widget_GetPixelRect{"Widget vtbl +0x20 (pixel rect)", 0x20, {ECX}};
// Writes w->pixelRect in the base (0x0061aeb0); FlashWidget overrides to also set the GFx viewport.
inline constexpr Method<void(Widget *w, const float *rect)> Widget_SetRect{"Widget vtbl +0x24 (SetRect)", 0x24,
                                                                           {ECX, STK}};
// Returns width / height in 640x480 design units (base: designRect x2-x1 / y2-y1;
// TextWidget overrides to measure glyph runs / line count).
inline constexpr Method<float(Widget *w)> Widget_GetWidth{"Widget vtbl +0x30 (width)", 0x30, {ECX}, RET_ST0};
inline constexpr Method<float(Widget *w)> Widget_GetHeight{"Widget vtbl +0x34 (height)", 0x34, {ECX}, RET_ST0};
// Returns &w->rgba in the base (0x0061af10).
inline constexpr Method<const float *(Widget *w)> Widget_GetColor{"Widget vtbl +0x4c (colour)", 0x4c, {ECX}};
// Returns w->visible in the base (0x0061af20).
inline constexpr Method<bool(Widget *w)> Widget_IsVisible{"Widget vtbl +0x58 (visible)", 0x58, {ECX}};
// Re-lays out the widget for the current screen / aspect mode (base 0x0061af30
// tail-jumps to vtbl +0x70 Widget_CorrectForResolution). Called per widget by
// GuiMgr_CheckViewCount (0x00609e40) and GuiMgr_Update (0x00609580).
inline constexpr Method<void(Widget *w)> Widget_OnScreenChange{"Widget vtbl +0x5c (OnScreenChange)", 0x5c, {ECX}};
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

// GuiEvent_AddField (0x0060d440..0x0060d4a7): stdcall(event, key), ret 8.
// Allocates a GuiEventField (0xa4 bytes), copies key (max 47 chars), prepends
// it to event->fields, and returns the node.
inline constexpr Function<uint8_t *(void *event, const char *key)> GuiEvent_AddField{
    "GuiEvent_AddField", 0x0060d440u, {STK, STK}, Pops{8}};

// GuiMgr_OnScreenResize (0x00609ef0 mutated entry -> GuiMgr_OnScreenResize_Gate
// 0x00544338 -> body 0x00609ef8..0x0060a07b): stdcall(mgr = g_GuiMgr), ret 4.
// Caches the current view's W/H in [mgr+0x60]+4/+8 and, if changed, queues a
// GUI event (type 8) with NewScreenWidth/Height/PixelWidth/PixelHeight/PositionX/Y
// to [mgr+0x5c]. Reimplemented: reimpl/gui/on_screen_resize.hpp (replaced at
// its 4 plaintext call sites in hooks/reimpl.cpp; mutated entry never hooked).
inline constexpr Function<void(uint8_t *mgr)> GuiMgr_OnScreenResize{
    "GuiMgr_OnScreenResize", 0x00609ef0u, {STK}, Pops{4}};

// GuiMgr_DrawViewWidgets (0x006196a0..0x00619a83): stdcall(widget table =
// [mgr+0x68], view, screen info = [mgr+0x60]), ret 0xc; build thread, from
// GuiMgr_DrawView. Reimplemented: reimpl/gui/draw_view_widgets.hpp.
inline constexpr Function<void(GuiWidgetTable *table, uint32_t view, void *screenInfo)> GuiMgr_DrawViewWidgets{
    "GuiMgr_DrawViewWidgets", 0x006196a0u, {STK, STK, STK}, Pops{0xc}};

// Widget_CheckMouseHit (0x00626f40..0x00627005): thiscall(Widget *w, void *screenInfo),
// ret 4; update thread, from GuiWidgetTable_Update. Reimplemented: reimpl/gui/widget_mouse_hit.hpp.
inline constexpr Function<void(Widget *w, void *screenInfo)> Widget_CheckMouseHit{
    "Widget_CheckMouseHit", 0x00626f40u, {ECX, STK}, Pops{4}};

// Widget_CorrectForResolution (0x00627cc0..0x0062812f): thiscall(Widget *w),
// ret 0; update thread, shared by all 7 widget vtables at slot +0x70.
// Reimplemented: reimpl/gui/widget_layout.hpp.
inline constexpr Function<void(Widget *w)> Widget_CorrectForResolution{
    "Widget_CorrectForResolution", 0x00627cc0u, {ECX}};

// ---- Scaleform GFx 2.x GRenderer implementation (vtable 0x00bad178) ----
// Partial layout of the singleton renderer (ctor 0x004adfe0, g_GuiRenderer 0x01174a58;
// docs/reverse_engineering/gui_renderer.md).
struct GViewport {
    int32_t bufferWidth;   // +0x00
    int32_t bufferHeight;  // +0x04
    int32_t left;          // +0x08
    int32_t top;           // +0x0c
    int32_t width;         // +0x10
    int32_t height;        // +0x14
};
static_assert(offsetof(GViewport, left) == 0x08 && offsetof(GViewport, top) == 0x0c &&
              offsetof(GViewport, width) == 0x10 && offsetof(GViewport, height) == 0x14 &&
              sizeof(GViewport) == 0x18);

// Scaleform GTL::garray<uint32_t> (blend-mode stack at GuiRenderer+0x6c244).
struct GArrayU32 {
    uint32_t *data;      // +0x00
    uint32_t size;       // +0x04
    uint32_t policyCap;  // +0x08 bits 31..30 = policy, bits 29..0 = capacity
};
static_assert(offsetof(GArrayU32, data) == 0x00 && offsetof(GArrayU32, size) == 0x04 &&
              offsetof(GArrayU32, policyCap) == 0x08 && sizeof(GArrayU32) == 0x0c);

struct GuiRenderer {
    uint8_t x00000[0x6c048];
    int32_t viewRect[4];      // +0x6c048 current view's {x, y, W, H}
    uint8_t x6c058[0x6c1a4 - 0x6c058];
    uint32_t state1a4;        // +0x6c1a4
    uint32_t state1a8;        // +0x6c1a8
    uint8_t flag1ac;          // +0x6c1ac
    uint8_t flag1ad;          // +0x6c1ad
    uint8_t x6c1ae[2];
    uint32_t state1b0;        // +0x6c1b0
    float frameW;             // +0x6c1b4 |x1 - x0|
    float frameH;             // +0x6c1b8 |y1 - y0|
    float userMatrix[2][3];   // +0x6c1bc 2x3 user transform
    float viewMatrix[2][3];   // +0x6c1d4 2x3 ortho frame transform composed with userMatrix
    uint8_t x6c1ec[0x6c240 - 0x6c1ec];
    uint32_t blendMode;       // +0x6c240 current blend mode
    GArrayU32 blendStack;     // +0x6c244 blend-mode stack
};
static_assert(offsetof(GuiRenderer, viewRect) == 0x6c048 && offsetof(GuiRenderer, state1a4) == 0x6c1a4 &&
              offsetof(GuiRenderer, state1a8) == 0x6c1a8 && offsetof(GuiRenderer, flag1ac) == 0x6c1ac &&
              offsetof(GuiRenderer, flag1ad) == 0x6c1ad && offsetof(GuiRenderer, state1b0) == 0x6c1b0 &&
              offsetof(GuiRenderer, frameW) == 0x6c1b4 && offsetof(GuiRenderer, frameH) == 0x6c1b8 &&
              offsetof(GuiRenderer, userMatrix) == 0x6c1bc && offsetof(GuiRenderer, viewMatrix) == 0x6c1d4 &&
              offsetof(GuiRenderer, blendMode) == 0x6c240 && offsetof(GuiRenderer, blendStack) == 0x6c244);

// Scaleform global allocator ([0x00cfa25c] -> 0x00dfb4b8, vtable 0x00bd97a4).
// All three slots are plaintext thiscall methods (0x0077c370, 0x0077c390, 0x0077c260).
using g_GAllocator = Global<void *, 0x00cfa25cu>;
inline constexpr Method<void *(void *heap, uint32_t size)> GAllocator_Alloc{"GAllocator::Alloc", 0x04, {ECX, STK}};
inline constexpr Method<void(void *heap, void *ptr)> GAllocator_Free{"GAllocator::Free", 0x08, {ECX, STK}};
inline constexpr Method<void *(void *heap, void *ptr, uint32_t size)> GAllocator_Realloc{"GAllocator::Realloc", 0x0c,
                                                                                         {ECX, STK, STK}};

// GuiRenderer blend-mode render-state table (0x00dfcba8, 15 entries x 3 dwords:
// D3DRS_BLENDOP, D3DRS_SRCBLEND, D3DRS_DESTBLEND).
struct GuiBlendState {
    uint32_t blendOp;
    uint32_t srcBlend;
    uint32_t destBlend;
};
static_assert(sizeof(GuiBlendState) == 0x0c);
using g_GuiBlendTable = GlobalArray<GuiBlendState, 0x00dfcba8u, 15>;

// Painter's-order depth counter incremented per GUI draw record (reset in BeginFrame).
using g_GuiDepthCounter = Global<uint16_t, 0x00d29e4cu>;

// GuiRenderer_BeginDisplay (0x004aefd0..0x004af479): thiscall(self, bg, vp, x0, x1, y0, y1),
// ret 0x18; build thread, GRenderer vtable slot 5 (0x00bad18c).
// Reimplemented: reimpl/gui/begin_display.hpp.
inline constexpr Function<void(GuiRenderer *self, uint32_t bg, const GViewport *vp, float x0, float x1, float y0,
                               float y1)>
    GuiRenderer_BeginDisplay{"GuiRenderer_BeginDisplay",
                             0x004aefd0u,
                             {ECX, STK, STK, STK, STK, STK, STK},
                             Pops{0x18}};

} // namespace mc2vr::game
