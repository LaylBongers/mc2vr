# Gameplay camera classes & player modes

The gameplay side upstream of `g_CameraTable` ([draw_camera_chain.md](draw_camera_chain.md)): which object produces the camera pose, and how it's chosen. Mapped statically 2026-11-10. Names, vtable labels and plates are in Ghidra (`Cam*_vtbl`, `PlayerMode*_vtbl`, `CamHuman_Update`, …). Mod-side use: [../first_person.md](../first_person.md).

## The camera object is the controller

- Each `g_CameraTable` slot (5 × 0x620) holds its current camera object at `+0x1e0`. `CameraTable_FillFromPose` calls the object's vtable slot 4, `Update(float dt)`, and then reads its output pose through `CameraEntity_GetPoseRecord`. So **the gameplay camera logic runs inside `CameraTable_FillLoop`**, on the game thread, in `InGameShellState_FramePipeline`, once per live slot per frame, in plaintext.
- Pose fields:
  - Working pose: `+0x24` pos, `+0x30` serial, `+0x34` quat. The class's update writes it.
  - Output pose: `+0x44`, `+0x50`, `+0x54`. `Cam_Update` copies the working pose here and bumps the serial. Everything downstream reads this one (`CameraEntity_GetPoseRecord`, which has 13 callers incl. `LuaCamera_GetYaw/GetPitch` and `LuaPg_SpawnFromCamera`).
- Base `Cam_Update` (vtable slot 4) is a template:
  1. Slot 15 (`Cam_ObstructionAdjust`), if byte `+0x4fc` is set.
  2. Slot 19.
  3. Velocities.
  4. Working → output copy.
  5. Slot 18.
- Derived classes compute the working pose and then call `Cam_Update`.
- Vtables are 20 slots. Slot 14 returns the class's type-name string, which is how the classes below were named.

| vtable | type name | notes |
|---|---|---|
| `0x00bce338` | — | abstract base (purecalls) |
| `0x00bce388` | `nullcam` | pushed on `Player_AttachCharacter` |
| `0x00bce3d8` | `free eye` | |
| `0x00bce428` | `binoculars` | binoculars and sniper (`bSniper`), focus distances |
| `0x00bce478` | `pda` | |
| `0x00bce4c8` | `ragdoll` | |
| `0x00bd2018` / `2068` / `2160` / `21b8` | `car` / `helicopter` / `tank` / `turret` | `PlayerModeVehicle_CreateCamera` |
| `0x00bd20b8` | `human` | **on-foot third-person orbit**, `CamHuman_Update` |
| `0x00bd2110` | `script` | look-at / hold shots |

Live census (2026-11-11, `debug_gameplay_census`), all in `g_CameraTable` slot 0, the only slot used:
- `human` on foot, including the crouch-zoom aim mode;
- `car` for the car and the boat;
- `turret` for the tank gunner seat, `tank` for the driver;
- `binoculars`;
- `pda` for the satellite / airstrike view;
- `nullcam` briefly at load;
- `ragdoll` when the character was thrown from a car (2 s, then `human`).

