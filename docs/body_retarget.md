# Body retargeting and the arms

How EgoPoser's body becomes the character's pose: `vr/body_retarget.cpp` (plain math), driven by `vr/full_body.cpp`, written by our bone controller (`hooks/body_controller.cpp`, priority 20, [skeleton.md](reverse_engineering/skeleton.md#the-player-skeleton-live-dump-2026-12-20)). The map is skeleton.md's 22-joint table; its bones are found by hash per skeleton ([skeleton.md](reverse_engineering/skeleton.md#bone-resolution)), so every player outfit is posed. What comes from EgoPoser: [body_ego_features.md](body_ego_features.md); placement and the spine: [body_placement.md](body_placement.md); the legs: [body_feet.md](body_feet.md).

## Frames and rest matching

- SMPL's canonical joint axes and the game's model axes are the same (+X the character's left, +Y up, +Z forward). STAGE reaches model space through the placement yaw P ([body_placement.md](body_placement.md)).
- A seeded bone gets `G = P · R_j · A`, R_j the joint's served global rotation. The rest match `A = D · G_ref` (G_ref the bone's reference-pose model rotation) is computed once per skeleton, one of two ways:
  - **Direction alignment** where the rests differ in pose: the arms (SMPL's T-pose against the character's A-pose; 59–65°). D turns the character's rest segment onto SMPL's, the facing kept as the twist reference. (Hips and knees are computed and logged; the leg bones aren't seeded from EgoPoser.)
  - **Rest-relative** (D = identity) where both rests are the same neutral pose but the bones are defined differently: the pelvis, spine1–3, neck, collars (only as their seed) and ankles. Aligning directions there misfits: SMPL's collar → shoulder segment is level against the character's clavicle sloping ~30° down, and SMPL's neck leans 30° forward against the character's 8°, which shrugs the clavicles ~55° and pitches the neck; SMPL's ankle → foot segment points 17–20° off the character's Foot → Toe bone.
- **Overrides:** the head takes the HMD's rotation (`q_view · Ry(π)` into the SMPL head frame). A wrist takes its grip's (located for the frame's display time): `R_grip · C`, the arm target `p_grip + R_wrist · O`; `C` and `O` are the server's ([egoposer.md](egoposer.md#grip--wrist-ours-derived-2026-12-20)).
- **Unmapped bones** keep their reference-local rotation (Bone_Hips, helpers, twist bones, fingers, face). **Bone lengths** are the game's: every local translation is the reference one, except the Root's. **Locals** written: `q = G_parent⁻¹ · G`, scale 1, the Root's subtree model-dirty, `modelInSync = 0`.

## Collars

`solve` step 3b, after the spine fit, before the arms. The clavicle starts from its rest orientation under the posed chest and swings, its length kept, so its shoulder joint (the bicep bone) points at its rest place under the chest moved by EgoPoser's shoulder displacement ([body_ego_features.md](body_ego_features.md)). Applied as an angle instead, EgoPoser's collar rotation moves the far end of the character's longer, sloped clavicle farther and elsewhere than the template's shorter, level segment: reaching ahead it carried the shoulders forward and bent the arms.

## Arms

- After the spine fit and the collars, an analytic two-bone IK per arm (bicep → forearm → hand) puts the hand on the grip target, relative to the eye target: `eye + P · (wrist − head)` in STAGE, both located for the display time. The hand keeps its target rotation; the twist bone and fingers follow. A two-handed grip overrides the targets first ([body_two_hand.md](body_two_hand.md)).
- **The pole is EgoPoser's elbow swivel** carried onto our shoulder → target axis (reference: down tilted 0.35 back). The swivel is the arm's one free degree of freedom. EgoPoser's elbow as a position (its upper arm's direction hung from our shoulder) depends on where its shoulder and wrist are against ours (the collar placement, the character's lower shoulders and shorter upper arm, the tracked target against its wrist) and points our elbows inward. With EgoPoser's arm about straight (no swivel) the pole is the seeded elbow.
- **Proportions:** the character's arm isn't oversized. Its upper arm (0.284 m) is 0.156 of its estimated stature (1.825 m, the rest eye height 1.708 / 0.936) against a typical 0.186, the forearm (0.258 m) 0.141 against 0.146; the shoulder joints sit 0.255 m below the eyes (typical 0.215 for that stature), 0.175 m out, 0.105 m behind the eyes. A bent arm at full reach means the shoulder joint sits closer to the target than the arm's length; near full extension a target 5% short bends the elbow ~35°.
- **Grip dropouts:** the server relaxes a lost hand toward a hanging pose and publishes a per-hand weight ([poser_server.md](poser_server.md#feature-builder-srcposerfeaturescpp)); the wrist rotation and the arm IK blend by it toward the last valid grip.

## Log

Every 10 s:

- `body: swivels (+ outward) | elbows avg EgoPoser's own L … R …, posed L … R … deg, inward (< -15 deg) frames EgoPoser's … posed … of …, pole from EgoPoser's swivel … | knees: EgoPoser's own avg L … R … deg over its bent-leg frames …`.
- `body: arms forward|sideways | frames L … R … | straightest (shoulder to target / arm length, 1 = straight) L … R …, elbow bend there …, spine bend there … deg | shoulder from the eyes (x left, y up, z fwd) L (…) R (…) m, reference L (…) R (…) m | shoulder moved from rest by the collar L … R … cm`: IK frames split by the reach's direction in the body frame (shoulder → target z > 0.8 forward, |x| > 0.8 sideways), each side's straightest frame. A straight real arm should read ≈ 1 with the elbow bend near 0; below 1 with the arm stretched out, the shoulder sits too close to the target (its offset against the reference's, the collar's displacement); the hand error covers above 1.
