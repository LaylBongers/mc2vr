# Menus: flow states, focus, rendering and input

How Mercenaries 2 tracks, renders and feeds input to its menus across the front end and gameplay. Static RE from `Mercenaries2.exe` and the `vz.wad` / `shell.wad` Lua scripts (`tools/lua_dis.py`), 2026-12-29. Per-address facts live on the Ghidra plates (`g_GameFlowState`, `g_GuiMgr`, `g_MouseInput`, `PlayerModePdaMenu_vtbl`, `FlashWidget_Update`). Related: [gui_widgets.md](gui_widgets.md), [gui_scripts.md](gui_scripts.md), [gui_renderer.md](gui_renderer.md), [player_modes.md](player_modes.md), [pad_input.md](pad_input.md).

## Game flow states

The outer state stack stays in `g_InGameShellState` for both the front end and gameplay. Inside it, `g_GameFlowState` points to one of 20 static `GameFlowState` objects registered by `GameFlow_RegisterStates` (switched via `GameFlow_RequestState` → `GameFlow_ApplyPendingState` in `InGameShellState_Update`; state hash at `+0x04`):

- **Shell** (`GameFlowShell_vtbl`, `"Shell"`): front-end main menu. `OnEnter` enables `g_UiMouseEnabled` and binds pads 0–3 in `g_MenuPadBindings`; `Update` forces cursor mode (`g_MouseInput` `+0x18 = 2`, `+0x88 = 1`) and posts pad `ControllerInput` events from `g_ActivePadIndex`.
- **ModalShell** (`GameFlowModalShell_vtbl`): modal shell dialog over the Shell Flash widget; forces cursor mode and posts pad `ControllerInput`.
- **InGame** (`GameFlowInGame_vtbl`): gameplay. `InGameShellState_Update` polls START (pad id `0x17`) via `GameFlowInGame_CheckPauseStart` to enter Pause.
- **Pause** (`GameFlowPause_vtbl`, `"Pause"`): sets `g_WorldPaused` (freezes `GameTime_ComputeDt`) and arms `g_SoundSystem+0x32` (`g_SoundSystem` `0x01174f7c` → `0x01537668`; `SoundSystem_Update` pauses world audio via `SoundSystem_SetWorldPaused` when `dt <= 0` and unpauses + clears `+0x32` on `dt > 0`), forces cursor mode, binds `g_MenuPadBindings[g_ActivePadIndex]` at priority 899, posts pad `ControllerInput`, and returns to InGame on START (when no modal popup is open).
- **PDA** (`GameFlowPda_vtbl`): entered/exited by `LuaGuiInternal_SetPlayerPDAWidget` (which maintains `g_PdaActivePlayer` and `player+0x390` — except inside the PMC HQ where `mrxguipda.Open` sets `nFakePlayerX != nil` and calls `SetPlayerPDAWidget(owner, 0)`, leaving `g_PdaActivePlayer == 0` while still calling `LuaGuiInternal_RegisterForPdaUpdate(oMapFlash.uId, true)` → `PdaMap_Register`, which stores the `Widget*` in `g_PdaRegisteredWidget` `0x017baa90`, cleared by `PdaMap_Unregister_Body`). Sets `g_WorldPaused`, arms `g_SoundSystem+0x32`, and forces cursor mode; does **not** post `ControllerInput` itself (PDA relies on `PlayerModePdaMenu_UpdateControls`).
- **Loading / Streaming / Precache / Attract / Intro / Debug**: non-gameplay states; Intro and Debug also set `g_WorldPaused`.

`PlayerList_FrameUpdate` → `Player_FrameUpdate` runs in `InGameShellState_FramePipeline` even during Pause and PDA (`GameFlowState` vtbl `+0x14` gates time-scale / PDA-toggle side effects).

## The four menu contexts

| Menu | Engine state | Lua / widgets | Gameplay HUD |
|---|---|---|---|
| **Main menu** | `Shell` / `ModalShell`, `g_UiMouseEnabled = 1` | `mrxguishell`: black `ImageWidget`, Bink `MovieWidget` (`oMovie`), `FlashWidget` (`shell.gfx`); **no 3D scene** | Not loaded |
| **Escape / Pause** | `Pause`, `g_PauseFlashWidget != 0`, `g_WorldPaused = 1` | `mrxguipausescreen`: translucent `ImageWidget` backdrop + `FlashWidget` (`pause_menu`); `SetFlashPauseMenu` | Hidden (`ToggleHud(false)`) |
| **PDA** | `PDA`, `g_PdaActivePlayer != 0` (or `g_PdaRegisteredWidget != 0` in PMC HQ), `g_WorldPaused = 1` | `mrxguipda`: translucent backdrop + `FlashWidget` (`topbar`) + subtitle buffer; `SetPlayerPDAWidget` + `RegisterForPdaUpdate` | Hidden (`ToggleHud(false)`) |
| **NPC / HQ / Shop** | `InGame`, `PlayerModePdaMenu` (`flag18 = 1`), `g_UiMouseEnabled = 1` on 2D/shop menus | `mrxbriefing` / `mrxguidialogbox` / `mrxguinumericbox` / `mrxmultipagemenu` (engine-2D `Image`/`Text` widgets); `mrxguisupportshop` (`store`), `mrxguigarage` (`garage`), `mrxguipda.OpenTransitInterface` (`oTransit`) (`FlashWidget`s) | `'briefing'` sleep mode (only `MessageBox`, `Subtitle Buffer`, `Context Action Text`, `Faction Display`, `Resource Counters` stay awake); transit hides HUD |

