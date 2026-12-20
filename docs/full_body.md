# Full-body pose (OPEN — first slice built, not yet run live)

Viability on our hardware is established (2026-12-20); no separate quality measurement is planned.

In first person the player character's animation is replaced: its body pose comes from the HMD and the motion controllers ([input_injection.md](input_injection.md)), not from the game's animation. The game's animations can't be reconciled with tracked hands. First person is for HMD mode first. Without an HMD, it tries to emulate the head and hand inputs EgoPoser needs (see No-HMD emulation below); if that doesn't work, first person is HMD-only. Placement, calibration and the camera: [first_person.md](first_person.md).

## Pose source: EgoPoser

EgoPoser (Jiang et al., ETH Zürich, ECCV 2024) estimates a full body (SMPL pose and shape) from the head pose and intermittently tracked hands.

- **Licence.** The weights and the body model permit use "for the sole purpose of performing non-commercial scientific research, non-commercial education, or non-commercial artistic projects". A non-commercial, openly published mod arguably qualifies.
- **Decoupling from SMPL/MANO (possible, not planned).** EgoPoser could be retrained on Meta's Momentum Human Rig with permissively licensed mocap, such as the CMU Graphics Lab Motion Capture Database, which would drop the SMPL/MANO licences. That isn't needed, because the licence above allows our use.

## Pipeline (planned)

