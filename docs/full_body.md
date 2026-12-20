# Full-body pose (OPEN — first slice built, not yet run live)

Viability on our hardware is established (2026-12-20); no separate quality measurement is planned.

In first person the player character's animation is replaced: its body pose comes from the HMD and the motion controllers ([input_injection.md](input_injection.md)), not from the game's animation. The game's animations can't be reconciled with tracked hands. First person is for HMD mode first. Without an HMD, it tries to emulate the head and hand inputs EgoPoser needs (see No-HMD emulation below); if that doesn't work, first person is HMD-only. Placement, calibration and the camera: [first_person.md](first_person.md).

## Pose source: EgoPoser

EgoPoser (Jiang et al., ETH Zürich, ECCV 2024) estimates a full body (SMPL pose and shape) from the head pose and intermittently tracked hands.

- **Licence.** The weights and the body model permit use "for the sole purpose of performing non-commercial scientific research, non-commercial education, or non-commercial artistic projects". A non-commercial, openly published mod arguably qualifies.
- **Decoupling from SMPL/MANO (possible, not planned).** EgoPoser could be retrained on Meta's Momentum Human Rig with permissively licensed mocap, such as the CMU Graphics Lab Motion Capture Database, which would drop the SMPL/MANO licences. That isn't needed, because the licence above allows our use.

## Pipeline (planned)

