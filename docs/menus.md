# VR menus

Tethered vertical menu presentation, handheld left-hand PDA mode, directional controller point-and-click, left-stick menu navigation, and VR menu buttons. Engine/script side: [reverse_engineering/menus.md](reverse_engineering/menus.md). HUD layout & capture: [hud.md](hud.md). Input actions: [input_injection.md](input_injection.md).

Code: `vr/vr_menu.{hpp,cpp}`, `vr/vr_display.{hpp,cpp}`, `vr/pda_handheld.{hpp,cpp}`, `vr/ui_stage.{hpp,cpp}`, `vr/ui_pointer.{hpp,cpp}`, `vr/ui_compositor.{hpp,cpp}`, `vr/UiPanel.hlsl`, `reimpl/input/update_mouse.{hpp,cpp}`, `reimpl/gui/widget_mouse_hit.{hpp,cpp}`, `reimpl/gui/movie_widget_draw.{hpp,cpp}`.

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
- **Compositing (`vr/ui_compositor.{hpp,cpp}`, `vr/UiPanel.hlsl`, `vr/ui_stage.{hpp,cpp}`):** generic stereo 3D overlay compositor that draws up to `kMaxQuads` (8) premultiplied-alpha textures (`Space::View` head-locked, `Space::Stage` stage-anchored, or `Space::World` depth-tested world quads via `view_rewrite::pass_eye_camera` for [hand_panels.md](hand_panels.md); plus `cursor_only` dot quads with `cursorParams.z > 1.5`) and `kMaxBeams` (2) STAGE-space controller laser beams in a single D3D9 state block per eye pass. `Space::View` / `Space::Stage` project directly from each eye's OpenXR pose and asymmetric FOV (`view_rewrite::frame_eyes`) plus `tracking::tracking_in_local` (STAGE → LOCAL), working without a 3D scene camera (Main Menu, Loading) and while world time is paused (Pause, PDA). `vr/ui_stage` coordinates panel/pointer assembly once in pass 1 and calls `ui_compositor::draw(pass)` in both passes so `reimpl/render/submit_to_gpu.cpp` stays feature-agnostic.

## Handheld PDA

`vr/pda_handheld.{hpp,cpp}` mounts the interactive PDA Flash UI onto a 2-material 3D tablet held in the player's left hand, operated by pointing and clicking with the right hand.