HMD and controller poses (60 Hz samples exist: [xr_session.md](xr_session.md#tracking)) → EgoPoser ([egoposer.md](egoposer.md), served by the poser server: [poser_server.md](poser_server.md); done) → retarget SMPL onto the game skeleton (built) → gait layer → IK (arms built) → our bone controller writes the final pose ([character_pose.md](reverse_engineering/character_pose.md#bone-controllers); built). The camera is the head's eyes (built), which is the HMD by construction. The head is hidden on the eye passes ([first_person.md](first_person.md#open)).

- **Input in play space, never world space.** The model infers the body from head motion learned from real movement. Stick locomotion and snap turns move the head without steps, so they stay out of its input: it sees only room-scale motion.
- **Gait layer.** Stick locomotion gets procedural legs, timed by the game's movement speed, blended into the model's legs.
- **Seated.** Before inference the head is lifted to the calibrated standing height (the seated eye-origin offset). The model then sees a standing player who isn't walking, rather than a sitting one. A real crouch still comes through as a drop from that height.
- **IK on top.** EgoPoser's output is plausible, not exact. An IK pass pins the head and hands to the trackers, and the model supplies the rest (spine, elbows, legs). "Incorrect arms are worse than no arms."
- **Game-state overrides.** Jumping, falling, vehicle seats, ragdoll and death are states the player's body can't express.

## Retargeting (built)

`vr/body_retarget.cpp` (plain math), driven by `vr/full_body.cpp`, written by our bone controller (`hooks/body_controller.cpp`, priority 20, [skeleton.md](reverse_engineering/skeleton.md#the-player-skeleton-live-dump-2026-12-20)). Map: skeleton.md's 22-joint table.

- **Frames.** SMPL's canonical joint axes and the game's model axes are the same (+X the character's left, +Y up, +Z forward). STAGE reaches model space through a yaw P (placement, below).
- **By global rotation.** A mapped bone gets `G = P · R_j · A`, R_j the joint's served global rotation (STAGE). The rest alignment `A = D · G_ref` is computed once per skeleton: G_ref is the bone's reference-pose model rotation, D turns the game's rest segment (bone → its mapped child) onto SMPL's T-pose segment. D keeps model +Z (else +Y, for segments along Z) on the same side, the twist reference, so arms and spine don't pick up twist. The wrist's segment is hand → middle-finger base against SMPL's elbow → wrist line. Live-dump alignment angles: arms 53–65° (the game's arms hang about 60°), spine 2–22°, legs 4–20°.
- **Overrides.** The head takes the HMD's rotation (`q_view · Ry(π)` into the SMPL head frame); a wrist takes its grip's (`R_grip · C`, the poser's `kGripToWrist`, OPEN calibration) when the newest sample has the grip.
- **Unmapped bones** keep their reference-local rotation (Bone_Hips, the helpers, twist bones, fingers, face). **Bone lengths** are the game's: every local translation is the reference one, except the Root's.
- **Locals** written: `q = G_parent⁻¹ · G`, scale 1, the Root's subtree model-dirty, `modelInSync = 0`.
- **Arms:** after FK, an analytic two-bone IK per arm (bicep → forearm → hand) puts the hand on the grip target; the pole is the FK elbow, which follows EgoPoser's; the hand keeps its target rotation; the twist bone and fingers follow.
- **Grip dropouts:** the server relaxes a lost hand toward a hanging pose and publishes a per-hand weight ([poser_server.md](poser_server.md#feature-builder-srcposerfeaturescpp)); the wrist rotation and the arm IK blend by it, toward the last valid grip, so the hand fades out of and back into its pin instead of freezing or snapping.
- Tested offline (`mc2vr_body_retarget_test` with the live skeleton dump and `rest_joints.bin`): a T-pose body puts every mapped segment along SMPL's (0.03°); a body hanging like the game's reference gives back the reference locals (0.0000°); with the head and grips tracked, FK of the written locals puts the eyes at the HMD height (3e-7 m) and reachable hands on target (4e-7 m); the IK keeps both lengths and the bend side.

## Placement (slice — temporary)

- **Facing.** P makes the body agree with the view: `W · P = K · Q`, with W the character's model → world rotation, K the camera base's LOCAL → world rotation (the frame the render-side HMD offset rides on, [camera.md](camera.md)) and Q STAGE → LOCAL (`tracking_in_local`). So your body and hands are where the real ones are, as seen from the eyes, and the look input turns the view as before; the character's own facing doesn't enter. K is last frame's (the camera runs after the animation), so a mouse turn moves the body a frame late.
- **Horizontal: the body follows the head.** The camera is the HMD (relative to the character origin as the first-person camera has always had it: the origin corresponds to the LOCAL recentre point). The Root is moved so the posed eyes land exactly on that point, so a predicted torso lean moves the pelvis, never the view. Before this (2026-12-20 live) the Root sat on its reference spot and only the eye height was pinned: the eyes floated 7–10 cm horizontally with the predicted body and the camera followed them, a "something grabbed my head" pull when the hands moved forward. The 10 s line's `body offset` is the Root's horizontal distance from its reference spot (the body under a head that moved in the room; room-scale placement will move the character instead).
- **Height:** the Root at the height that puts the eye midpoint (bones 39/40) at the HMD's height above the STAGE floor (floor = model y 0). With the game's bone lengths, a player whose eyes are lower than the character's (1.73 m) gets the feet pushed into the ground (no leg IK).
- **Hands:** targets relative to the posed eye, `eye + P · (wrist − head)` in STAGE, both from the same tracking sample, so the hands sit where the controllers are relative to the HMD.
- The camera at the posed eyes: [first_person.md](first_person.md#camera-at-the-posed-eyes).
- **Required, no fallback.** With first person (or the preview) on, the HMD in use and the on-foot camera following the character, every frame is posed. A frame that can't be (no body served, a body trailing the samples by over 0.5 s, no HMD pose, a skeleton that isn't the mapped one, an attach refused) is an error: `body: ERROR` / `body: FATAL` lines, and the counts in the 10 s line. Not on foot (vehicle, ragdoll, script cameras) is the stock game: the controller idles.
- **Preview:** `body_preview=orbit` keeps the stock orbit camera while the body is posed, K being the orbit camera's (you see the body from behind as you look around). Default off.
- **Logs:** `body: pose writer attached to character …` (each attach), `body: camera target changed … — detaching`, `body: no OnPose … — re-attaching`, `body: controller on character … deleted by the engine`, `body: rig ready for skeleton …` (alignment angles), and every 10 s `body: window attached=… | posed=… camera=… | skipped: … | body offset … | hand-grip err after IK L … R … | last eye y … hmd y … facing …`. The body offset is the Root's horizontal distance from its reference spot; the hand error is what the IK couldn't reach.

## No-HMD emulation (OPEN — to try)

Without an HMD there are no trackers, so the same pipeline is fed synthesized ones: a head trajectory from the character's position, eye height and view direction (look input), and hand poses from the held weapon or a rest pose. Start with the simplest emulation. If EgoPoser's output from it isn't usable, cut no-HMD first person rather than build a second animation path.

## OPEN

- **Where inference runs (decided, built).** CPU only, in the 64-bit poser server over shared memory, for SIMD; not the GPU (it would compete with the VR rendering). Our own fp32 forward pass, 3.5 ms on one thread, at 60 Hz on the newest sample; the SMPL+H model reduced to its baked rest joints. The body can lag a frame, because the IK pass keeps the head and hands current. [poser_server.md](poser_server.md).
- **Placement beyond the slice.** Body yaw against head yaw (a dead zone, the character's facing and the gameplay heading, [first_person.md](first_person.md#open)); room-scale (walking in the room moves the character, and the drift between the play space and the character); proportions (the game's body against the player's: the head-following placement absorbs them at the pelvis, see Horizontal above).
- **Standing first.** The slice targets standing play. Seated play (the head lift before inference, the seated eye origin) comes behind a planned `play_mode=standing|seated` conf key.
- **Proportions.** The game's eye 1.73 m against the player's: legs into the ground when lower; no leg IK yet.
- **Live checks:** the alignment on the real mesh (arms, spine twist, feet), the grip → wrist rotation `C` on the game hand, the weapon's attachment.
- **Hitboxes.** Whether the hit bodies follow the pose (`BodyBones_Sample` / `BoneCtrlPhysicsActor`, unverified).
- IK: the Havok Behavior IK classes are only metadata (no code). `hkaTwoJointsIkSolver` code exists, but its arguments haven't been read; our own analytic two-bone IK is in use ([skeleton.md](reverse_engineering/skeleton.md#ik-and-physics-cheap-checks)).
