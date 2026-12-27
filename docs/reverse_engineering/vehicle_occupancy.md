# Vehicle occupancy: enter, seat, exit

How a human gets into a seat, rides, and gets out, and what our code can poll for each step. Static, 2026-12-23; per-address detail on the Ghidra plates (`VehicleSystem_Update`, `Vehicle_RequestEnter`, `Vehicle_AttachToSeat`, `Vehicle_RequestExit`, `Rider_GetSeat`, `g_CompType_SeatParameters`, `Rider_PostSteerAnim`). The player-mode side: [player_modes.md](player_modes.md). Cameras: [camera_classes.md](camera_classes.md#vehicle-camera-presets). Mod-side use: [../vehicle_first_person.md](../vehicle_first_person.md).

## The occupant state machine

- `VehicleSystem_Update` (per frame, in `InGameShellState_FramePipeline`) runs every occupant record (relation `g_Rel_RiderSeat`: `+4` state, `+8` target). Requests come in through `VehicleSystem_HandleRequest` (0 enter, 4 exit, 8 seat change, 0x10 cut the exit short). A step advances when its animation action finishes (`VehicleOccupant_OnActionDone`, by state).
- The player modes hear it as events on a broadcast queue (`EventQueue36_Post`; record `+0x0c` type, `+0x10` human).

| step | function | event | player mode after |
|---|---|---|---|
| enter accepted (before any animation) | `Vehicle_RequestEnter` | 2 (refused: 1) | VehicleEnter |
| approach / door, then get-in action | states 6 (5: hijack) → 1 | — | VehicleEnter |
| get-in finished: seat link set, state 0 | `Vehicle_AttachToSeat` | 3 | Vehicle |
| exit start (seated only) | `Vehicle_RequestExit` | 6 | **OnFoot**, still seat-linked |
| get-out finished | `Vehicle_DetachFromSeat` | 7 | OnFoot |
| seat change start / done | `Vehicle_RequestSeatChange` / `Vehicle_CompleteSeatChange` | 0xa / 0xb | Vehicle, then a new Vehicle |

- **Immediate paths:** `Vehicle_EnterSeatImmediate` posts 2 and 3 in one call; `Vehicle_ExitImmediate` and `Vehicle_BailOut` (exit kinds 2/3, chosen by speed against the seat's thresholds in `Vehicle_SelectExitKind`) post 6 and 7 in one call.
- **Hijack:** `Vehicle_StartHijack` → 2 with the Lua QTE (`script` camera); `Vehicle_HijackComplete` → `Vehicle_AttachToSeat` → 3, or `Vehicle_CancelEnter` → 1.
- Stick input during the get-out action ends it early (request 0x10 from `ControllerPlayer_UpdateOnFoot`).

## Polling (update thread, after `Player_FrameUpdate`)

- The base mode's vtable in the player's list: OnFoot → VehicleEnter = entering; → Vehicle = **seated** (whatever came before: some enters skip VehicleEnter); Vehicle → OnFoot = exit started; a new Vehicle mode object = seat change done.
- On foot again = the human has no seat (`Rider_GetSeat` returns 0). The occupant state separates the phases (entering 6 → 1 → 0; exiting 2/9 → 10 → gone).

## The seat

- **Seat of a rider:** `Rider_GetSeat` (EAX = rider handle → seat handle | 0), over `g_Rel_RiderSeat`. Seat → vehicle: `g_Rel_SeatLink`, or the rider's physical-link parent.
- **Seat flags:** `SeatParameters` (`g_CompType_SeatParameters`, a 0x14-byte record per seat, `ComponentStore_Find`): `+0` flags (bit 0 driver, 1 gunner, 7 `bIsRiderInvisible`, 8 rider vulnerable, …), `+4` uStowSeat, `+8` TossSpeedChange, `+0xc` MinDitchSpeed, `+0x10` SeatDieAction. `bIsRiderInvisible` hides the rider's scene instance when seating completes (and on seat changes and new instances). It doesn't touch damage.
- **Attachment:** the rider is a child of the vehicle in `g_Rel_RuntimePhysicalLink` (the weapons' link), parent hardpoint hash at record `+0`, local pose identity. So the rider's root is the seat hardpoint's world frame, and the seat animation moves bones only. The frame is `Object_GetHardpointWorldMatrix(vehicle, hash)`. The attach pass runs after the camera fill, so at camera time the rider's own root is last frame's: compose from the vehicle instead.
- **Steering animation:** driven by steer events (`Rider_PostSteerAnim`): bikes and jetskis/boats get an analog steer (±45° → `RuntimeAnimationParams` `+4`), every other vehicle one of five discrete steer poses (thresholds ±0.1, ±0.8).
- **Seat clips:** chosen per seat name and the vehicle's `VehicleAnimationSet` through the ActionTable and the vehicle AnimationTable; they place the body through `Bone_Root`'s translation: [vehicle_seat_animations.md](vehicle_seat_animations.md).

## OPEN

- State 10's action-done path (a VM thunk), state 0xe, request 0xc, the component flag that skips VehicleEnter, exit kinds 1/4/5.
- Whether "action finished" is the clip's end or a blend-out point.
- Who posts the steer events.
- That the link's hardpoint hash is SeatLink's `Hardpoint` (it comes through a VM thunk: read the link record).
