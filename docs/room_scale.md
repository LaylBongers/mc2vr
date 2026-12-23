# Room-scale placement (OPEN, planned)

How walking in the real room would move the character. Not built: the character stays on its spot, the body poses around it, and the camera is at the posed eyes ([first_person_camera.md](first_person_camera.md#eyes-at-the-posed-body)). Practice it follows: [vr_play_practice.md](vr_play_practice.md).

## Placement per frame (character-body-centric)

The model is Godot's character-body-centric room scale ([Godot room-scale XR](https://docs.godotengine.org/en/stable/tutorials/xr/xr_room_scale.html)): the game's character stays authoritative, and the play-space origin is re-derived around it.

1. Body target = HMD position minus a neck offset rotated by the head, with height zeroed, so nodding or tilting doesn't move the body. Move the body there through its controller, then shift the play-space origin back by the distance the body *actually* moved, so the player stays centred over the body. In this engine that is `HumanPhysics_IntegrateProxy`, the game's `hkpCharacterProxy` integrate inside `HumanPhysics_FrameStep` ([reverse_engineering/human_physics.md](reverse_engineering/human_physics.md)): the displacement goes in as velocity over the step, and the position after the substeps is the actual motion.
2. Body yaw follows the head with a dead zone; the origin counter-rotates so the view doesn't turn.
3. If the body fell short of its target by more than about 1 cm, it's blocked: skip stick turn and locomotion that frame but keep gravity, and fade by the head–body gap (from a few cm). The camera is never pulled back.
4. Otherwise stick locomotion along the body heading. Snap and smooth turn rotate around the body, not the play-space centre, which avoids the sweep when the player stands off-centre.

Stick locomotion and body yaw stay on the engine's character commands (`ControllerPlayer_UpdateOnFoot`'s move and facing, drained into the physics actor before the physics step, [reverse_engineering/player_input.md](reverse_engineering/player_input.md)), which keeps speed tiers, turning, slopes and animation selection stock. The room-scale displacement is measured motion, not a request, so it bypasses the commands.

## Height and capsule

- Standing (floor origin): the real height maps onto the character's eye height (the playspace scale, [body_placement.md](body_placement.md)). Seated (eye origin): a fixed offset lifts the head to the character's standing eye height. Crouch depth is the measured drop from the standing height, plus an artificial crouch input.
- The hit bodies follow the bent pose if they're pose-driven (`BodyBones_Sample` / `BoneCtrlPhysicsActor`, unverified).
- The movement capsule following the HMD height: the engine has discrete stance capsules (standing `ProxyCapsuleHeight`, crouch `ProxyCapsuleCrouchHeight`, short ones) and a penetration-checked switch, `HumanPhysics_TrySetStance`, so standing up under an obstacle fails cleanly ([reverse_engineering/human_physics.md](reverse_engineering/human_physics.md#stances)). Either map head height onto those stances with hysteresis, or resize the capsule continuously (Havok capsule vertex edit plus a phantom re-cache, unverified). Where standing up is refused, the real head is above the allowed height, so the penetration fade covers it. Godot names separate head and body shapes as the more accurate option.
- Calibration on a "ready" confirmation (loading screen or menu), not at spawn: the headset may not be on yet, or the player away from the tracking centre. Recalibration on request.
