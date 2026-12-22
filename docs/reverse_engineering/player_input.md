# Player input → movement intent

How controller input becomes character movement, and where the aim ray comes from. Mapped statically 2026-11-10. The names and plates are in Ghidra. Physics side: [human_physics.md](human_physics.md). Camera and player modes: [camera_classes.md](camera_classes.md). Mod-side use: [../first_person.md](../first_person.md), [../weapons.md](../weapons.md).

## Frame order (`InGameShellState_FramePipeline`)

| call site | step |
|---|---|
| `0x004c9811` | `Player_FrameUpdate`: input handlers, the aim ray, the mode's controller (posts commands) |
| `0x004c982b` | `PhysicsActor_DispatchMessages`: drains the command queue into the actors' movement intent |
| `0x004c984c` | `HumanPhysics_FrameStep`: turn and move (proxy integrate) |
| `0x004c990c` | `AnimSystem_FrameUpdate` |
| `0x004c993a` | `CameraTable_FillLoop`: camera updates and the table fill |

The controller and the aim ray read the camera before it updates this frame, so they see the previous frame's camera.

## Move path (all plaintext)

1. `ControllerPlayer_UpdateOnFoot`: the on-foot mode's helper, using the `ControllerPlayer` component.
   - Reads the move stick (axis pairs `9/10`, `0xb/0xc`) and rotates it into the world by the camera heading.
   - Posts **character commands** with `CharCmdQueue_Post`: `{target handle, id, vec3}`, where id 1 = move vector, 2 = facing, 3 = **set stance** (record `+0x14` & 3 → human-state component `0x017be9c8 +0x3c` bits 0–1; 2 = weapon raised, [weapon_fire.md](weapon_fire.md#aim-and-animation-coupling)).
2. `g_CharCmdQueue` is a multi-consumer queue (1024 × 0x18). Each consumer pops its channel with `CharCmdQueue_Pop`.
3. `PhysicsActor_DispatchMessages` hands human targets to `HumanPhysics_ApplyCommand`, which writes the intent fields that `HumanPhysics_ComputeMoveAndTurn` consumes.

AI presumably posts the same commands. That's unverified, but it's why the queue is keyed by target handle.

## Look path

The look stick (`0xf/0x10`, `0xe/0xd`) goes through the **VM-virtualized** thunk `0x004bdd50` → `0x02533190`. It ends up in the human camera's own input fields (`+0x610`/`+0x614`), which `CamHuman_ComputeLookDeltas` turns into yaw/pitch deltas ([camera_classes.md](camera_classes.md#camhuman-on-foot)). The delivery in between is unconfirmed. The dispatcher's second message type (`FUN_004067b0` → `0x00426e70` → `0x02562430`) is VM-virtualized too.

## Aim ray

`Player_UpdateAimRay` casts from a camera-table slot through the reticle, using the fov tan table and a reticle offset:
- origin at player `+0x130`;
- direction at `+0x13c…+0x144`, aim point 200 m out;
- the input is `[0x011751b0] + slot*0x620`, laid out like `g_CameraTable`.

`Player_CollectAimTargets` gathers objects in front of that ray.

**The aim reads `g_CameraTable`.** `[g_pCameraManager]` is set to `g_CameraManager` (`0x014A2EC0`) in `GameState3_Update`, and `+0x20` is the table. So the stock aim already follows the HMD-injected camera, from the previous frame's fill ([../camera.md](../camera.md)).

## Fire site

The chain from the trigger to the projectile is in [weapon_fire.md](weapon_fire.md). The aim point (`+0x124`) is last frame's async raycast hit along this ray (or the 200 m point). The controller hands it to the weapon (`Weapon_SetAimPoint`) while the stance is raised, and `Weapon_UpdateFire` aims from the muzzle at it. No aim assist touches the ray, the aim point or the shot; aim assist is target selection (`+0x11c`, sticky `+0x15c`) plus the camera modifier.

- Other readers of the aim point: `VehicleSeat_UpdateWeapon` (seat weapons), `FUN_0056a9d0` (AI), and `CamHuman`'s pivot logic `FUN_0071c7b0`.

## Weapon model (schemas; values in the data archives)

- `WeaponProjectileBase`:
  - `FireType` (projectile type), `RateOfFire`, `iBulletsPerShot`;
  - **`FireFromReticle`**: per weapon, whether shots go along the reticle ray or from the muzzle;
  - **`MaxAimAngle`** / `MaxAimAngleAi`: the cone around the muzzle's forward axis that gates and clamps the shot ([weapon_fire.md](weapon_fire.md)).
- `WeaponScatter`: `ScatterMin/Max` and **`ScatterAimModeMin/Max`** (spread while aiming), `ScatterPerShot`, `CenterBias`, `LowSkillScatter`.
- `ProjectilePhysics`: `Damage` with dropoff, `GravityScale` (ballistic rounds).
- Muzzle and shell-eject hardpoints (`MuzzleFlashHardpoint`); the shot origin is the weapon component's muzzle hardpoint ([weapon_attachment.md](weapon_attachment.md)).
- Human camera modifier (matched by content): horizontal/vertical **aim assist** (close/far), yaw/pitch speeds, **crouch yaw/pitch speed and `CrouchFov`**, `CameraShakeScale`, `AimDisruptScale`. The crouch fields point to a stock player crouch.

## OPEN

- What `HumanPhysics_ApplyCommand` does per command id, and the ids beyond 1–3.
- How the look stick gets from the VM thunk into the camera's `+0x610`/`+0x614` (the camera event `0x574220ac`?); the census logs the fields.
