# VR Satellite Designator

Handheld VR implementation of the five satellite supports (carpet bomb, rocket artillery, surgical strike, satellite-guided bomb, satellite-guided cluster bomb): keeps the player's VR eyes grounded in first person while rendering a live top-down satellite camera feed and the 2D `"Satellite overlay"` reticle/minigame onto a tablet held in either hand. Support-slot integration: [support_slot.md](support_slot.md). Game side: [reverse_engineering/designators.md](reverse_engineering/designators.md).

Code: `vr/vr_display.{hpp,cpp}`, `vr/satellite_designator.{hpp,cpp}`, `vr/satellite_feed.{hpp,cpp}`, `vr/SatelliteBlit.hlsl`, `hooks/satellite_designator.{hpp,cpp}`, `reimpl/player/select_view_mode.{hpp,cpp}`, `reimpl/render/build_scene_records.{hpp,cpp}`.

## Assets & shared `vr/vr_display`

- **Template (`assets/templates/weapons/Satellite Designator.toml`):** overrides stock `Satellite Designator` (`800052F3`, `WeaponTrigger`), reusing the 2-material `mc2vr_pda` model (`[ModelName]`, [mod_assets.md](mod_assets.md#handheld-pda)), `[[EquipmentDock]]` (`RemoteHardpoint = "FA761573"`, `LocalHardpoint = "HP_VR_Grip"`, `priority = 1.0`), `[VrDisplay]` (`GripHardpoint = "HP_VR_Grip"`, `ScreenHardpoint = "HP_VR_Screen"`, `ScreenWidth = 0.288`, `ScreenHeight = 0.162`, `Interactive = 0`), and `[VrWeapon]` (`OneHanded = 1`).
- **Shared display helper (`vr/vr_display.{hpp,cpp}`):** shared with `vr/pda_handheld` ([menus.md](menus.md#handheld-pda)). Resolves `[VrDisplay]` plus `HP_VR_Grip` / `HP_VR_Screen` from a live object once its pose record exists (`PoseStore_GetOwnerObject != nullptr`), computing `attach_local[0] = inverse(HP_VR_Grip)` for `kLeftPalm` (`FA761573`) and its sagittal mirror `attach_local[1] = S · attach_local[0] · S` (`S = diag(-1, 1, 1)`: `pos = (-x, y, z)`, `quat = (x, -y, -z, w)`) for `kRightPalm` (`F450ED0D`) — gripping the mirrored edge while keeping the screen upright toward the viewer.
- **Palm attachment:** `satellite_designator::on_before_attachments()` applies `attach_local[hand]` via `RuntimePhysicalLink` for any held `Source::kSupport` weapon carrying `[VrDisplay]` (standby and targeting alike).

## Dual-camera routing

- **Slot split (`reimpl::Player_SelectViewMode`, `0x006a1c70`):** for local player 0 while the HMD is in use and `pda_handheld` is inactive (`satellite_designator::route_to_slot1`), `PlayerModePda` (vtable `0x00bce648`) is excluded from `player + 0x08` so `g_CameraTable` slot 0 stays on `CamHuman` / `CamCar` (VR eyes remain first-person). Its `CamPda` (`mode + 0x0c`) is synced into slot 1 (`satellite_designator::sync_slot1`), re-activated from slot 0's pose (`CamActivateInfo_FromCamera` + `Cam_OnActivate`) so `CamPda` inherits the player's current yaw instead of defaulting to north (`0`).
- **Teardown:** `sync_slot1` clears slot 1 inside `Player_SelectViewMode` before `Player_ApplyModeChanges` deletes the removed `PlayerModePda`; a belt-and-braces MidHook at `PlayerModePda_OnExit` (`0x006a8c30`, `hooks/satellite_designator.cpp`) also clears slot 1 on non-`SelectViewMode` exits (e.g. level unload).
- **Mono slot 1 (`vr/camera_table.cpp`):** HMD union pose injection and frame calibration are gated to `slot_idx == 0`; slot 1 stays mono with `CamPda`'s own pose and projection.
- **Aim ray & Lua redirects:** while `slot1_entry_ready()` is true:
  - `reimpl::Player_UpdateAimRay` (`0x006a25c0`) reads slot 1 (casting along `CamPda`'s forward axis, skipping gun barrel aim and `Player_ScanAimTarget` which projects through slot 0);
  - `hooks/satellite_designator.cpp` MidHooks redirect `LuaPg_FindPointFromCamera` (`0x005d6a55`, slot 0 → slot 1) and `LuaPlayer_GetCameraXZHeading` (`0x005dac28`, player 0 → slot 1), and clamp `LuaGraphics_SetBoundaryEffect` (`0x005b2bb1`) to `0.0f` so the VR eyes remain full-color instead of turning monochrome.

## Offscreen feed & overlay

- **Build (`reimpl::RenderShell_BuildSceneRecords`, `0x0085ac50`):** when `slot1_entry_ready()`, configures unused split-view slot `views[2]` (`640×360`, 16:9, `postChain = 0`, `camera = slot 1`) and emits `[first, end)` after `views[1]` / `views[0]` (published in `LtiRenderer_PublishIfNewFrame` via `satellite_feed::on_publish()`). Skips shadows (`g_ShadowsEnabled = 0`, `frustumShadow.farZ = 0` so `GlobalLightData_Build` keeps `sun_visibility = 1.0`), depth prepass and occlusion queries (`view_objects.cpp`), sky (`sky_emit.cpp`), clouds (`clouds_emit.cpp`), water reflection, bloom, and HUD (`postChain = 0`).
- **Render & blit (`vr/satellite_feed.{hpp,cpp}`, `vr/SatelliteBlit.hlsl`):** in pass 1 of `PgPrimitive_SubmitToGPU` before `gui_layer_targets::draw()`, renders `[first, end)` into a `640×360` `A16B16G16R16F` HDR target (recognized as a linear scene buffer by `hooks/linear_scene.cpp` via `is_hdr_surface`) + `640×360` `D24S8` reversed-Z depth surface ([depth_precision.md](depth_precision.md)). While `is_submitting()` is true, `RenderShell_SetViewType` and `RenderCmd_ExecuteStream` skip foreign RT binds, clears, half-res passes, and stretch blits; records targeting auxiliary RTs (e.g. cloud noise) or non-scene passes are filtered out. `SatelliteBlit.hlsl` then exposes (from `adaptation::adapted_luminance`), tonemaps (ACES filmic under `shading=modern`, soft roll-off under classic), applies a subtle monochrome/contrast satellite grade, and blits into `gui_layers::kPda` (`mc2vr_pda`, `1280×720`). Both main eye passes skip satellite records.
- **2D overlay (`gui_layers::kPda`):** on targeting entry, `satellite_designator::on_frame()` calls `MrxVrSupport.TagSatelliteLayer(1)` ([mod_scripts.md](mod_scripts.md)) to tag `"Satellite overlay"` onto `gui_layers::kPda` (untagged on exit) and coordinates `kPda`'s wanted bit with `pda_handheld`. When `satellite_feed::drew_to_pda()` is true, `vr/gui_layer_targets` omits `D3DCLEAR_TARGET` on `kPda` (clearing only Z/stencil) so the 2D reticle and timing minigame composite directly over the live overhead feed ([gui_layers.md](gui_layers.md), [gui_layer_targets.md](gui_layer_targets.md)).

## Controls

- **Standby (grab / cycle):** equips the `Satellite Designator` tablet in either hand at no cost; the Support Selector stays visible and the holding hand's Use button cycles to the next support as usual ([support_slot.md](support_slot.md)).
- **Begin targeting (holding-hand trigger):** `hand_use::use` (`WeaponClass::kTrigger`, `Source::kSupport`) runs `Weapon_CanFire` → `Weapon_PullTriggerByHand` → `Weapon_FireShot` → `Weapon_ReleaseTriggerByHand` (clearing `inv +0x20`), firing `BeginSatelliteDesignation`: hides the Support Selector, disables cycling, enters `PlayerModePda`, and starts the live overhead feed.
- **Pan (`kMove`, left stick):** `satellite_designator::on_pad_bytes` (in `reimpl/input/pad_masks.cpp`) writes left-stick axes (`0.15` deadzone) into pad bytes `9..0xc` (`PlayerModePda_UpdateControls` / `CamPda`).
- **Minigame (holding-hand Use):** disarmed on entry until released (so a Use press that cycled onto the satellite cannot auto-fire), then each rising edge pulses pad byte `0x14` (`kRT`) to `0xff` for 1 frame to start and hit timing sectors; `pad[0x14]` is otherwise zeroed while active.
- **Cancel (grip release / hands inactive / damage):** grip release calls `satellite_designator::request_cancel()`, setting `mode_pda + 0x49 = 1` so `PlayerModePda_Update` invokes `SatelliteTargettingCancel`, and removes the temporary designator. If `PlayerModePda` exits while the consumed `WeaponTrigger` remains in hand (cancel or damage), `on_frame()` removes it via `hand_use::remove_designator` after a `400 ms` grace delay (`kStaleCleanupGraceMs`, exceeding Lua `PostEndStep`'s `0.2 s` completion timer so normal strike completion runs `Airstrike.RemoveDesignator` undisturbed).

## Logs

- `satellite: installed slot-1 teardown guard, Lua camera redirects, and boundary-effect clamp`
- `satellite: routed CamPda <ptr> to slot 1 (slot 0 kept <ptr>)` / `satellite: cleared CamPda <ptr> from slot 1[ on PlayerModePda exit]`
- `satellite: entered targeting mode (tagged Satellite overlay -> kPda)` / `satellite: exited targeting mode (untagged Satellite overlay; held trigger=…, cancel=0|1)`
- `satellite: resolved VrDisplay on <handle> (hand=0|1): …` / `satellite: <hand> hand Use -> pulsed RT (0x14)` / `satellite: requested cancel on PlayerModePda <ptr> (+0x49 = 1)`
- `hand_use: <hand> hand's trigger designator <handle>: fired=0|1 | frame …`
- `satellite_feed: created 640x360 A16B16G16R16F + D24S8 (reversed-Z) targets`; every 10 s: `satellite_feed: frames=… drawn=… records=… failures=…`.

## OPEN

- **Live verification:** exercise all 5 satellite supports (carpet bomb, rocket artillery, surgical strike, satellite-guided bomb, satellite-guided cluster bomb), left- and right-hand holds, damage cancel, minigame timing & strike completion, and `HP_VR_Grip` pose tuning.
