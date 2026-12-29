# VR menus

Tethered vertical menu presentation, directional controller point-and-click, left-stick menu navigation, and VR menu buttons. Engine/script side: [reverse_engineering/menus.md](reverse_engineering/menus.md). HUD layout & capture: [hud.md](hud.md). Input actions: [input_injection.md](input_injection.md).

Code: `vr/vr_menu.{hpp,cpp}`, `vr/ui_stage.{hpp,cpp}`, `vr/ui_pointer.{hpp,cpp}`, `vr/ui_compositor.{hpp,cpp}`, `vr/UiPanel.hlsl`, `reimpl/input/update_mouse.{hpp,cpp}`, `reimpl/gui/widget_mouse_hit.{hpp,cpp}`, `reimpl/gui/movie_widget_draw.{hpp,cpp}`.

## Menu classification (`vr_menu::MenuKind`)

Evaluated each frame on the update thread while the HMD is in use (`render_size::hmd_in_use`):

- **`Shell`**: `g_GameFlowState` hash `Shell` (`0x51bff7b1`) or `ModalShell` (`0x9ac591fb`) — Main Menu.
- **`Pause`**: `Pause` (`0xc8192fe5`) or `g_PauseFlashWidget != nullptr` — Escape / Pause menu.
- **`Pda`**: `PDA` (`0xfa62754e`) or `g_PdaActivePlayer != nullptr` — PDA menu (incl. map tab).
- **`InGameDialog`**: `InGame` (`0x57b5e35a`) with `PlayerModePdaMenu` dialog flag (`player+0x1a4` → `+0x18 != 0`), `g_UiMouseEnabled != 0`, or hardware cursor visible (`g_MouseInput+0x88 != 0`) — NPC dialogs, briefings, numeric wager box, shops, garage, transit.
- **`Loading`**: `Loading`, `Streaming`, `Precache`, `Attract`, `Intro` — shown on the vertical tethered panel without interactive pointer/stick routing.
- **`None`**: normal gameplay (head-locked HUD).

## Tethered vertical panel & stereo compositor

- **Geometry:** fixed `1.8 m` distance, `65°` horizontal width (16:9), strictly upright (`up = (0, 1, 0)` in OpenXR STAGE space, zero pitch/roll). No config options.
- **Tethering:** snaps to the user's horizontal view direction and eye position on entry (with a `500 ms` grace window so rapid NPC submenu transitions keep the same anchor). Follows smoothly once head yaw exceeds a `±36°` comfort deadzone (wider than the panel's `32.5°` half-width, so scanning edge to edge stays stationary) or head position moves past `0.25 m` horizontally / `0.15 m` vertically.
- **Compositing (`vr/ui_compositor.{hpp,cpp}`, `vr/UiPanel.hlsl`, `vr/ui_stage.{hpp,cpp}`):** generic stereo 3D overlay compositor that draws up to `kMaxQuads` (8) premultiplied-alpha textures (`Space::View` head-locked or `Space::Stage` world/stage-anchored) and `kMaxBeams` (2) STAGE-space controller laser beams in a single D3D9 state block per eye pass, projected directly from each eye's OpenXR pose and asymmetric FOV (`view_rewrite::frame_eyes`) plus `tracking::tracking_in_local` (STAGE → LOCAL). Works without a 3D scene camera (Main Menu, Loading) and while world time is paused (Pause, PDA). `vr/ui_stage` coordinates panel/pointer assembly once in pass 1 and calls `ui_compositor::draw(pass)` in both passes so `reimpl/render/submit_to_gpu.cpp` stays feature-agnostic.

## Point-and-click (`vr/ui_pointer.{hpp,cpp}`)

- Generic multi-surface, dual-hand 3D pointer & engine mouse bridge: any interactive STAGE-space quad registers a `ui_pointer::Surface` (up to `kMaxSurfaces` = 8, carrying its STAGE pose and mapped 1920×1080 HUD rect). `vr_menu` registers its menu panel (`vr_menu::kSurfaceId = 1`).
- Raycasts, smooths, and click-stabilizes (`90 ms` lock) **both** controllers (`kAimLeft` / `kAimRight`) independently every frame (`Result::hand[2]`), so switching hands mid-hover has zero jump and future multi-panel VR UI can receive simultaneous dual-hand hits/beams.
- `primary_hand` (default right; switches immediately when the other hand pulls trigger or is the only hitting hand) bridges into the engine's single mouse pipeline via reimplemented `Input_UpdateMouse` (`reimpl/input/update_mouse.cpp`, `0x004fda70`). Right after `MouseDevice_Poll()`, `ui_stage::on_mouse_poll()` runs `ui_pointer::begin_frame()` → surface producers (`vr_menu::update_panel()`) → `ui_pointer::update()`:
  - `g_MousePosX/Y` in `1920×1080` HUD layout pixels and `g_MouseButtonMask` bit 0 for Scaleform `FlashWidget_Update` (`NotifyMouseState`);
  - `Input_UpdateMouse` queues `"OnMouseMove"` to `g_GuiMgr+0x5c` directly whenever either the physical mouse moved or `ui_pointer` moved / changed `g_HoveredWidgetId` (required by `mrxguidialogbox` / `mrxguinumericbox` Lua hover handlers);
  - `g_MouseInput + 0x30` LMB edge (`1` pressed / `3` held / `2` released, only when physical LMB is idle) for 2D widget clicks in `PlayerModePdaMenu_UpdateControls`.