HMD and controller poses (60 Hz samples exist: [xr_session.md](xr_session.md#tracking)) → EgoPoser ([egoposer.md](egoposer.md), served by the poser server: [poser_server.md](poser_server.md); done) → retarget SMPL onto the game skeleton (built) → gait layer → IK (spine, legs and arms built) → our bone controller writes the final pose ([character_pose.md](reverse_engineering/character_pose.md#bone-controllers); built). The camera is the head's eyes (built), which is the HMD by construction. The head is hidden on the eye passes ([first_person.md](first_person.md#open)).

- **Input in play space, never world space.** The model infers the body from head motion learned from real movement. Stick locomotion and snap turns move the head without steps, so they stay out of its input: it sees only room-scale motion.
- **Gait layer.** Stick locomotion gets procedural legs, timed by the game's movement speed, blended into the model's legs.
- **Seated.** Before inference the head is lifted to the calibrated standing height (the seated eye-origin offset). The model then sees a standing player who isn't walking, rather than a sitting one. A real crouch still comes through as a drop from that height.
- **IK on top.** EgoPoser's output is plausible, not exact. An IK pass pins the head and hands to the trackers, and the model supplies the rest (spine, elbows, legs). "Incorrect arms are worse than no arms."
- **Game-state overrides.** Jumping, falling, vehicle seats, ragdoll and death are states the player's body can't express.

## Retargeting (built)

`vr/body_retarget.cpp` (plain math), driven by `vr/full_body.cpp`, written by our bone controller (`hooks/body_controller.cpp`, priority 20, [skeleton.md](reverse_engineering/skeleton.md#the-player-skeleton-live-dump-2026-12-20)). Map: skeleton.md's 22-joint table.

- **Frames.** SMPL's canonical joint axes and the game's model axes are the same (+X the character's left, +Y up, +Z forward). STAGE reaches model space through a yaw P (placement, below).
- **By global rotation.** A mapped bone gets `G = P · R_j · A`, R_j the joint's served global rotation (STAGE). The rest match `A = D · G_ref` is computed once per skeleton (G_ref: the bone's reference-pose model rotation), in one of two ways:
  - **Direction alignment** where the two rests differ in pose: the arms (shoulders, elbows, wrists: SMPL's T-pose against the character's A-pose; alignments 59–65°) and the hips and knees (4–11°). D turns the character's rest segment (bone → its mapped child) onto SMPL's, with the facing kept as the twist reference.
  - **Rest-relative** (D = identity) where both rests are the same neutral pose but the bones are defined differently: the pelvis, spine1–3, neck, collars and ankles. EgoPoser's rotation away from its rest is applied to the character's reference pose. SMPL's collar → shoulder segment is level where the character's clavicle → upper arm slopes down about 30°, and SMPL's neck leans 30° forward against the character's 8°; aligning their directions (as until 2026-12-20) shrugged the clavicles about 55° (the upper arms 11 cm below the eyes instead of 25.5) and pitched the neck forward, which live read as the shoulders too high and the eyes inside the chest with the arms raised.
  - The ankles are rest-relative since 2026-12-20. Both rests stand flat-footed, but SMPL's ankle → foot joint segment points 17–20° off the character's Foot → Toe bone, so aligning those directions pitched a flat EgoPoser foot by that much.
- **Overrides.** The head takes the HMD's rotation (`q_view · Ry(π)` into the SMPL head frame). A wrist takes its grip's when the newest sample has the grip: `R_grip · C`, and the arm target is `p_grip + R_wrist · O`. `C` and `O` are the server's ([egoposer.md](egoposer.md#grip--wrist-ours-derived-2026-12-20)), from its `RestSkeleton`.
- **Unmapped bones** keep their reference-local rotation (Bone_Hips, the helpers, twist bones, fingers, face). **Bone lengths** are the game's: every local translation is the reference one, except the Root's.
- **Locals** written: `q = G_parent⁻¹ · G`, scale 1, the Root's subtree model-dirty, `modelInSync = 0`.
- **Arms:** after the spine fit (Placement), an analytic two-bone IK per arm (bicep → forearm → hand) puts the hand on the grip target; the pole is the FK elbow, which follows EgoPoser's; the hand keeps its target rotation; the twist bone and fingers follow.
- **Grip dropouts:** the server relaxes a lost hand toward a hanging pose and publishes a per-hand weight ([poser_server.md](poser_server.md#feature-builder-srcposerfeaturescpp)); the wrist rotation and the arm IK blend by it, toward the last valid grip, so the hand fades out of and back into its pin instead of freezing or snapping.
- Tested offline (`mc2vr_body_retarget_test` with the live skeleton dump and `rest_joints.bin`): a T-pose body puts every direction-aligned segment along SMPL's (0.03°) and every rest-relative one at the character's reference (0.04°); a body hanging like the game's reference gives back the reference locals (0.0000°); the two-bone IK keeps both lengths and the bend side. Placement results: below.

## Placement (slice — temporary)

- **Facing.** P makes the body agree with the view: `W · P = K · Q`, with W the character's model → world rotation, K the camera base's LOCAL → world rotation (the frame the render-side HMD offset rides on, [camera.md](camera.md)) and Q STAGE → LOCAL (`tracking_in_local`). So your body and hands are where the real ones are, as seen from the eyes, and the look input turns the view as before; the character's own facing doesn't enter. K is last frame's (the camera runs after the animation), so a mouse turn moves the body a frame late.
- **Scale.** Tracked positions (the HMD height, the pelvis, ankles and hands relative to the head) are multiplied by the playspace scale k, the character's eye height over the player's ([first_person.md](first_person.md#open), standing height mapping).
- **The solve: constraints on a posture seed, the character's bone lengths fixed** (the structure of VR body IK such as VRIK). In priority order: the head (absolute), the feet on the ground, EgoPoser's posture (kept where the first two allow). Per frame, in `body_retarget::solve`:
  1. **Seed:** the global rotations of Retargeting above, FK with the game's bone lengths.
  2. **Head and pelvis.** The eyes are the HMD exactly (the target: the camera's HMD offset relative to the character origin, which corresponds to the LOCAL recentre point; height = HMD height × k above the ground). The eyes are the eyeball bones' midpoint (36/37, `bone_eyeball_*`; [skeleton.md](reverse_engineering/skeleton.md#the-player-skeleton-live-dump-2026-12-20)). The ground is where the engine grounds the skeleton: its origin bone (0) as the animation placed it this frame, −0.06 m below the character's origin when standing. The head bone sits at that target minus the eyes' offset from it under the HMD rotation. The Root goes along EgoPoser's head joint → pelvis direction, at the distance where the character's own Spine1 → Head chain, in its seeded posture, spans exactly to the head bone. So EgoPoser's posture places the pelvis, and the character's proportions set the distance.
  3. **Drop (out of the legs' reach).** If a foot target is farther than its leg reaches, the Root moves down that same line just far enough for the farther foot. The spine fit then takes up the longer span. The drop never goes past the Spine1 → Head chain fully straight. A swinging foot's target moves with the Root horizontally, so only its vertical gap changes; a planted foot's target stays where it is in the world.
  4. **Spine fit.** The chain (joints Spine1, Spine2, Chest, Neck) is solved so the head bone lands exactly, with the smallest change of the local rotations: the sum of squares over those four joints plus the head joint, whose local rotation changes as the neck moves under the HMD-fixed head. Linearised, this has a closed form (`ω_i = (r_i − c) × λ`, a 3×3 system), solved by damped Gauss-Newton to the target. With the pelvis's and the head's rotations both fixed, the change is a shear that bends one way low and back high, spread by lever arm. Mapped bones above the chain (collars, arms) keep their global rotations.
  5. **Legs.** Each ankle (Foot bone) target comes from the foot planting (below). The knee turns about EgoPoser's knee hinge (the knee joint's +x, SMPL's flexion axis) by the angle that gives the hip–ankle distance, on the flexed side of the straightest configuration. Then the thigh swings the ankle onto the target. The leg's reach is the hinge's straightest configuration. SMPL's slight sideways knee offset stays, so the reach is a little under thigh + shin.
  6. **Arms** (Retargeting above), relative to the eye target: `eye + P · (wrist − head)` in STAGE, both from the same tracking sample.
  7. **Locals.** The Root's translation is locked in the skeleton, so the displacement is written into its children (`Bone_Hips`, `Bone_Spine1`) ([skeleton.md](reverse_engineering/skeleton.md#writing-a-full-body-pose-static-contract)).
- **Out-of-reach policy.** The head is absolute and the drop is capped at a straight spine. A foot that is still out of reach (eyes above what the straight character can span: a jump, tiptoes past the character's height, or a body lagging the HMD) gets a straight leg pointed at its target, and the remaining gap is reported (`foot-target err`, `unreachable`). The alternative, stretching bones or moving the head, would break the fixed bone lengths or the camera.
- **Why the pelvis can drop.** The posture seed needn't fit the character's leg length exactly (the spine and leg shapes come from EgoPoser's body, the lengths from the character's): when the seeded torso puts the hips higher than the legs reach, the drop keeps the feet on the ground rather than leaving them short.
- **Offline** (`mc2vr_body_retarget_test`, live skeleton dump):
  - A body in the character's own proportions comes back unchanged: rotations within 1e-4°, feet within 3e-7 m.
  - The SMPL template's body (standing, leaning, crouching, arms raised, shrug; k 0.9–1.15; the ground −10…+5 cm):
    - eyes within 2e-6 m, head and hand rotations exact;
    - every planted foot reachable and on its target within 3e-7 m;
    - reachable hands within 4e-7 m;
    - all bone lengths kept, and the Root translation at its reference;
    - the pelvis 1.6–3.7 cm off EgoPoser's scaled pelvis;
    - the spine bend small (at most about 3° on any joint; the upper arms 24 cm below the eyes standing, rest 25.5);
    - the spine change at most 43% on any one joint (S-shaped; the largest at Spine1 or the head/neck);
    - the knees flexed to EgoPoser's side.
  - Eyes 6 cm above the reachable: eye within 0.23 mm (the straight-chain end of the damped solve), straight legs, gaps of 4.5 cm reported.
- History (2026-12-20 live):
  - The Root on its reference spot with the eye height pinned floated the eyes 7–10 cm.
  - Pinning the eyes by moving the whole body slid the feet.
  - Then: Root at EgoPoser's pelvis, CCD over the spine with equal shares, Root height from the eyes, no legs. The neck took most of the bend (shoulders up toward the eyes), and the feet hovered.
  - Until 2026-12-20 the ankle targets followed EgoPoser's ankles relative to its pelvis, raised by EgoPoser's absolute ankle lift. Its height bias floated the feet (live 0.09–0.14 m standing), and its drift slid them. Foot planting (below) replaced this.
  - Until 2026-12-20 the eye point was bones 39/40, the eyebrows (1.7 cm above and 2 cm ahead of the eyeballs), and the ground model y 0, 6 cm above the engine's: the feet hovered about 6 cm with zero reported foot error.
- The camera at the posed eyes: [first_person.md](first_person.md#camera-at-the-posed-eyes). The camera uses the eye target itself.
- **Required, no fallback.** With first person (or the preview) on, the HMD in use and the on-foot camera following the character, every frame is posed. A frame that can't be (no body served, a body trailing the samples by over 0.5 s, no HMD pose, a skeleton that isn't the mapped one, an attach refused) is an error: `body: ERROR` / `body: FATAL` lines, and the counts in the 10 s line. Not on foot (vehicle, ragdoll, script cameras) is the stock game: the controller idles. `solve` without a tracked head (only the offline posture checks) is the seed with the Root on its reference spot.
- **Preview:** `body_preview=orbit` keeps the stock orbit camera while the body is posed, K being the orbit camera's (you see the body from behind as you look around). Default off.
- **Logs:**
  - each attach: `body: pose writer attached to character …`;
  - `body: camera target changed … — detaching`, `body: no OnPose … — re-attaching`, `body: controller on character … deleted by the engine`;
  - `body: rig ready for skeleton …`: the alignment angles, arm and leg lengths, the rest ankle heights (character, template);
  - every 10 s, after the window line: `body: feet planted/swing/step frames L …/…/… (steps n) R … | planted slide L avg … max … R … mm | EgoPoser contact height … m (min..max)`. The slide is a settled planted ankle's horizontal motion in the world between frames, which should be 0. The contact height is EgoPoser's estimated floor, in player metres above the template's rest ankle height;
  - every 10 s: `body: window attached=… | posed=… camera=… | skipped: … | eye err max … mm | foot-target err L avg … max … (unreachable n) R … cm | pelvis off EgoPoser's avg … max … cm, spine bend max … deg | hand-grip err after IK L … R … | last eye y … hmd y … facing …`. The foot error of a planted foot is its error against the ground. The pelvis offset is how far the character's proportions moved the pelvis from EgoPoser's. The spine bend is the largest single joint's change from the seed. The hand error is what the arm IK couldn't reach.

## Foot planting (built 2026-12-20, not yet run live)

`vr/foot_plant.cpp`, called by the solve's leg step; its state (`body_retarget::Plant`) lives per character in `vr/full_body.cpp`. It decides only the ankle targets and the feet's rotations. The leg IK, the knee hinge and the pelvis drop are as above. It is the stance-based planting of VR body IK (VRIK-style): a foot on the ground is locked there, and EgoPoser's feet say when it lifts.

- **Why.** EgoPoser's absolute foot height is biased: 3–9 cm above its floor on exact inputs, most when looking down, and 0.09–0.14 m live. Its ankles also drift relative to the pelvis while standing (up to 0.31 m/s offline). Mapping its ankle height to a lift floated the feet, and following its ankles relative to the pelvis slid them.
- **EgoPoser's signals**, measured per new body on the 60 Hz grid (a body gap over 0.25 s restarts them), in player metres:
  - each ankle's height above the template's rest ankle height;
  - the **contact height**: a running estimate of the lower of those two heights. It follows a lower foot at once and a rising one with a time constant of 0.25 s, which is enough to track the bias rising by 3 cm when the head pitches down, and longer than the brief moments with both feet off the floor;
  - each foot's **lift**: its height above the contact height;
  - each foot's **speed**: the horizontal ankle speed, smoothed over 0.1 s.
- **Stance, with hysteresis.** A foot plants when its lift is under 1.5 cm and its speed under 0.3 m/s. A planted foot is released when its lift goes over 3 cm or its speed over 0.6 m/s. Offline, EgoPoser standing still (with sway and head turns, exact inputs) keeps its ankles within 0.6 cm of each other in height and drifting at up to 0.31 m/s (p99 0.27). The release thresholds are 5× and 2× that; a real step lifts the ankle well over 3 cm and moves it at over 1 m/s.
- **Planted.** The ankle is locked at a world position, so it stays put when the character or the play space moves. Model space follows the character's world transform (`PoseStore_GetPoseByHandle`, `Inputs::world_q/t`), so the lock is converted to model space every frame. Its height is exactly the ground's (`Inputs::ground_y`, bone 0 as the engine grounded it, plus the character's rest ankle height). The foot lies flat: its seeded rotation reduced to its yaw away from the reference pose (which stands flat), so EgoPoser still sets the yaw. The toe takes its reference rotation under it.
- **Swinging.** The target is EgoPoser's ankle relative to its pelvis (× k, through P) from the placed Root, raised by the lift × k above the planted height. The foot keeps EgoPoser's rotation.
- **Changes** between swinging and planted fade over 0.1 s: the target from where it was, and the rotation between EgoPoser's and the flat one. A foot lands where its swing target is when it becomes plantable, on the ground.
- **Steps.** After the drop, a planted foot steps in either of two cases:
  - its leg can't reach it;
  - it lags its swing target by more than the stride, 0.4 × the leg length. A walking step is about 0.4 × body height, which is 0.8 × leg length, and this is half of it.
- **How a step runs.** The ankle moves from the lock to the swing target on the ground along a smoothstep, with an arc of 0.1 × the leg length, over 0.35 s (a normal gait's swing phase). It plants there, or swings if EgoPoser's foot is moving by then. Two conditions hold it back:
  - The step must end in reach. When the eyes are above what the straight body spans, the foot stays and the gap is reported.
  - A step for the stride waits until the other foot is planted. A step for reach doesn't wait, because the leg would drag the foot.
- **Reset:** a new character, or more than 0.5 s without a solve. A fresh state plants the feet that EgoPoser has on its floor where they are.
- **Offline** (`mc2vr_body_retarget_test`, the template body at k 1.078 on the engine's ground):
  - EgoPoser's feet biased +5, +7.5 and +10 cm: planted, the ankles on the ground within 1.5e-7 m (the lift mapping put them 5.4–10.8 cm up);
  - EgoPoser's pelvis swaying 4 cm: the feet stay planted and don't move in the world (2e-7 m);
  - a step, with the left foot lifted 10 cm and set down 30 cm forward over 0.5 s: it releases, swings and re-plants 4 mm (horizontally) from EgoPoser's landing, and the other foot doesn't move. With the head at standing height that step is out of the straight leg's reach, so the front ankle ends 1.4 cm up, reported as the foot error;
  - the character moving through the world at 0.3 and 0.6 m/s with EgoPoser standing: the feet hold their places for 0.48 s and 0.25 s (the straight standing leg loses its reach after about 15 cm), then step (5 and 7 steps per foot in 4 s) and keep up (lag at the end ≤ 0.16 m). Both feet can step at once, because they reach their limits together. A planted foot never slides (3e-7 m).
  - The static checks plant a foot under the threshold on the ground: the consistency body's crouch, whose legs differ by 9 mm, re-solves that leg, and the rest is unchanged within 1e-4°.

## No-HMD emulation (OPEN — to try)

Without an HMD there are no trackers, so the same pipeline is fed synthesized ones: a head trajectory from the character's position, eye height and view direction (look input), and hand poses from the held weapon or a rest pose. Start with the simplest emulation. If EgoPoser's output from it isn't usable, cut no-HMD first person rather than build a second animation path.

## OPEN

- **Where inference runs (decided, built).** CPU only, in the 64-bit poser server over shared memory, for SIMD; not the GPU (it would compete with the VR rendering). Our own fp32 forward pass, 3.5 ms on one thread, at 60 Hz on the newest sample; the SMPL+H model reduced to its baked rest joints. The body can lag a frame, because the IK pass keeps the head and hands current. [poser_server.md](poser_server.md).
- **Placement beyond the slice.** Body yaw against head yaw (a dead zone, the character's facing and the gameplay heading, [first_person.md](first_person.md#open)); room-scale (walking in the room moves the character, and the drift between the play space and the character).
- **Ground.** The feet stand on the engine's ground under the character (bone 0's height, `Inputs::ground_y`), taken as a flat floor. Terrain (slopes, steps, the ground height under each foot) is not read.
- **Foot planting** (built, above): live check of the thresholds against real EgoPoser output (the 10 s planting line). Step timing (alternating feet, leading the motion) is the gait layer's. Snap turns twist the legs over planted feet until the stride releases them.
- **Standing first.** The slice targets standing play. Seated play (the head lift before inference, the seated eye origin) comes behind a planned `play_mode=standing|seated` conf key.
- **Live checks:** the alignment on the real mesh (arms, spine twist, feet), the grip → wrist rotation `C` on the game hand, the weapon's attachment.
- **Hitboxes.** Whether the hit bodies follow the pose (`BodyBones_Sample` / `BoneCtrlPhysicsActor`, unverified).
- IK: the Havok Behavior IK classes are only metadata (no code). `hkaTwoJointsIkSolver` code exists, but its arguments haven't been read; our own analytic two-bone IK is in use ([skeleton.md](reverse_engineering/skeleton.md#ik-and-physics-cheap-checks)).
