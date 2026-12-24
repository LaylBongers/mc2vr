# Player input → movement intent

How controller input becomes character movement, and where the aim ray comes from. Static. The names and plates are in Ghidra. Physics side: [human_physics.md](human_physics.md). Camera and player modes: [camera_classes.md](camera_classes.md). Mod-side use: [../first_person.md](../first_person.md), [../weapons.md](../weapons.md).

## Frame order (`InGameShellState_FramePipeline`)

| call site | step |
|---|---|
| `0x004c9811` | `Player_FrameUpdate`: input handlers, the aim ray, the mode's controller (posts commands) |
| `0x004c982b` | `PhysicsActor_DispatchMessages`: drains the command queue into the actors' movement intent |
| `0x004c984c` | `HumanPhysics_FrameStep`: turn and move (proxy integrate) |
| `0x004c990c` | `AnimSystem_FrameUpdate` |
| `0x004c993a` | `CameraTable_FillLoop`: camera updates and the table fill |

The controller and the aim ray read the camera before it updates this frame, so they see the previous frame's camera (and the VR aim ray the previous frame's muzzle).

## Move path (all plaintext)

1. `ControllerPlayer_UpdateOnFoot`: the on-foot mode's helper, using the `ControllerPlayer` component.
   - Reads the move stick (axis pairs `9/10`, `0xb/0xc`; [pad_input.md](pad_input.md#stick-half-axes)) at `0x0069c71f`/`0x0069c732`, and at `0x0069c5fb`/`0x0069c621` in the branch for state `0x5e2cd838`, and rotates it into the world by the heading of a camera entry (`cam + [cam]·0x70`, the camera-table slot layout the aim ray reads), so the move is relative to the rendered camera.
   - Posts **character commands** with `CharCmdQueue_Post`: `{target handle, id, vec3}`, where id 1 = move vector, 2 = facing, 3 = **set stance** (record `+0x14` & 3 → human-state component `0x017be9c8 +0x3c` bits 0–1; 2 = weapon raised, [weapon_fire.md](weapon_fire.md#aim-and-animation-coupling)).
2. `g_CharCmdQueue` is a multi-consumer queue (1024 × 0x18). Each entry carries a bit per consumer; each consumer pops its own with `CharCmdQueue_Pop`, whatever the command id.
3. `PhysicsActor_DispatchMessages` hands human targets to `HumanPhysics_ApplyCommand`, which writes the intent fields that `HumanPhysics_ComputeMoveAndTurn` consumes.

AI presumably posts the same commands. That's unverified, but it's why the queue is keyed by target handle.

## Sprint

- L3 (id 0x13) pressed (`Input_WasPressed`, `0x0069d343`) or held (`thunk_Input_IsDown`, `0x0069d353`), in the state whose hash (`+8`) is `0xb4da003b`, with RT, LB and LT neither held nor pressed: command 5 (the sprint flag, [human_physics.md](human_physics.md#sprint)) and command 3 with stance 0 (weapon lowered).
- A press latches the sprint until the human stops or raises its weapon; held, the block re-posts it every frame, so a sprint cut by shooting resumes afterwards.
- Full stick deflection alone runs slower than a sprint. Keyboard Shift is presumably the same id in the keyboard's bindings.
- The only other speed input is id 0x19 (`thunk_Input_IsDown` at `0x0069c744`): held, the stick's forward axis × 0.4 (a walk key, unbound on the XInput presets).

## Look path

The look stick (`0xf/0x10`, `0xe/0xd`) goes through the **VM-virtualized** thunk `0x004bdd50` → `0x02533190`. It ends up in the human camera's own input fields (`+0x610`/`+0x614`), which `CamHuman_ComputeLookDeltas` turns into yaw/pitch deltas ([camera_classes.md](camera_classes.md#camhuman-on-foot)). The delivery in between is unconfirmed. The dispatcher's second message type (`FUN_004067b0` → `0x00426e70` → `0x02562430`) is VM-virtualized too.

## Aim ray

`Player_UpdateAimRay` (`stdcall(player, out = player +0x124, dt)`, `ret 0xc`, one call site `0x006a09f6` after the controller; reimplemented, [../reimpl.md](../reimpl.md)), in order:
1. **Last frame's raycast** (query `+0x174`): the aim point `*out` = its hit, else the point it reached; the hit object is the first target candidate; `+0x120` = from a kind-6 hit with a part (`PhysicsActor_FindPart`): kind 6 is building physics (vtable `0x00ba9368`, the `_BuildingPhysics` component), so a building part, not a human's (static 2026-12-24, [ai_aim.md](ai_aim.md#what-shots-hit)).
2. **The ray** from the player's camera-table slot (`[0x011751b0] + 0x20 + slot*0x620`, laid out like `g_CameraTable`) through the reticle: the vertical offset `+0x118` at the near plane, scaled by the fov (sine table) and the zoom `+0x4f0`, or toward the aim lock `+0x1b0`'s target. Origin `+0x130`, unit direction `+0x13c…+0x144`, reticle angle `+0x154`.
3. **This frame's raycast** (`Raycast_Issue`, type `0x223f6fda`): from `Player_AimRayStart` (2–40 m out, past the character) to 200 m, ignoring the character or the vehicle it rides. Then `Player_ScanAimTarget` (amortised, **screen-space**: bounds through `World_ProjectToNdc` with the camera, depth gated along the ray) replaces the candidate if it finds one; the sticky target `+0x15c` (0.33 s, `+0x160`; none in aim mode or while `+0x24`); `+0x11c` = the target.

**VR:** for the VR player with a VR slot gun in hand, step 2's origin and direction are the active gun's muzzle and barrel; steps 1 and 3 run as stock on that ray ([../weapons.md](../weapons.md#aim-ray)). The scan stays screen-space, so `+0x11c`/`+0x15c` keep following the view (only the depth gate and the no-scan fallback, the barrel's hit, come from the ray).

**Readers of the outputs** (static sweep, base = the player record):

| Reader | Fields | Use | With the barrel ray |
|---|---|---|---|
| controller → `Weapon_SetAimPoint` ([weapon_fire.md](weapon_fire.md)) | `+0x124` | the weapon's aim point (stock guns; VR guns aim along the barrel) | follows the barrel |
| `Projectile_InitFromSpawn` | `+0x124`, `+0x130` | owned shots re-aimed at the muzzle → aim point distance | the barrel's range |
| `ControllerPlayer_UpdateOnFoot` | `+0x13c` (flattened) | facing command (id 2) while the stance is raised | the character faces the barrel's heading while firing; the posed body is unaffected (the facing, [../body_placement.md](../body_placement.md)) |
| `FUN_0069ee90` (in the controller) | `+0x124`, `+0x11c` | event `0xb210730e` from the head toward the aim point, effect unknown | follows the barrel |
| `Player_CollectAimTargets` | `+0x13c` | up to 16 objects in front of the ray → player `+0x4ac/+0x4b0` (readers not traced) | in front of the barrel |
| `PlayerModeOnFoot_GetContextAction`, `FUN_004b30b0` (prompt text) | `+0x15c` | the grapple / hijack candidate (context action 1) | screen scan's target, else the barrel's hit; pickups and vehicles are proximity |
| `CamHuman_FindLockTarget` | `+0x11c`, `+0x124` | camera lock target; pitch to the aim point keeps the lock | lock from the view's scan; the first-person view skips the camera's own turns |
| `VehicleSeat_UpdateWeapon` | `+0x124` | the seat gun's aim point | riding: camera ray (the VR ray needs on foot) |
| PDA mode `PlayerModePda_Update` / `FUN_006a9120` | `+0x11c`, `+0x124` | satellite target name; support-strike position to Lua | the designator isn't a VR slot gun: camera ray |
| Binoculars `FUN_006aa090` | `+0x11c` | HUD focus name / faction | view's scan |
| `LuaPlayer_GetTargetUnderReticle` | `+0x124`, `+0x11c` | aim point and target to mission scripts | aim point follows the barrel |
| `PlayerModeDebug_Update` (a debug mode) | `+0x124` | teleport to the aim point | — |

No reader of `+0x120` outside the function was found; the HUD reticle reads none of these ([../hud.md](../hud.md#reticle)).

**The aim reads `g_CameraTable`.** `[g_pCameraManager]` is set to `g_CameraManager` (`0x014A2EC0`) in `GameState3_Update`, and `+0x20` is the table. So the stock aim already follows the HMD-injected camera, from the previous frame's fill ([../camera.md](../camera.md)).

## Fire site

The chain from the trigger to the projectile is in [weapon_fire.md](weapon_fire.md). The aim point (`+0x124`) is last frame's async raycast hit along this ray (or the 200 m point). The controller hands it to the weapon (`Weapon_SetAimPoint`) while the stance is raised, and `Weapon_UpdateFire` aims from the muzzle at it. No aim assist touches the ray, the aim point or the shot; aim assist is target selection (`+0x11c`, sticky `+0x15c`) plus the camera's look assist on that target (friction, acceleration damping, yaw pull: [camera_classes.md](camera_classes.md#camhuman-on-foot)), which VR first person turns off. The aim lock `+0x1b0` (step 2) bends only the head ray, never the barrel ray.

- Other readers of the aim point: `VehicleSeat_UpdateWeapon` (seat weapons), `AiAgent_AimWeaponAt` (AI), and `CamHuman`'s lock-target choice `CamHuman_FindLockTarget`.

## Weapon model (schemas; values in the data archives)

- `WeaponProjectileBase`:
  - `FireType` (projectile type), `RateOfFire`, `iBulletsPerShot`;
  - **`FireFromReticle`**: per weapon, whether shots go along the reticle ray or from the muzzle;
  - **`MaxAimAngle`** / `MaxAimAngleAi`: the cone around the muzzle's forward axis that gates and clamps the shot ([weapon_fire.md](weapon_fire.md)).
- `WeaponScatter`: `ScatterMin/Max` and **`ScatterAimModeMin/Max`** (spread while aiming), `ScatterPerShot`, `CenterBias`, `LowSkillScatter`.
- `ProjectilePhysics`: `Damage` with dropoff, `GravityScale` (ballistic rounds).
- Muzzle and shell-eject hardpoints (`MuzzleFlashHardpoint`); the shot origin is the weapon component's muzzle hardpoint ([weapon_attachment.md](weapon_attachment.md)).
- Human camera modifier (matched by content): horizontal/vertical **aim assist** (close/far; the horizontal pair is the look assist's yaw pull, [camera_classes.md](camera_classes.md#camhuman-on-foot)), yaw/pitch speeds, **crouch yaw/pitch speed and `CrouchFov`**, `CameraShakeScale`, `AimDisruptScale`. The crouch fields point to a stock player crouch.

## OPEN

- What `HumanPhysics_ApplyCommand`'s commands 1, 4 and 6 do (2, 3 and 5 are read, [human_physics.md](human_physics.md#movement-intent)); ids beyond 8.
- How the look stick gets from the VM thunk into the camera's `+0x610`/`+0x614` (the camera event `0x574220ac`?); the census logs the fields.