- **PDA map vs satellite map:** `PlayerModePda` (`LuaPlayer_SetPDAMapMode` → `Player_SetPdaMapMode`, `player+0x1a8`) is used **only** by `mrxsupportdesignatorsatellite` (orbital airstrike targeting), not by `mrxguipda`. The PDA's map is a tab inside `topbar`, signalled to Lua by the `pageChange` FSCommand (`bMapMode`).
- **Briefing gating:** `mrxbriefing` puts the player in cinematic mode (`Player.SetCinematicMode`) and `mrxstate` uses `Player.SetInputEnabled(false)`; `SetInPmc` is unused by the resident Lua scripts.

## Focus stack and `PlayerModePdaMenu`

- `MrxGuiBase` maintains a LIFO `ControlFocusQueue[uOwner]` (global for Shell; player GUID in gameplay). `ControllerInput` events are delivered exclusively to the top focus holder.
- `GetControlFocus(widget, bPause)` calls one of two SecuROM-registered Lua globals (`Lua_GuiSetDialogBoxMode` when `bPause == true`, `Lua_GuiSetSupportMenuMode` when `false`), which are the only callers of `Player_SetPdaMenuMode` (mutated native behind `thunk_Player_SetPdaMenuMode`).
- `Player_SetPdaMenuMode` pushes/removes `PlayerModePdaMenu` (priority 21, stored at `player+0x1a4`):
  - **Dialog/menu mode (`Lua_GuiSetDialogBoxMode`):** `maskLo = 0x007ffffe` (ids `1..22`, leaving START `0x17` and BACK `0x18` open), `flag18 = 1`. Used by Pause, PDA, every NPC dialog/shop/garage/transit menu, and system popups.
  - **Support menu mode (`Lua_GuiSetSupportMenuMode`):** `maskLo = 0x00101ffe` (D-pad, face buttons, left stick, RT), `flag18 = 0`. Used by `MrxGuiHudSupportMenu` ([support_menu.md](support_menu.md)).

## Update-thread frame order and input paths

Inside `InGameShellState_Update`:

1. If `g_UiMouseEnabled != 0`, forces cursor mode (`g_MouseInput` `+0x18 = 2`, `+0x88 = 1`).
2. `g_GameFlowState->Update(dt)` — Shell and Pause read the pad masks from the previous pipeline step and enqueue `ControllerInput` into `g_GuiMgr+0x5c`.
3. `InGameShellState_FramePipeline`:
   - `Input_FrameUpdate` → `Input_MergeKbdMouseToPad` (ORs DI keyboard/mouse into pad 0 on its first call per frame, using menu bindings `0x19..0x22` when `g_MouseInput+0x18 == 2`) → `PadState_UpdateMasks`.
   - `Input_UpdateMouse` → `MouseDevice_Poll` (reads `GetCursorPos` + DirectInput8 deltas, **overwrites** `g_MouseInput+0x30..+0x37` button edge states `0=up/1=pressed/2=released/3=held`; `+0x30` = LMB; locks/clips cursor while `+0x88 == 0`).
   - `PlayerList_FrameUpdate` → `Player_FrameUpdate` (polls BACK `0x18` → `"TogglePDA"` when `g_PdaOnSelect != 0`) → `PlayerModePdaMenu_UpdateControls` (posts digital `1..0x19` and analog `Left/RightAnalogX/Y` `ControllerInput`, and synthesizes `ButtonPress = 6.0` (A) when `g_HoveredWidgetId != 0` and LMB edge `*(g_MouseInput+0x30) == 1`).
   - `ScriptSystem_Update`.
   - `GuiMgr_Update` → `GuiWidgetTable_Update` → `FlashWidget_Update` and `Widget_CheckMouseHit`.

### Mouse and cursor

