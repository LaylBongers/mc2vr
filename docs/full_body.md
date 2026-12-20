# Full-body pose (OPEN — approach chosen, not started)

Viability on our hardware is established (2026-12-20); no separate quality measurement is planned.

In first person the player character's animation is replaced: its body pose comes from the HMD and the motion controllers ([input_injection.md](input_injection.md)), not from the game's animation. The game's animations can't be reconciled with tracked hands. First person is for HMD mode; without an HMD it is supported only if it falls out of this practically. Placement, calibration and the camera: [first_person.md](first_person.md).

## Pose source: EgoPoser

EgoPoser (Jiang et al., ETH Zürich, ECCV 2024) estimates a full body (SMPL pose and shape) from the head pose and intermittently tracked hands.

- **Licence.** The weights and the body model permit use "for the sole purpose of performing non-commercial scientific research, non-commercial education, or non-commercial artistic projects". A non-commercial, openly published mod arguably qualifies.
- **Decoupling from SMPL/MANO (possible, not planned).** EgoPoser could be retrained on Meta's Momentum Human Rig with permissively licensed mocap, such as the CMU Graphics Lab Motion Capture Database, which would drop the SMPL/MANO licences. That isn't needed, because the licence above allows our use.

## Pipeline (planned)

HMD and controller poses → EgoPoser → retarget SMPL onto the game skeleton → gait layer → IK → our bone controller writes the final pose ([character_pose.md](reverse_engineering/character_pose.md#bone-controllers)). The camera is the head's eyes, which is the HMD by construction. The head is hidden on the eye passes ([first_person.md](first_person.md#open)).

- **Input in play space, never world space.** The model infers the body from head motion learned from real movement. Stick locomotion and snap turns move the head without steps, so they stay out of its input: it sees only room-scale motion.
- **Gait layer.** Stick locomotion gets procedural legs, timed by the game's movement speed, blended into the model's legs.
- **Seated.** Before inference the head is lifted to the calibrated standing height (the seated eye-origin offset). The model then sees a standing player who isn't walking, rather than a sitting one. A real crouch still comes through as a drop from that height.
- **IK on top.** EgoPoser's output is plausible, not exact. An IK pass pins the head and hands to the trackers, and the model supplies the rest (spine, elbows, legs). "Incorrect arms are worse than no arms."
- **Game-state overrides.** Jumping, falling, vehicle seats, ragdoll and death are states the player's body can't express.

## OPEN

- **Where inference runs.** CPU only: on the GPU it would compete with the VR rendering, and the game leaves many CPU threads idle. It runs in a 64-bit poser server (the launcher exists, [launcher.md](launcher.md)) that talks to the carrier over shared memory: the pose window in, joint rotations out. The reason is SIMD: a 64-bit build gets 16 vector registers and the optimized CPU kernels. RAM isn't the reason; the model needs about 20 MB. The body can lag a frame, because the IK pass keeps the head and hands current.
  - Cost (paper and repo, `eth-siplab/EgoPoser`): 4.12M parameters (a 3-layer transformer encoder, 256 wide, 8 heads), so about 16.5 MB of fp32 weights; 0.33 GFLOPs per inference. The input is an 80-frame × 60-feature window (40 tokens after the slow/fast fusion), so the working memory is under 1 MB. At 90 Hz that's about 30 GFLOP/s, roughly one AVX2 core, or 2–4 threads for a few-millisecond latency.
  - Runtime: ONNX Runtime (about 20–40 MB) or our own forward pass (the network is small). The SMPL+H body model isn't needed at runtime: only the 22 joint rotations and the skeleton's joint offsets, baked offline.
  - Inference rate: the input window is sampled at the training data's rate (likely 60 Hz; check the repo's data preparation).
- **Retargeting.** The game skeleton's bone list and the mapping from EgoPoser's 22 SMPL-H body joints (root + 21; no fingers) onto it (static RE). Bone-controller translation and rotation edits reach skinning the same frame; scale doesn't.
- **Hitboxes.** Whether the hit bodies follow the pose (`BodyBones_Sample` / `BoneCtrlPhysicsActor`, unverified).
- Whether the Havok Behavior IK classes in the binary (`hkbHandIkModifier`, `hkbFootIkModifier`, `hkbLookAtModifier`) are usable for the IK pass, or it is our own analytic IK.
