# Human physics (character movement)

How an on-foot character moves: a Havok character proxy driven by a movement intent, with capsule shapes per stance. Static. The names (`HumanPhysics_*`, `HumanPhysicsActor_*`) and plates are in Ghidra. Mod-side: the planned room-scale placement ([../room_scale.md](../room_scale.md)) and the VR sprint ([../vr_commands.md](../vr_commands.md)); the component and pose side is in [character_pose.md](character_pose.md).

## Controller type

- Havok **`hkpCharacterProxy`**: a phantom-based character proxy with its state machine (`hkpCharacterState{OnGround,InAir,Jumping}`, `hkpCharacterContext`) and caching/simple shape phantoms. These are the RTTI names; there's no `hkpCharacterRigidBody`.
- `HumanPhysicsActor_Init` builds the actor (`HumanPhysicsActor_vtbl`), its capsules and its proxy (`hkpCharacterProxy_Ctor`).
- Tuning comes from the `_HumanPhysics` component (0x84 bytes = 33 floats, defaults in `HumanPhysics_RegisterFields`):
  - `ProxyCapsuleRadius` / `ProxyCapsuleHeight` / `ProxyCapsuleCrouchHeight` (0.4 / 1.8 / 1.35);
  - walk/jog/run/sprint speeds, `CrouchWalkSpeed`, `MaxRotationSpeed`, `Gravity`, `ImpassableSlopeAngle`, and the fall and stagger fields.
  - The real values are in the data archives.

## Frame step

`HumanPhysics_FrameStep` is called from `InGameShellState_FramePipeline` at `0x004c984c`, **before** the animation update and `CameraTable_FillLoop`. It runs per-actor callbacks:

0. `HumanPhysics_UpdateFullRateFlags` sets `+0x419` per actor from a distance test.
1. `HumanPhysics_PreStep` (once, 967 B). Some actors are throttled to half rate (`+0x1cc`/`+0x1d0`), unless the byte at `+0x419` is set; a catch-up tick integrates the accumulated dt. See [Velocity](#velocity) below.
2. Up to 5 passes of Havok's remaining-time iteration, not a time split: each pass, per stepped actor (`+0x7fc`), `HumanPhysics_PrepareInitialCast` "StInitialCast" → `HumanPhysics_BatchPass` (hands the job items of the owners in state 5 or with time left to the VM job `thunk 0x00429a50`; finished owners are left out) → `HumanPhysics_IntegrateProxy` (the game's own `hkpCharacterProxy::integrate`: manifold, contact planes, simplex solve) → `HumanPhysics_PrepareCastMove` "StCastMove" → the batch pass again → `HumanPhysics_ApplyCastResult` (linear-cast clip; owner `+0x3fc` = position + displacement, remaining time −= consumed, count++). `HumanPhysics_PublishPass` ends the loop once no owner has time left; between passes `HumanPhysics_PublishActor` writes owner `+0x3fc` into the phantom translation, and on the final pass the full transform with the heading (`+0x7f0`) and the world-bounds clamp (`HumanPhysics_ClampToWorldBounds`); both set state 6. Each pass, and each functor run (`HumanPhysics_ForEachActor`), holds the hkpWorld's critical-operations lock (`[0x0117404c]+0x23c`, count `+0x84`).
   - Every pass's solve reads the velocity from proxy `+0x10` and writes the solved one to owner `+0x3f0`; only the post-step copies it back.
   - The four callbacks (`0x004247xx`, plaintext) have 1-byte bodies in Ghidra; read them by host disassembly. The integrate callback passes `EAX = actor+0x2b0` (the proxy) at `0x00424789`.
3. A post-step (`HumanPhysics_PostStep`, 408 B) → `HumanPhysics_EndProxyStep`: proxy velocity = the owner's solved velocity, contact timers, frees the owner; then the push/slope vector `+0x18c…+0x194`.

### Objects

- **Physics actor** (`HumanPhysicsActor_vtbl` `0x00ba8d90`, what the callbacks receive): intent fields, `+0x10` handle, `+0x2b0` proxy, `+0x2b4` phantom, `+0x2d8` the `hkpCharacterContext` (RTTI vtable `0x00b5af58`; `hkpCharacterContext_Update/GetState/SetState`), `+0x7f0` heading, `+0x7fc` stepped this frame. Vtable `+0x4c` = `HumanPhysicsActor_GetLinearVelocity`, `+0x90` = `HumanPhysicsActor_SetLinearVelocity` (sets `+0x250`), `+0x134` = `HumanPhysicsActor_GetPhantomTransform`.
- **Proxy** (game layout): velocity `+0x10`, the last pass's **displacement** `+0x20` (not the position), phantom `+0x30`, radius terms `+0x58`/`+0x5c`, default iteration cap `+0xac`.
- **Position** = the phantom's translation, `[actor+0x2b4]+0xd0` (transform at `+0xa0`), published raw (feet vs capsule centre depends on the shape, unchecked).
- **Owner** (`proxy+0xe0`, 0x420 B, one frame): built by `HumanPhysics_BeginProxyStep` at the end of the pre-step: remaining time `+0x3e0`, consumed `+0x3e4`, velocity `+0x3f0`, position `+0x3fc`, gravity `+0x408`, state `+0x40c` (1 set-up … 5 clipped), cap/count `+0x410`/`+0x411`, bit 4 of `+0x412` = moved ≤ 1 mm.

