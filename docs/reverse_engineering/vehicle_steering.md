# Vehicle steering: input, physics, the wheel

From the seat controller's stick read to the road wheels' angle, and what the model has to turn. Static, 2026-12-23; per-address detail on the Ghidra plates (`VehicleSeatControllerCar_Update`, `VehicleCmdQueue_Post`, `CarPhysics_HandleDriveCommand`, `CarWheel_UpdateSteer`, `CarWheel_RegisterFields`, `CarPhysicsAction_Init`). Seats and their controllers: [player_modes.md](player_modes.md), [vehicle_occupancy.md](vehicle_occupancy.md). Mod-side use: [../vehicle_first_person.md](../vehicle_first_person.md).

## Seat controllers

`VehicleSeatController_Create` picks the variant by the seat's controller component: Car → `0x00bcdcb0`, Tank `0x00bcdc50`, Heli `0x00bcdc30`, LW `0x00bcdc70`, Boat `0x00bcdcd0`, Ladder `0x00bcdcf0`, none → Gun `0x00bcdc90`. Updates (vtable `+0x0c`): thiscall(controller; human, binding, dt, x), `ret 0x10`, each ending in `VehicleSeat_UpdateWeapon`. Bikes use the Car controller.

## Car input → commands

`VehicleSeatControllerCar_Update` posts `{vehicle (controller +0x14), hash, float, x}` records through `VehicleCmdQueue_Post` (ESI = record; a 0x200-entry queue):

| hash | value |
|---|---|
| `0x3483dbf1` steer | left stick x (left − right: **+ = left**), the circular gate squared (× (1 + (√2−1)·r)), clamped to ±1, ± two digital override bytes; no smoothing, no dead zone (the pad layer has it) |
| `0x7d3b632c` throttle | max(axis 6, an override byte); 0.1 cap while the controller's `+0x30` |
| `0x0490757f` brake | max(axis 7, an override byte) |
| `0x37086e0a` handbrake | LT held (or an override byte) → 1/0 |

The boat's update posts the same throttle/brake/handbrake, the steer raw (no gate shaping), on a second queue. The rider's steer animation (`Rider_PostSteerAnim`, five discrete poses for cars) follows the posted input, not the applied angle.

## Physics

- `CarPhysics_HandleDriveCommand` writes the action's drive block: `+0x28` steer = clamp(−v) (+ = right here), optionally through a response curve (component byte `+0x40`).
- Each physics step `CarWheel_UpdateSteer` (ESI = wheel, EDI = action, stack (dt, rigid body, steer in), `ret 0xc`) eases the first steerable wheel toward maxAngle · (1 − k·speed) · steer (a rate limit, or `Math_DampToward` with the inertias; extra damping with no input or a sign flip); the other steerable wheels copy it. Read back: wheel `+0x90` applied angle (rad), `+0xc` normalized (+ = right), `+0x84` the visual angle (eased).
- So a steer input reaches the road wheels smoothed and reduced with speed.

## The wheel the player holds

- **Cars: no steering-wheel node.** The wheel is static body-mesh geometry (W8: triangles inside the LOD0 body's interior draw range, sharing its material with the dashboard: [model_hier.md](model_hier.md#rules-for-the-toolset)); nothing turns it, and no hand IK reaches it (the driver's five steer poses are animation). `SteerMaxVisualAngle` (0.5–0.9 rad) is the road wheels' (`_CarWheel` VisYawBone = the hubs) or a bike's handlebar visual yaw.
- **Bikes: a handlebar node** (Sportbike `C60AD5A4`, the front VisYawBone: the game turns it with the steer) with two grip nodes on it (`E68BCD4D` on +X (left), `A99F98B3`), readable with `Object_GetHardpointWorldMatrix`. The same grip hashes are the Hand Fixup node's targets (`HandFixup_Setup`); whether riders use it is OPEN.
- Boats: rudders (`VisRudderBone`); helms/tillers not inspected.

## OPEN

- Who dispatches the command queue to the physics handler, and when in the frame (the input may be a frame old).
- The frame consumer of the visual steer angle (who writes the VisYaw bone).
- The pad's digital override bytes (`+0x58..+0x64`): no writer found.
- Boat physics' steer consumer; bike Hand Fixup use.
