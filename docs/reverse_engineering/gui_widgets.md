# GUI widgets and the GUI manager

The game's own widget layer on top of Scaleform ([gui_renderer.md](gui_renderer.md)): the HUD's images, text, minimap and flash movies. Scripts create and drive the widgets through `_GuiInternal` bindings ([lua_bindings.md](lua_bindings.md)); the scripts themselves, the layouts and widget names: [gui_scripts.md](gui_scripts.md). Per-address facts are on the Ghidra plates; names follow [ghidra-reva.md](ghidra-reva.md) § Naming.

## Classes

Each `Create*` binding constructs one class. The class names come from the bindings.

| Class | ctor | vtable | Binding |
|---|---|---|---|
| Widget (base) | `0x00626c40` | `0x00bbced8` | `CreateWidget` |
| ImageWidget | `0x0061ceb0` | `0x00bbc868` | `CreateImageWidget` |
| SpriteWidget (: ImageWidget) | `0x00621de0` | `0x00bbca58` | `CreateSpriteWidget` |
| TextWidget | `0x006222a0` | `0x00bbce58` | `CreateTextWidget` |
| MinimapWidget | `0x0061f640` | `0x00bbc958` | `MinimapCreate` |
| FlashWidget | `0x0061afc0` | `0x00bbc7e8` | `CreateFlashWidget` |
| MovieWidget | `0x00621ca0` | `0x00bbc9d8` | `CreateMovieWidget` |

**Slots:**
- `+0x04` Draw, `+0x08` per-frame Update.
- `+0x10` SetDesignRect, `+0x1c` GetDesignRect, `+0x20` `Widget_GetPixelRect`, `+0x24` SetRect, `+0x30`/`+0x34` `Widget_GetWidth`/`Widget_GetHeight` (base: 640×480 design rect width/height; `TextWidget_GetWidth`/`TextWidget_GetHeight` measure glyph runs / line count in 640×480 design units).
- `+0x3c` `GetWidgetHighlightable` (`widget+0x15`), `+0x44` `Widget_CheckMouseHit` (gated by `g_UiMouseEnabled`, updates `g_HoveredWidgetId`; [menus.md](menus.md)).
- `+0x5c` screen-changed hook (TextWidget's caches the UI scale), `+0x70` `Widget_CorrectForResolution`.
- MinimapWidget adds `+0x7c` `MinimapWidget_DrawBorder`.
- `FlashWidget` holds SWF name (`+0x130`), `GFxMovieView*` (`+0x1e0`), load state (`+0x1e8`), FSCommand Lua table (`+0x1f8`, `FlashWidget_OnFsCommand`), queued pad inputs (`+0x3a0/+0x420`, drained by `FlashWidget_ProcessInputQueue`), and analog stick slots (`+0x4a4..+0x4b5`). `FlashWidget_Update` calls `NotifyMouseState(g_MousePosX, g_MousePosY, g_MouseButtonMask)` every frame unconditionally once loaded.
- `MovieWidget_Play` caches its laid-out pixel rect (`widget+0x40`) into `g_BinkOverlaySlot0Rect`; `MovieWidget_Draw` draws the decoded Bink frame via `Bink_DrawSlot` (`Bink_DrawOverlays` only decodes frames; [menus.md](menus.md#rendering-notes-flashwidget-and-moviewidget)).

## Layout

- Widgets have a 640×480 design rect with left/right/centre and top/bottom anchors. `Widget_CorrectForResolution` maps it to pixels at scale H/480 (× `+0x2bd0` horizontally) from the view block ([view_blocks.md](view_blocks.md)). It caches the pixel rect (`+0x40..+0x4c`) and calls SetRect. `FlashWidget_SetRect` also sets the GFx movie viewport.
- **Re-layout triggers** (update thread):
  - a flash movie finishing loading (`FlashWidget_Update`);
  - a design-rect / anchor change;
  - Lua `CorrectWidgetForResolution`;
  - `GuiMgr_CheckViewCount`: the view-count cache `[mgr+0x60]+0` ≠ `shell+0x2b90` → slot `+0x5c` on every widget;
  - `GuiMgr_CheckAspectMode`: aspect mode `+0x2bc4` changed.
- **Per-frame view-scale readers** (not layout-cached): `MinimapWidget_UpdateBorderRect` (update thread) and the draw methods (build thread).

## GUI manager

- `mgr = g_GuiMgr` (`[0x01174fb0]`, constructed by `GuiMgr_ctor`).
- `+0x04` GUI enabled, `+0x0c/+0x0d` `bGuiPaused` / pending pause (when paused, `GuiWidgetTable_Update` updates only widgets with `+0x62` `SetWidgetIgnoresPause`, and `GuiMgr_PumpPausedInput` runs instead of the normal event pump), `+0x24/+0x28/+0x2c` loading-screen widgets, `+0x5c` Lua event queue (`GuiMgr_QueueLuaEvent`, cap 0x40).
- `+0x60` screen info: `+0` view-count cache, `+4/+8` W/H floats, `+0xc` aspect mode. Written by `GuiMgr_OnScreenResize` (mutated entry; body `GuiMgr_OnScreenResize_Body`) at OnScreenResize, which also queues the Lua `NewScreenWidth/Height/...` event.
- `+0x68` widget table: `+0x44` array, `+0x4c` last index.
- `GuiMgr_Update` runs per frame on the update thread. `GuiMgr_DrawView` → `GuiMgr_DrawViewWidgets` draws one view's widgets on the build thread (`RenderShell_EndSubView` step 6).

## Minimap

- **Content:** the Scaleform movie in the minimap widget's rect. **Blips:** `MinimapWidget_Draw` → `MinimapWidget_DrawBlip`, sized by the live view scale.
- **Border:** `MinimapWidget_UpdateBorderRect` runs every frame on the update thread. rect = centre ± border size (`+0x1ac/+0x1b0`, 154 in gameplay) × view scale × `+0x2bd0` / 2, cached at `+0x1c0..+0x1cc`. `MinimapWidget_DrawBorder` draws it unchanged through `Gui_DrawTexturedRect`. Objective icons clamped to the edge use the same geometry.
  - Live 2026-11-09: 462 px at 2560×1440 (scale 3.0), 718.7 px at 2016×2240 (scale 4.667).
- `SetMinimapRadius` → `MinimapWidget_SetRadius`: the design rect = centre ± r. `SetMinimapBorder` stores the border fields, then calls a SecuROM VM routine (`0x006186a0` → `0x02566d60` → `0x01b950a0`) with the screen info.

## OPEN

- Image slot `+0x7c` (`0x0061ee70`), `ImageWidget_DrawTransformed`'s flag `+0x1b8`, and the base slots not listed above.