- **Config & fallback:** `pda_mode=handheld|screen` (default `handheld`, `conf/mc2vr.conf`). Active when `pda_mode=handheld`, `gui_layers::active()`, a PDA Flash widget resolves (via `g_PdaActivePlayer + 0x390`, or `g_PdaRegisteredWidget` `0x017baa90` while `g_GameFlowState == kPda` for PMC HQ interiors where `nFakePlayerX != nil` clears `g_PdaActivePlayer`), the player is tracked on foot (`full_body::tracked_character`) or in a first-person vehicle seat (`full_body::seated_character`), and template `"MC2VR PDA"` carries a valid `[VrDisplay]` row. Falls back automatically to `vr_menu`'s tethered vertical panel when `pda_mode=screen`, untracked, missing `[VrDisplay]`, or for menus that set neither global (such as `oTransit` or non-PDA menus).
- **3D model, hardpoints & render layer:** resolves from-scratch template `MC2VR PDA` via `Template_FindByNameHash("MC2VR PDA")`, its model hash via `Object_GetModelHash`, and its `[VrDisplay]` component (`ScreenHardpoint`, `GripHardpoint`, `ScreenWidth`, `ScreenHeight`, `Interactive`; [mod_assets.md](mod_assets.md#handheld-pda)). The template also carries `[[EquipmentDock]]` (`RemoteHardpoint = "FA761573"`, `LocalHardpoint = "HP_VR_Grip"`) for previewing in `mc2vr_editor`. Hardpoint resolution, palm attachment (`inverse(HP_VR_Grip)`), world-space screen pose computation, and STAGE-space pointer registration live in the shared `vr/vr_display.{hpp,cpp}` helper (also used by `vr/satellite_designator`, [satellite_designator.md](satellite_designator.md)). Once the spawned `mc2vr_pda` model's pose record is live (`PoseStore_GetOwnerObject != nullptr`), `vr_display::resolve` caches `HP_VR_Grip` / `HP_VR_Screen` and `vr/pda_handheld` attaches `MC2VR PDA` to the player's stock left palm (`kLeftPalm`, `FA761573`) with `attach_local[0]`. Its recessed screen (`mc2vr_pda_screen`) samples the engine-registered `mc2vr_pda` render target (`gui_layers::kPda`, `1280×720+D24S8`, [gui_layers.md](gui_layers.md), [gui_layer_targets.md](gui_layer_targets.md)).
- **Unpaused gameplay while open (multiplayer-style):** `GameFlowPda_OnEnter` sets `g_WorldPaused = 1` and arms `g_SoundSystem+0x32 = 1` (`SoundSystem_Update` zero-dt audio pause via `SoundSystem_SetWorldPaused`). While handheld PDA is active in `kPda` flow, `update_surface()` and `on_frame()` immediately clear `g_WorldPaused = 0` (and clear `g_SoundSystem+0x32 = 0` when audio is not already paused) so world time, audio, and full-body posing keep running natively without any pause-time posing hook. If handheld mode deactivates while still in `kPda` flow (e.g. tracking lost or `pda_mode` switched), `deactivate()` restores `g_WorldPaused = 1` and `g_SoundSystem+0x32 = 1`. Pause menu (`kPause`), `pda_mode=screen`, and `oTransit` remain unchanged.
- **Seated `AttachSys` root queuing:** while seated (`tracked_character() == 0 && seated_character() != 0`), `on_before_attachments()` walks `RuntimePhysicalLink` upward to the unparented root ancestor (the vehicle) and calls `AttachSys_QueueRoot` so the attached PDA updates smoothly in seats.
- **Widget routing & backdrop suppression:** `on_frame()` tags the resolved PDA Flash widget (`g_PdaActivePlayer + 0x390`, or `g_PdaRegisteredWidget` in PMC HQ) into `gui_layers::kPda`, and suppresses its sibling fullscreen backdrop image (`oBg`: same parent, `kWidgetImage`, `scaleMode != 0`) via `skipDraw = 1` (restored on close).
- **Weapon & grip suppression:** hides any held left-hand weapon (`kInstanceFlags` bit 0) while the PDA is open (restored on close or weapon change), and `weapons_provider::two_hand_grip` returns false while `pda_handheld::active()` so the right hand never snaps to a gun's foregrip.
- **Right-hand pointer & `Space::World` cursor dot:** `update_surface()` computes the PDA screen's exact world-space pose as `palm_world × inverse(GripHardpoint) × ScreenHardpoint` (from `Object_GetHardpointWorldMatrix` on `kLeftPalm` + the cached local hardpoints, sized by `VrDisplay.ScreenWidth` / `ScreenHeight`), maps it into OpenXR STAGE space via `full_body::StageFrame` (`eye_world`, `stage_to_world`, `scale`) so the right-hand laser terminates flush on the 3D screen, registers `ui_pointer::Surface` (`pda_handheld::kSurfaceId = 2`, `hand_mask = 1 << 1`, right hand only) when `VrDisplay.Interactive != 0`, and publishes the world-space `ScreenPose` via seqlock (refreshed again in `on_before_attachments()` right after `full_body::on_pose()` for zero-frame lag). `ui_stage` emits only the right hand's STAGE laser beam and draws the `cursor_only = true` dot quad in `Space::World` (`depth_test = true`, `one_sided = true`, `0.5 mm` ahead of the screen face).

## Point-and-click (`vr/ui_pointer.{hpp,cpp}`)

- Generic multi-surface, dual-hand 3D pointer & engine mouse bridge: any interactive STAGE-space quad registers a `ui_pointer::Surface` (up to `kMaxSurfaces` = 8, carrying its STAGE pose, mapped 1920×1080 HUD rect, and per-surface `hand_mask` bitmask). `vr_menu` registers its menu panel (`vr_menu::kSurfaceId = 1`, both hands); `pda_handheld` registers the PDA screen (`pda_handheld::kSurfaceId = 2`, right hand only).
- Raycasts, smooths, and click-stabilizes (`90 ms` lock) **both** controllers (`kAimLeft` / `kAimRight`) independently every frame (`Result::hand[2]`), so switching hands mid-hover has zero jump and future multi-panel VR UI can receive simultaneous dual-hand hits/beams.
- `primary_hand` (default right; switches immediately when the other hand pulls trigger or is the only hitting hand) bridges into the engine's single mouse pipeline via reimplemented `Input_UpdateMouse` (`reimpl/input/update_mouse.cpp`, `0x004fda70`). Right after `MouseDevice_Poll()`, `ui_stage::on_mouse_poll()` runs `ui_pointer::begin_frame()` → surface producers (`vr_menu::update_panel()`, `pda_handheld::update_surface()`) → `ui_pointer::update()`:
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

Reimplemented `MovieWidget_Draw` (`0x006219a0`, `reimpl/gui/movie_widget_draw.cpp`) keeps the active `g_BinkOverlaySlots` entry's integer pixel rect (`slot + 0x10`) synced with `MovieWidget`'s laid-out `1920×1080` `pixelRect` while `hud::layout_16x9()` is active.

## Log

- `vr_menu: state <old> -> <new>` on every menu-kind transition.
- `pda_handheld: spawned PDA …` / `resolved VrDisplay …` / `removed PDA …` / `tagged Flash widget …` / `suppressed backdrop widget …` / `hid left-hand weapon …` on transitions.
- Every 10 s (while active or after opens): `vr_menu: kind=… active=… stick=… | confirm=… back=… | open pda=… pause=…`, `pda_handheld: window active=… seatedQueued=… | spawns=… removes=… lost=… failed=… | now handle=…`, `ui_pointer: active=… hit=… clicks=… hovered2d=…`, `ui_compositor: passes=… quads=… beams=… failures=…`.

## OPEN

- **Live 2026-12-29 (`mc2vr_carrier.log`, 19:21–19:24):** all four tethered menu contexts (`shell`, `pause`, `pda`, `ingame_dialog`) plus `loading` verified end-to-end — `ui_compositor` (`failures=0`), `ui_pointer` (ray hits + trigger clicks, incl. 2D NPC dialogue `hovered2d=136` + click), left-stick navigation, right-A confirm, left-B short PDA / long Pause / in-menu Back (incl. PDA close), Main Menu Bink video alignment, and reimplemented `Input_UpdateMouse` / `Widget_CheckMouseHit` / `MovieWidget_Draw` all live-verified with zero errors or depth misses.
- **Handheld PDA live verification:** verify left-hand 3D `mc2vr_pda` model (outdoors, in PMC HQ via `g_PdaRegisteredWidget`, and in vehicle seats), `mc2vr_pda` `1280×720+D24S8` Flash layer, unpaused world + audio while open, seated `AttachSys` queuing, `oBg` suppression, left-hand weapon hiding, right-hand laser + `cursor_only` dot, and `pda_mode=screen` / `oTransit` tethered fallback.
- Future work: wrist radar or other diegetic interactive panels can reuse `gui_layers` + `ui_stage` + `ui_pointer`, with per-layer `FlashWidget_Update` mouse routing when two interactive Flash panels are active simultaneously.
