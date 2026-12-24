# Room-scale placement (OPEN: built, not verified live)

How walking in the real room moves the character: `vr/room_scale` (policy) and the room-scale phase in the reimplemented `HumanPhysics_FrameStep` (`reimpl/physics/frame_step.cpp`). Practice it follows: [vr_play_practice.md](vr_play_practice.md).

Before it, the head target and the camera's eye were the HMD offset from the character origin ([body_placement.md](body_placement.md#the-solve), [first_person_camera.md](first_person_camera.md#eyes-at-the-posed-body)), so walking in the room carried the eyes and posed body away from the capsule, through walls, and the snap turn swept the head around the recentre point (observed: a 0.85 m offset, the per-frame jump of a 45° turn, 2026-12-24).

## Placement per frame (character-body-centric)

The model is Godot's character-body-centric room scale ([Godot room-scale XR](https://docs.godotengine.org/en/stable/tutorials/xr/xr_room_scale.html)): the game's character stays authoritative, and the play-space origin is re-derived around it.

1. Body target = HMD position minus a neck offset rotated by the head, with height zeroed, so nodding or tilting doesn't move the body. Move the body there through its controller, then shift the play-space origin back by the distance the body *actually* moved, so the player stays centred over the body. In this engine that is `HumanPhysics_IntegrateProxy`, the game's `hkpCharacterProxy` integrate inside `HumanPhysics_FrameStep` ([reverse_engineering/human_physics.md](reverse_engineering/human_physics.md)): the displacement goes in as velocity over the step, and the position after the substeps is the actual motion.
2. Body yaw follows the head with a dead zone; the origin counter-rotates so the view doesn't turn.
3. If the body fell short of its target by more than about 1 cm, it's blocked: skip stick turn and locomotion that frame but keep gravity, and fade by the head–body gap (from a few cm). The camera is never pulled back.
4. Otherwise stick locomotion along the body heading. Snap and smooth turn rotate around the body, not the play-space centre, which avoids the sweep when the player stands off-centre.

Stick locomotion and body yaw stay on the engine's character commands (`ControllerPlayer_UpdateOnFoot`'s move and facing, drained into the physics actor before the physics step, [reverse_engineering/player_input.md](reverse_engineering/player_input.md)), which keeps speed tiers, turning, slopes and animation selection stock. The room-scale displacement is measured motion, not a request, so it bypasses the commands.

## The phase

Engine facts: [reverse_engineering/human_physics.md](reverse_engineering/human_physics.md#frame-step).

- **In the engine's own iteration loop.** After the pre-step, for the VR player, the owner first integrates the room-scale move alone: proxy velocity and owner `+0x3f0` = horizontal `d / t` (t = the owner's time), gravity 0, a pass cap of 2. Once its last pass is published (state 6, no time left), the owner gets back the pre-step's velocity, gravity, cap, time and a zero pass count, and the stock passes run from where it got to; the other actors are done by then and drop out. The loop's cap grows by 2 while the phase runs. If the loop runs out first, the fields are restored anyway, so the post-step hands on stock velocity.
- **Why not one combined velocity.** Stick and room-scale moves would share one solve, which can't say which part was blocked, and a wrong split moves the camera (the eye is `origin + K·(p − c)`). The phase measures the room-scale motion exactly (the phantom translation before and after it) and leaves the velocity that carries over (momentum, the state machine, the readers of vtable `+0x4c`) stock.
- **Pattern.** The engine's animation-driven mode with another target: a target position becomes velocity over the step and the proxy clips it. A refused move is requested again next frame; nothing accumulates.
- **When it runs** (`can_move`): the player stepped, its owner fresh (state 1), not in the animation-driven move (`+0x1e0`) or the forced ground state (`+0x224`). Otherwise the anchor holds and the gap fades.

## The request and the anchor

- **Request.** Body target = the HMD minus 0.10 m (player metres) along the head's horizontal forward (held while looking straight up or down), relative to the anchor; `d` = its world offset from the character origin, horizontal (`union_offset` along last frame's camera base, `full_body::base_rows`). Clamped to 6 m/s; under 1 mm it isn't run.
- **Anchor `c`.** A horizontal LOCAL point, `camera_table::set_anchor`. It is subtracted where a LOCAL head position becomes an offset from a camera base: the fill's position term and `full_body`'s absolute uses (`head_offset`, the eye target, `on_view`). Not in the sampled pose: the eye pass pairs the union position with the raw eye poses (`view_rewrite::eye_delta`), and STAGE (`hp − tracking_in_local`) is a difference. After the phase `c` += `union_offset_inverse(motion)`, so the eye stays put and the body is under it; the snap turn then pivots about the body.
- **Live while** the tracked first-person body is (`full_body::base_rows` non-null) and the player's actor is known; otherwise `c` = 0, so vehicles (the seat view), cutscenes and ragdoll see stock LOCAL. **Resets** under the head (nothing requested) when it becomes live, on a teleport (the phantom moved > 1 m between steps; the teleport flag `+0x250` is consumed inside the pre-step) and on a recentre (the HMD jumped > 0.5 m in LOCAL).
- **Wall fade.** Gap = wanted − achieved (world): fade from 5 cm, black at 30 cm (`view_fade`, owner `kRoomScale`; each owner has its own alpha, the largest is drawn). The camera is never pulled back. Skipping stick input while blocked (step 3) is not done.

## Report

Every 10 s, `room: step` and `room: motion` (stepping, passes, phantom motion against velocity; the observation increment's lines, verified 2026-12-24: full rate every frame, ≤ 3 passes, motion = velocity) and `room: follow`: tracking and held frames, resets (teleports, recentres) and releases, phases with wanted / achieved mm per phase and clamps, the gap (avg, max, blocked frames > 2 cm), the fade's max and the anchor.

## OPEN

- Live verification: walking stays put in the world (no swim), walls block and fade, the snap turn pivots about the head, stick movement and physics unchanged, resets at a vehicle exit, respawn and recentre.
- Body yaw following the head (step 2) and stick skip while blocked (step 3).

## Height and capsule

- Standing (floor origin): the real height maps onto the character's eye height (the playspace scale, [body_placement.md](body_placement.md)). Seated (eye origin): a fixed offset lifts the head to the character's standing eye height. Crouch depth is the measured drop from the standing height, plus an artificial crouch input.
- The hit bodies follow the bent pose if they're pose-driven (`BodyBones_Sample` / `BoneCtrlPhysicsActor`, unverified).
- The movement capsule following the HMD height: the engine has discrete stance capsules (standing `ProxyCapsuleHeight`, crouch `ProxyCapsuleCrouchHeight`, short ones) and a penetration-checked switch, `HumanPhysics_TrySetStance`, so standing up under an obstacle fails cleanly ([reverse_engineering/human_physics.md](reverse_engineering/human_physics.md#stances)). Either map head height onto those stances with hysteresis, or resize the capsule continuously (Havok capsule vertex edit plus a phantom re-cache, unverified). Where standing up is refused, the real head is above the allowed height, so the penetration fade covers it. Godot names separate head and body shapes as the more accurate option.
- Calibration on a "ready" confirmation (loading screen or menu), not at spawn: the headset may not be on yet, or the player away from the tracking centre. Recalibration on request.