- **Win32 path (`Game_WndProc`):** `WM_MOUSEMOVE` writes `g_MousePosX/Y` scaled by `g_MouseScaleX/Y`; `WM_*BUTTON*` maintains `g_MouseButtonMask` (bit 0 = LMB, bit 1 = RMB, bit 2 = MMB); `WM_MOUSEWHEEL` writes `g_MouseWheelDelta`. Nothing on the update thread overwrites these three globals.
- **Scaleform (`FlashWidget_Update`):** in load state 3, calls `GFxMovieRoot::NotifyMouseState(g_MousePosX, g_MousePosY, g_MouseButtonMask)` every frame unconditionally (regardless of `g_UiMouseEnabled`). Coordinates are in the movie's `GViewport` pixel space (the HUD layout's 1920×1080 in VR).
- **Engine-2D widgets (`Widget_CheckMouseHit`):** widgets opted in via `SetWidgetHighlightable` (`widget+0x15`) are hit-tested against `g_MousePosX/Y` **only while `g_UiMouseEnabled != 0`**, writing `g_HoveredWidgetId`. Stock bug: `Widget_CheckMouseHit` adds 640×480 design `GetWidth()`/`GetHeight()` (`vtbl +0x30/+0x34`) to 1920×1080 `pixelRect` origins (`+0x40/+0x44`), shrinking hitboxes by `uiScale` at high resolutions. Lua dialog scripts (`mrxguidialogbox`, `mrxguinumericbox`) only read `GetWidgetHighlightId` inside their **`OnMouseMove`** event handler (posted by `Input_UpdateMouse` only when DI8 deltas `g_MouseInput+0x28/+0x2c` are nonzero and `+0x18 >= 2`); clicks rely on `PlayerModePdaMenu_UpdateControls` translating `*(g_MouseInput+0x30) == 1` into `A` (`6.0`).
- **Hardware cursor:** `MouseDevice_ApplyCursorVisibility` drives Win32 `ShowCursor` / `ClipCursor` from `g_MouseInput+0x88`. No cursor is drawn into the D3D9 HUD render target.

### Pad and Flash key translation

- `FlashWidget`'s default `ControllerInput` handler forwards `ButtonPress`/`ButtonReleased` through `LuaGuiInternal_SendFlashInput` → `FlashWidget_EnqueueInput`. `FlashWidget_ProcessInputQueue` drains the queue via `FlashWidget_DispatchKey` into `GFxKeyEvent` (D-pad → arrows, left stick `9..0xc` → `WASD`, `A` → `VK_RETURN`, `B` → `VK_SHIFT`, `Y` → `VK_HOME`, `X` → `VK_BACK`) with 0.25 s auto-repeat (`FlashWidget_UpdateKeyRepeat`) on D-pad and left stick.
- **Closing the PDA vs other menus:** `pause_menu.gfx`, `store.swf`, `garage.swf`, `oTransit` (`map.swf`), `mrxguidialogbox`, and `mrxguinumericbox` all cancel/back out on `B` (id `8` → `VK_SHIFT` 16). In `topbar.gfx` (PDA), however, `topbarSelect` starts `false` on the Map/Support/Database tabs: `topbar.gfx` ignores `16` while `topbarSelect == false`, `support.swf` plays `soundError` at `section == 0`, and `database.swf`'s `closePDA` only plays `soundError`. Closing the PDA from controller/PC relies on `BACK` (`0x18`) → `Player_FrameUpdate` → `TogglePDA` → `mrxguipda._HandleToggleEvent` (`oPda:Close()`).
- `SendFlashLeftAnalogInput` / `SendFlashRightAnalogInput` (called only by `mrxguipda` in map/transit mode) invoke ActionScript `leftAnalog(x, y)` / `rightAnalog(x, y)`.
- On PC with no XInput controller attached, `g_ActivePadIndex` starts at `0` (so Shell and Pause read pad 0 unless a disconnect path resets it to `-1`, in which case Shell waits for START on pads 0–3).

## Rendering notes (`FlashWidget` and `MovieWidget`)

- **Separating `FlashWidget` records:** `FlashWidget_Draw` emits a self-contained contiguous range (`GuiRenderer_BeginDisplay` → stencil mask ops / draws → `GuiRenderer_EndDisplay`, advancing `g_PrimViewId` and painter's-order depth keys). It uses `RenderCmdOp::SetScreenConstants` (op 8) and `Clear` (`D3DCLEAR_STENCIL`, op 15), with no D3D scissor rect. Replaying a `FlashWidget` range onto a 1920×1080 target + `D24S8` needs no command patching; replaying onto a scaled/cropped target (like `vr/gui_layer_targets`) would require remapping op 8 in `RenderCmd_ExecuteStream`.
- **Main Menu Bink video (`MovieWidget`):** `Bink_DrawOverlays` (`RenderShell_EndSubView` step 5) only processes open/close and decodes frames into Bink textures. The quad is drawn in step 6 by `MovieWidget_Draw` → `Bink_DrawSlot` using the rect cached in `g_BinkOverlaySlot0Rect` at `MovieWidget_Play` (from `widget+0x40`). If `MovieWidget_Play` runs before 16:9 HUD layout activates, or `Bink_RescaleOverlayRects` rescales it on resize, that cached rect drifts out of sync with `widget+0x40`.
