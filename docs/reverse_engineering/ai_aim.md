# AI aim at a target

Where NPCs aim at a target, and what of the target's posture they see. Static (2026-12-24). Mod side: the VR player's aim height follows the head ([../room_scale.md](../room_scale.md#height-and-capsule)).

## The aim point

- **Track.** An AI keeps a track per target. `AiTrack_SetPose` (reimplemented, `reimpl/ai/track_pose.cpp`) takes the target's pose (its feet: the pose store's translation) and, for a human target, raises it by **`g_AiTrackAimHeight`** picked by the target's current **action-state hash** (its action-graph record, `Relation_GetRecordOrDefault(g_Rel_00df8990, handle)` +4):
  - 1.6 m: any state not below. Against the player's rest pose (eyes 1.708 m, head bone 1.66 m, [skeleton.md](skeleton.md#the-player-skeleton-live-dump-2026-12-20)) that is the base of the head;
  - 1.0 m: the crouch states `0xc8886020`, `0x403991e8`;
  - 0.3 m: swimming `0x614db965` (`LuaHuman_IsSwimming` tests it) and `0xfc8d859d` (the state requesting physics slot 2, [human_physics.md](human_physics.md#stances)).
  - Then a latched offset (`+0x68`, from the physics actor's cached AABB centre, once) rotated by the pose.
- **Refresh:** `AiTrack_RefreshTarget` classifies the target by physics-actor kind, `AiTrack_SamplePhysicsActor` latches the offset (once, from `PhysicsActor_GetCachedAabb`), then `AiTrack_SetPose`.
- **Aim point** (`AiAgent_UpdateAimPoint`): the track position (or extrapolated with its velocity), raised for projectile drop (`AiAim_ComputeGravityLift` → `Ballistics_SolveLaunchDirection`); handed as a copy to `AiAgent_AimWeaponAt`, which posts the facing command and calls `Weapon_SetAimPoint`.
- **Not read:** the physics capsule (`+0x414`, the stance request), the bones. There's no stance-based accuracy term.

## Line of sight

The AI's sight checks (in `AiAgent_UpdateAimPoint`) cast rays (type `0x223f6fda`) from its own eye (`AiAgent_GetEyePosition`: +1.3 m, +0.6 m when itself crouched or swimming, a posture class set from the same action-state hashes) or muzzle to the aim point, and three rays offset sideways by half the smaller AABB width (`AiAim_BuildLosRayEndpoints` builds them). So cover is judged at the aim height.

## What shots hit

A living human's **capsule** (static 2026-12-24). Bullets are async raycasts (`Projectile_IssueRaycast` from the weapon system's per-frame update, type `0x223f6fda`, the aim ray's type), read a frame later (`Projectile_PollRaycast` → `Projectile_ProcessHit`): the hit record's `+0x40` is the actor, and the hit counts as a human when its kind (vtable `+0xe0`) is 1, the human physics actor, whose one part (`HumanPhysicsActor_CreateBodies`) is the proxy phantom. So the hit volume is the current stance capsule (standing 1.80 m, crouch 1.10 m in the data, [human_physics.md](human_physics.md#stances)), placed by the physics step; no pose moves it. `DamageEvent_Init` only builds the damage record; a per-hit multiplier comes from `FUN_00631f70` (SecuROM jump).

- Actor kinds (`PhysicsActor_vtbl` `+0xe0`; every class builds its collision in vtable `+0x120`, `*_CreateBodies`): 6 `BuildingPhysicsActor` (the `_BuildingPhysics` component, a part per piece), 12 `RagdollPhysicsActor` (a part per rigid body from a Havok asset; `BodyBoneTracker`'s 12 sampled bones seed its velocities), 13 `TerrainObjectPhysicsActor`. Per-bone parts exist only on the ragdoll. Earlier notes taking kind 6 for human hit bodies were wrong. The kind getters are shared `mov eax, N; ret` stubs (one is misnamed `LuaLTILibName_LTIVideoGetViewDistance`).
- Open: with weapon flag `0x1000` a kind-1 hit runs `FUN_00525930` on the hit direction, into SecuROM-mutated code (`0x00533d0f`): possibly a hit-zone (headshot) test, possibly against bones; when true, the multiplier comes from `thunk_0256b940` instead and the damage is scaled by the weapon config's `+0x1c`.
