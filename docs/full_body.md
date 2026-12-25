# Full-body pose

In first person the player character's animation is replaced: its pose comes from the HMD and the motion controllers ([input_injection.md](input_injection.md)), not from the game's animation, which can't be reconciled with tracked hands. First person is for HMD mode. Placement, calibration and the camera: [first_person.md](first_person.md).

## Pose source: EgoPoser

EgoPoser (Jiang et al., ETH Zürich, ECCV 2024) estimates a full body (SMPL pose and shape) from the head pose and intermittently tracked hands ([egoposer.md](egoposer.md)). It runs on the CPU in the 64-bit poser server over shared memory, our own fp32 forward pass at 60 Hz on the newest sample ([poser_server.md](poser_server.md)).

- **Licence.** The weights and the body model permit use "for the sole purpose of performing non-commercial scientific research, non-commercial education, or non-commercial artistic projects"; a non-commercial, openly published mod arguably qualifies.
- **Decoupling from SMPL/MANO** is possible: EgoPoser retrained on Meta's Momentum Human Rig with permissively licensed mocap would drop those licences.

## Pipeline

HMD and controller poses ([xr_session.md](xr_session.md#tracking)) → EgoPoser → the body resampled to the frame's display time ([body_timing.md](body_timing.md)) → what the solve takes from it ([body_ego_features.md](body_ego_features.md)) → the solve: retargeting and the arms ([body_retarget.md](body_retarget.md), [body_two_hand.md](body_two_hand.md)), head, pelvis and spine ([body_placement.md](body_placement.md)), the feet ([body_feet.md](body_feet.md), [body_gait.md](body_gait.md)) → our bone controller writes the pose ([character_pose.md](reverse_engineering/character_pose.md#bone-controllers)). The camera is at the posed eyes, the HMD by construction ([first_person.md](first_person_camera.md#eyes-at-the-posed-body)).

- **Input in play space, never world space.** The model infers the body from head motion learned from real movement; stick locomotion and snap turns move the head without steps, so its input is only room-scale motion.
- **IK on top.** EgoPoser's output is plausible, not exact: the head and hands are pinned to the trackers, the feet are the stepper's, and EgoPoser supplies the degrees of freedom nothing pins.
- **Game-state overrides.** Jumping, falling, vehicle seats, ragdoll and death are states the tracked body can't express: not on foot (vehicle, ragdoll, script cameras) is the stock game, the controller idling. A rider (`Rider_GetSeat` ≠ 0: from the enter request through the get-out) isn't posed while entering, getting out (also under the on-foot camera) or in an enclosed seat; its animated pelvis feeds the seat view's eye. Seated in a first-person seat, the upper body is posed from the seat animation's pelvis ([vehicle_first_person.md](vehicle_first_person.md#seated-body)).
- **Every frame posed.** With the HMD in use and the on-foot camera following the character (also in the `body_preview=orbit` view), every frame is posed. A frame that can't be (no body served, a newest body trailing the display time by over 0.5 s, no HMD pose, no controller poses located for the display time, a skeleton whose bones don't resolve ([skeleton.md](reverse_engineering/skeleton.md#bone-resolution)), an attach refused) is an error: `body: ERROR` / `body: FATAL`, counted in the window line. `solve` without a tracked head (offline posture checks only) is the seed with the Root on its reference spot.
- **Preview:** `body_preview=orbit` keeps the stock orbit camera while the body is posed (the body seen from behind). Default off.

## Logs

- Each attach: `body: pose writer attached to character …`; `body: camera target changed … — detaching`, `body: no OnPose … — re-attaching`, `body: controller on character … deleted by the engine`.
- `body: skeleton … bones: …`: once per skeleton, the bone index of each bone the solve uses and the hierarchy-fallback bits (0 on every stock player model).
- `body: rig ready for skeleton …`: the rest alignment angles, arm and leg lengths, the rest ankle height.
- Every 10 s: `body: window attached=… | posed=… camera=… | skipped: … | eye err max … mm | foot-target err L avg … max … (unreachable n) R … cm | pelvis off EgoPoser's avg … max … cm, spine bend max … deg | hand-grip err after IK L … R … | last eye y … hmd y … facing …`. The pelvis offset is how far the solve (the character's proportions, the hip height) moved the pelvis from EgoPoser's; unreachable counts feet more than 1 mm past the leg's reach; the spine bend is the largest single joint's change from the seed; the hand error is what the arm IK couldn't reach.
- The other 10 s lines are with their topics: timing ([body_timing.md](body_timing.md)), feet ([body_feet.md](body_feet.md)), reach and posture (the hip height: [body_placement.md](body_placement.md)), arms ([body_retarget.md](body_retarget.md)), gait ([body_gait.md](body_gait.md)), swivels ([body_retarget.md](body_retarget.md)), two-hand ([body_two_hand.md](body_two_hand.md)).

## OPEN

- **No-HMD emulation.** Without an HMD the same pipeline would be fed synthesized trackers (a head trajectory from the character's position, eye height and view direction; hand poses from the held weapon or a rest pose); if EgoPoser's output from it isn't usable, first person stays HMD-only.
- **Placement beyond the slice:** room-scale (walking in the room moving the character, the drift between the play space and the character); body yaw against head yaw and the gameplay heading ([first_person.md](first_person.md#open)).
- **Ground:** the feet stand on the engine's ground under the character (bone 0's height), taken as a flat floor; terrain (slopes, steps, the height under each foot) and walls aren't read.
- **Seated play:** the head lifted to the calibrated standing height before inference (the model then sees a standing player; a real crouch still comes through as a drop), behind a planned `play_mode=standing|seated` conf key; a `player_eye_height` calibration from the HMD.
- **Not covered by the stepper:** a held wide or staggered stance, kneeling on one knee, lifting a leg.
- **Hiding the head** ([first_person.md](first_person.md#open)).
- **Hitboxes:** whether the hit bodies follow the pose (`BodyBones_Sample` / `BoneCtrlPhysicsActor`).
- **Filter refit:** the server's filter changes the live standstill jitter little; a refit on a recorded live standing window (`tools/egoposer_filter_fit.py`, [body_timing.md](body_timing.md)).
- **Live checks:** the alignment on the real mesh (spine twist, feet), the weapon's attachment, the two-handed grip ([body_two_hand.md](body_two_hand.md)).
- **Havok IK:** the Havok Behavior IK classes are only metadata (no code); `hkaTwoJointsIkSolver` code exists, its arguments unread ([skeleton.md](reverse_engineering/skeleton.md#ik-and-physics-cheap-checks)).