### Velocity

- `HumanPhysics_ComputeMoveAndTurn` writes no velocity: it cleans the facing and writes the world move direction `+0x228…+0x230`. The speed scalar comes from `HumanPhysics_SelectSpeedTier` (tier) → `HumanPhysics_UpdateSprintLatch` (sprint latch) → `HumanPhysics_UpdateLocomotionPhase` → `FUN_0042b4e0`.
- `HumanPhysics_BuildCharacterInput` builds an `hkpCharacterInput` (input from `+0x228` × speed, jump `+0x15c`, position, **last frame's velocity** proxy `+0x10`, gravity `+0x254`), and `HumanPhysics_UpdateCharacterState` runs the ground probe and Havok's `hkpCharacterContext::update`, which outputs the 3D velocity; the state maps to `+0x170` (0 on ground, 1–3 in air/falling).
- Branches: `+0x250` keeps the current velocity one frame (set by teleport); `+0x1e0` = the animation-driven mode (below); `+0x224` → `HumanPhysics_ForceGroundState`.
- `HumanPhysics_ScaleHorizontalVelocity` scales x/z by the slope/push vector; the **only** velocity write is `hkpCharacterProxy_SetLinearVelocity` at `0x004290cf`.
- Velocity carries over: the post-step's solved velocity is next frame's state-machine input, so anything added to it is momentum.

### Animation-driven mode

`HumanPhysics_BeginAnimDrivenMove` (from the animation action starter `FUN_0068a860`) sets `+0x1e0` and captures an anchor transform `+0x1e4`; `HumanPhysics_SetAnimRootOffset` (from `AnimPoseController_OnPose`) writes the extracted root offset `+0x204…+0x220`. While set, the pre-step skips the stick path and the state machine: `HumanPhysics_ComputeAnimDrivenVelocity` sets `velocity = (anchor∘offset − position) / dt` (≤ 30 m/s), and the proxy integrates it with collision. The engine's own "move to a target through the proxy".

Reimplemented (`reimpl/physics/frame_step.cpp`, [../reimpl.md](../reimpl.md)). All of this is plaintext except the batch job `0x00429a50` (VM; called, never hooked). `HumanPhysics_UpdateCharacterState` has a stolen-instruction gate at `0x0042af0b` and the time test `0x0042cb90` is a VM thunk; both resolve to plain code ([securom_vm.md](securom_vm.md)).

## Movement intent

Controllers post character commands, which `HumanPhysics_ApplyCommand` turns into intent fields on the physics actor ([player_input.md](player_input.md)):
- desired move vector `+0x140…+0x148`;
- desired facing `+0x160…+0x168` (XZ).
- The command switch: index = id − 2, table `0x00427214`. Id 2 the facing, 3 the stance, 4 sets `+0x15c` = 1 (role not read), 5 sets `+0x15d` = 1 (the sprint flag, below), 6 sets `+0x235` = 1 (role not read). Ids outside 2..8 fall through untouched.
- `HumanPhysics_ApplyCommand` (stdcall `(actor, command)`, `ret 8`) has one call site, `PhysicsActor_DispatchMessages` `0x00404a16`, for kind-1 actors (humans); the actor's `+0x10` is the human's handle.

`HumanPhysics_ComputeMoveAndTurn` turns toward the facing and moves along the move vector. When either vector is about zero it falls back to the current forward.

## Sprint

- `HumanPhysics_PreStep` passes the sprint flag `+0x15d` into the speed computation (`HumanPhysics_SelectSpeedTier`) each frame, then `HumanPhysics_UpdateSprintLatch` clears it unless all hold: the actor is moving (desired move above 0.5, or a velocity), a timer condition (`+0x1c4`/`+0x1c8`, more than 1 s), and the human's stance bits (`+0x3c` & 3) are 0 (weapon lowered).
- So one command 5 latches the sprint until the human stops or raises its weapon. The engine has no command that ends it; the mod adds one ([../reimpl.md](../reimpl.md)).
- The player's sprint is the on-foot controller's L3 ([player_input.md](player_input.md#sprint)).

## Stances

- The actor keeps 7 shape slots (`+0x2b8`): standing, crouch, two short ones, two from a constant, and one unknown. `+0x414` is the current stance index.
- `HumanPhysics_TrySetStance(index, checkPenetration)` swaps the phantom's shape. With the check on, it reverts and returns false when the new shape would overlap geometry: "can't stand up here".

## OPEN

- Where the stick magnitude is scaled into speed tiers (the controller or `HumanPhysics_ComputeMoveAndTurn`). The player-side writer is resolved ([player_input.md](player_input.md)).
- What the stance indices 2–6 are (prone? swim? carry?); who calls the stance switch for the player; whether the player can crouch in stock gameplay (`CrouchWalkSpeed` suggests so, maybe in cover).
- Whether a capsule's vertices can be changed in place for a continuous height (Havok `hkpCapsuleShape::setVertex` plus a phantom re-cache), compared with the discrete stance shapes.
- Where the phantom transform is copied into the pose store (`SceneObject_SetPose` `0x00665820` is the writer API; the human-physics caller is not found).
- How hits are tested: the capsule or pose-driven bodies ([character_pose.md](character_pose.md)).