- **2D widget hit-testing (`reimpl/gui/widget_mouse_hit.cpp`, `Widget_CheckMouseHit` `0x00626f40`):** reimplemented to fix a stock engine bug where `Widget_CheckMouseHit` added 640×480 design `GetWidth()`/`GetHeight()` to 1920×1080 `pixelRect` origins (shrinking every 2D hitbox by `2.25×` at 1080p); uses `pixelRect` directly and scales `GetWidth()`/`GetHeight()` by `uiScale` (`H/480`) for degenerate edges (like `mrxguidialogbox` options created with `SetLocation(x1, y, x2, y)`), and runs whenever `g_UiMouseEnabled != 0 || ui_pointer::active()`.
- Physical desktop mouse remains usable whenever VR controllers are not aiming at any surface.
- `vr/interaction_game.cpp` and `vr/controls.cpp` suppress gameplay interactions and commands while `vr_menu::interactive()` or `ui_pointer::active()` is true.

## Left stick & menu buttons (`PadState_UpdateMasks`, pad 0)

- **Left stick (`kMove`):** merged into pad 0 bytes `9..0xc` while interactive (cardinal-biased in discrete menus so vertical scrolling avoids stray tab switches; full 360° analog in `Pda` for map/transit panning; `kTurn` also merged into `0xd..0x10` in `Pda`). Sets `g_PadAnyInput = 1` so pad latching stays intact, and guards `g_ActivePadIndex >= 0` in Shell.
- **Right A (`kPrimary`, right hand):** merged as Confirm (`A`, id `6`) while interactive (disarmed on menu entry until released so pressing Use to talk to an NPC doesn't auto-confirm option 1).
- **Left B (`kMenu`, Touch left Y):**
  - Outside menus (gameplay): short press (`< 450 ms`) opens PDA (`BACK`, id `0x18`); long press (`>= 450 ms`) opens Pause (`START`, id `0x17`).
  - Inside interactive menus: sends `BACK` (`0x18`, `TogglePDA`) in `Pda` (since `topbar.gfx`'s Map/Support/Database tabs don't close the PDA on `B` at top level), and `B` (id `8`) in `Shell`, `Pause`, and `InGameDialog` (normal controller cancel / navigate back). Holding across a menu open/close transition never double-triggers.

## Main Menu Bink video sync

Reimplemented `MovieWidget_Draw` (`0x006219a0`, `reimpl/gui/movie_widget_draw.cpp`) keeps the active Bink overlay slot's integer pixel rect (`slot + 0x10`) synced with `MovieWidget`'s laid-out `1920×1080` `pixelRect` while `hud::layout_16x9()` is active.

## Log

- `vr_menu: state <old> -> <new>` on every menu-kind transition.
- Every 10 s (while active or after opens): `vr_menu: kind=… active=… stick=… | confirm=… back=… | open pda=… pause=…`, `ui_pointer: active=… hit=… clicks=… hovered2d=…`, `ui_compositor: passes=… quads=… beams=… failures=…`.

## OPEN

- **Live 2026-12-29 (`mc2vr_carrier.log`, 19:21–19:24):** all four menu contexts (`shell`, `pause`, `pda`, `ingame_dialog`) plus `loading` verified end-to-end — `ui_compositor` (`failures=0`), `ui_pointer` (ray hits + trigger clicks, incl. 2D NPC dialogue `hovered2d=136` + click), left-stick navigation, right-A confirm, left-B short PDA / long Pause / in-menu Back (incl. PDA close), Main Menu Bink video alignment, and reimplemented `Input_UpdateMouse` / `Widget_CheckMouseHit` / `MovieWidget_Draw` all live-verified with zero errors or depth misses.
- No open menu blockers. Future work: diegetic interactive panels (handheld PDA, wrist radar) can reuse `gui_layers` + `ui_stage` + `ui_pointer`, with per-layer `FlashWidget_Update` mouse routing when two interactive Flash panels are active simultaneously.