- `script` for the fixed cameras of the vehicle-hijack QTE (it hands over straight to the hijacked vehicle's camera, here `tank`) and of an NPC interaction.

The video cutscenes (Bink) use no game camera. Fixed-camera in-engine cutscenes weren't reached; they are presumably `script` too.

## Player modes

- The player's modes, their list, the pending-change queue and how they gate input: [player_modes.md](player_modes.md). Each mode is a small object; `+0xc` is its active camera, vtable `+0x10` (OnEnter) creates its cameras.
- Mode classes: null, PDA, PDA menu, binoculars, script, on-foot (`0x00bce750`), vehicle enter (`0x00bce7a8`), vehicle (`0x00bce800`), debug (`0x00bce598`).
- **Live (2026-11-11), reread 2026-12-22:** the census read player `+0x1c0`, which is the **pending-change queue**, not a stack (drained by `Player_ApplyModeChanges` at the end of every `Player_FrameUpdate`). So it showed only changes queued outside the player update (the PDA opening, the load's `null` mode), and "empty on foot and in vehicles" is expected. The on-foot and vehicle modes live in the player `+0x04` list and own the `human` / vehicle cameras.
- The game updates every player slot each frame, including the unused co-op slot, which has no character (`+0x20` = 0).
- Mode code reads the controller input (`ControllerInput`, `RightAnalogX/Y` in `FUN_006ab250`) and posts UI events (`BinocularsEnter/Update/Exit`, `nZoomLevel`).
- `PlayerModeOnFoot_CreateCameras` builds a `CamHuman` with pivot offset **(0, 1.75, 0)** and a `CamRagdoll`.
- The script mode is **cinematic mode**: its constructor at `0x006b41b0` is the body of `Player_SetCinematicMode` (thunk `0x006a2250`, reached through a lazily patched slot; callers Lua `Player.SetCinematicMode` and a network mirror), which stores it at player `+0x1b4` ([weapon_inventory.md](weapon_inventory.md#scene-starts-static-2026-12-22)). Its OnEnter builds the `script` camera; one other owner builds that camera too (`0x0046b530`, no static caller), so a `script` camera alone doesn't prove cinematic mode. The camera classes themselves are plaintext.

## CamHuman (on-foot)

- Target character: via the `+0x20` handle (the pose-store and `PhysicsActor` key; the pivot code also reads `+0x1c`).
- Orbit yaw: `+0x618`. Normalized pitch: `+0x61c`, in [0, 1].
- Rotation: `RotationX(−pitch)·RotationY(yaw+π)`.
- Pivot and offset, then collision (`FUN_0071e710`). It writes the working pose, then calls `Cam_Update`, which may run the obstruction pull-in and `CamCtrl_NearPlaneClearance` ([view_frustum.md](view_frustum.md)).
- Every callee is plaintext. No SecuROM involvement.
- Look assist (static 2026-12-22, `CamHuman_ComputeLookDeltas`): its only assist input is the camera's **lock target**, the handle `CamHuman_FindLockTarget` returns (stored at `+0x98c`): 0 while the player rides; else the player's aim target `+0x11c` (validated by `FUN_0070d3b0`); else the previous lock while it stays within an angle window of the view; 0 when nothing qualifies. (Without a player record it scans human actors in a cone ahead with line of sight.) With a lock target:
  - **friction**: the look rate `+0x760` (multiplies stick and mouse) eases to 0.8 instead of 1.0 while the stick is below 0.99 deflection (full deflection for 0.25 s snaps it to 1.0) (`CamHuman_StepLookFriction`);
  - **acceleration damping**: the stick's turn-acceleration boost (the response curves at `+0x620`/`+0x658`/`+0x690`/`+0x6c8`) is cut to 0.25·x + 0.75 (`LookAccel_Step`);
  - **yaw pull** (`CamHuman_ApplyYawAssist` → `LookAssist_YawPull`, state at `+0x784`): when the view's yaw error to the target grows, part of it is added back to the yaw delta: strength `+0x780` (eased toward `+0x9e0` moving / `+0x9e4` idle / `+0x9e8` full stick / `+0x9ec` with `+0x99c`; 0.7 / 1.0 for 3 s after aim mode turns on) × the horizontal assist lerped close → far over 5–25 m (`+0x9d8`/`+0x9dc`, the camera modifier's), ramped in over 0.25 s on a target, out over 0.25 s after losing it. Yaw only; nothing in the look deltas pitches toward the target.
  - With 0, all three take their untargeted branch. VR first person passes 0 ([../first_person_camera.md](../first_person_camera.md)).
- Look input: `CamHuman_ComputeLookDeltas` turns the stick at `+0x610`/`+0x614` and the **mouse** at `+0x10`/`+0x14` (live: deltas up to ~24 per frame while the mouse moved, stick 0 without a gamepad) into the yaw/pitch deltas. Yaw is in radians, wrapping at ±π; pitch is in [0, 1], 0.5 at rest. `+0x7dd` was set in the crouch-zoom aim windows. The stick gets there through VM code ([player_input.md](player_input.md#look-path)), probably as the camera event `0x574220ac` that `CameraTable_FillLoop` dispatches through vtable `+0x18`. `debug_gameplay_census` logs the fields.

## CamCar

- `CamCar_Update` (`0x00717ba0`, slot 4, thiscall(cam, dt)) has a view toggle: a request flag `+0x618` flips the view mode `+0x61c`, then `CamCar_Reset` (re-seeds the orbit, clears `+0x618`, the inputs and `+0x6c8`).
- In mode 1 (the in-car view) it turns obstruction off (`+0x4fc = 0`) and computes the view with `CamCar_UpdateInCarView` and zeroes `+0x514`, cancelling a switch blend. Otherwise it turns obstruction on and orbits (`CamCar_UpdateOrbitView`). Field map: the `CamCar_Ctor` / `CamCar_Update` plates. Either way it then calls `Cam_Update`.
- `+0x4fc` is per-camera configuration, not a detection result. Constructors set it (`CamHuman_Ctor`: on), and only `CamCar_Update` changes it per frame. The CamHuman first-person view follows the same pattern ([../first_person.md](../first_person.md)).
- **The in-car view is a hood camera** (static 2026-12-23): rigid to the vehicle pose (`+0x20`), rotation vehicle · RotationX(`+0x69c`), position vehicle + rotated `+0x690`; with `+0x6c8` (look back, momentary) RotationX(`+0x6ac`) · RotationY(π) at `+0x6a0`. No look input. The offsets are the seat's `CameraCarPreset` `FirstPersonOffset`/`Pitch`/`ReverseOffset`/`ReversePitch`; in the shipped data every one sits on the vehicle's centre line (x = 0 but one), usually ahead of the driver (Austin (0, 2.65, 2.6), the boats metres up): not the driver's eye.
- **Events** (`CamCar_HandleEvent`, only for its character `+0x6bc`): `0xa4df446d` → `+0x618` (toggle), `0xaa535a9f` → `+0x6c8` (look back), `0x5d4c76bf` reset, the stick (`+0x610/+0x614`), the mouse (`+0x10/+0x14`), `0xdd8fbbcf` pitch (`LuaCamera_SetPitch`). The toggle, look-back and reset are posted only by `VehicleSeat_UpdateWeapon` (every seat variant): logical id 4 pressed (presumably D-pad right) toggles, R3 held looks back, R3 released resets. So the in-car view is reachable in the shipped game (not live-checked).
- The speed fov: slot 19 (`CamCar_UpdateSpeedFov`) blends `DefaultFov`/`MaxFov`/`FovMaxSpeed` (`+0x6b0..+0x6b8`) into `+0x5e8`.

## Vehicle camera presets

`PlayerModeVehicle_CreateCamera` (static 2026-12-23) builds the camera from the player's seat (relation `SeatLink`): the first preset component owned by the seat picks the class — `CameraTank` → CamTank, `CameraHelicopter` → CamHeli, `CameraTurret` → CamTurret (on the `TurretName` hardpoint), `CameraCarPresetLink` (SeatName, PresetTemplate → a `CameraCarPreset`) → CamCar. Without one, the seat's controller component decides: Car, Boat, LW (`livingworld`) and none → CamCar, Tank → CamTank, Helicopter → CamHeli, Ladder → CamHuman (pivot (0, −1, 0)). Every vehicle camera gets the character handle; CamCar's pose target `+0x20` is the vehicle. Only CamCar has an in-car view; CamHeli is a lagged chase camera, CamTank an orbit, CamTurret a clamped yaw/pitch view over the turret. The class follows the seat, not the vehicle type: the LAV and the APC passenger seat have car presets. Field lists: the schema loaders `0x0065e140` (car), `0x0065e370` (heli), `0x0065e570` (turret), `0x0065e7d0` (tank); data: `tools/tdb_dump.py … dump CameraCarPreset` ([tdb_format.md](tdb_format.md)).

## Camera switch blend

Static 2026-12-23. When the player's view owner changes (`Player_SelectViewMode` → `CamSlot_SetCamera`), the new camera blends from the slot's last rendered pose: `Cam_BeginSwitchBlend` stores it relative to the new camera's focus point, and `Cam_UpdateSwitchBlend` (base slot 18, at the end of `Cam_Update`) moves the output pose from it by yaw/pitch about the focus. Blend time by old → new class (slot 11 class ids: human 6, heli 7, car 8, turret 9, tank 10): human → car/heli/tank/human and car → human 2 s; → turret its `CameraBlendTime`; otherwise none. `CamSlot_ShouldCutOnSwitch` cuts instead when the old camera is a car in its in-car view, or a human camera starts within 0.5 m of the old position. So the engine's own first-person view never blends: it cuts out, and it cancels a blend into it (`+0x514`).

## CamTurret

`CamTurret_Update`: the base is the vehicle pose, times the `TurretName` hardpoint when set. Yaw `+0x618` / pitch `+0x61c` are world angles stepped by input × speed (+ aim assist) and clamped to the base ± the limits (`CamTurret_ClampAngle`), so the view holds its world direction while the vehicle turns. **The gun follows the camera:** `Player_UpdateAimRay` casts from the camera slot, and `VehicleSeat_UpdateWeapon` hands the aim point (player `+0x124`) to `Weapon_SetAimPoint`. What turns the turret mesh (ControllerTurret) isn't traced.

## OPEN

- The fields still to decode, in priority order:
  - the offset path (`FUN_0071c360`); the rest of `CamHuman_FindLockTarget` past the lock-target choice;
  - `+0x7dd` (set in the crouch-zoom aim mode; aim, crouch, or both?);
  - the zoom/aim offsets (the `CameraZoomOffset`/`CameraYawOffset`/`CameraPitchOffset` schema at `FUN_0065a3c0`, the `CameraOffset*` / `CameraBlendTime` schema at `FUN_0065e570`/`FUN_0065e7d0`);
  - how blending between cameras works on a mode switch: closed 2026-12-23, [Camera switch blend](#camera-switch-blend).
- Whether aim and character heading read the camera's output pose or CamHuman's yaw/pitch fields directly.
- Who owns and switches the gameplay cameras: closed 2026-12-22, the on-foot / vehicle modes in the player `+0x04` list ([player_modes.md](player_modes.md)).
- Whether the gamepad stick lands in `+0x610`/`+0x614` (the run used mouse and keyboard).
