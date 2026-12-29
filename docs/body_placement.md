# Body placement and the spine

Where the posed body stands and how it reaches the head, in `body_retarget::solve`. Part of [full_body.md](full_body.md); the rest matching and the arms: [body_retarget.md](body_retarget.md); the feet: [body_feet.md](body_feet.md).

## Facing and scale

- **Facing.** The placement yaw P makes the body agree with the view: `W · P = K · Q`, with W the character's model → world rotation, K the camera base's LOCAL → world rotation (the frame the render-side HMD offset rides on, [camera.md](camera.md)) and Q STAGE → LOCAL (`tracking_in_local`). The body and hands are where the real ones are as seen from the eyes; the look input turns the view; the character's own facing doesn't enter. K is last frame's (the camera runs after the animation), so a mouse turn moves the body a frame late.
- **Stage frame export.** `full_body::stage_frame` hands out the last posed frame's STAGE head and grips and W · P (STAGE → world), for code testing the real hands against the real body (the VR weapon slot zones, [weapons.md](weapons.md)).
- **Scale.** Tracked positions (the HMD height, the pelvis, ankles and hands relative to the head) are multiplied by the playspace scale k, the character's rest eye height (1.708 m) over `player_eye_height` ([first_person.md](first_person.md#open)). `player_eye_height` is the player's standing eye height as STAGE measures it (the VIEW pose is the eyes' midpoint). Set too low, it lifts the virtual eyes above what the straightened character spans, and the legs can't reach the ground (the reach line's leg gap above 0).

## The solve

Constraints on a posture seed, the character's bone lengths fixed (the structure of VR body IK such as VRIK). In order: the head (absolute), then the hip height from EgoPoser's posture, then the feet on the ground: the stepper's within the legs' reach at that hip, the gait's a human stride whose extremes the straight legs may not reach (a contact error). EgoPoser decides the leg posture, the character's proportions the geometry, the spine the residual.

1. **Seed:** the global rotations ([body_retarget.md](body_retarget.md)), FK with the game's bone lengths. The Root and the spine keep EgoPoser's rotations; moving, only the legs turn toward the travel direction, at the hip joints ([body_gait.md](body_gait.md)).
2. **Head.** The eyes are the HMD exactly: the target is the camera's HMD offset relative to the character origin (the LOCAL recentre point), at HMD height × k above the ground. The eyes are the eyeball bones' midpoint (`bone_eyeball_left/right`, [skeleton.md](reverse_engineering/skeleton.md#bone-resolution)); the ground is where the engine grounds the skeleton, its origin bone (0) as the animation placed it, −0.06 m below the character's origin standing. The head bone sits at the target minus the eyes' offset under the HMD rotation. The Root starts on EgoPoser's head joint → pelvis line where the character's own Spine1 → Head chain, in its seeded posture, spans to the head bone (the seeded spine's placement; before 2026-12-25 the only one, so any head drop below `player_eye_height` bent the knees, ~18° per cm).
3. **Hip height** (`solve` step 2c). EgoPoser's leg posture (its pelvis's drop below standing, [body_ego_features.md](body_ego_features.md#leg-posture)) scales the character's straight-legged Root height above the ground: the height where each leg, straight down from its hip joint to its rest place on the ground (the stance, not the feet: a trailing foot doesn't pull the hips down), just reaches; standing, the legs are straight. The Root moves along the same line to that height:
   - **Raise** (the seeded spine taller than the head allows: looking down, leaning, a head below the calibrated height): the spine fit shortens the chain, as far as a soft cap takes it (`kSpineAbsorb` 3 cm, `R·tanh(r/R)`); the rest stays below, bending the knees. With the pelvis's and the head's rotations fixed, the chain shortens by an S-bend: ~19° at the neck for 1 cm, ~38° for 3 cm, folding past ~5 cm (a vertical chain, offline). So a few cm of head drop go into the neck and spine, a real crouch into the knees.
   - **Drop** (the head above the posture's hip and the seeded spine's reach): the chain stretches, no farther than straight.
   - **One owner.** The feet never move the pelvis. The gait's stride is a human one for the speed; what this height can't reach is the feet's contact error, gait kinematics first ([body_gait.md](body_gait.md)). The stepper's spots are pulled into reach, with rolling and reach steps ([body_feet.md](body_feet.md)). Walking is the idle posture. A per-frame reach drop for the farther foot (before 2026-12-25) was removed: its only slack was the spine's singular last 0.3–2 cm before straight, so the chest pumped and snapped every step ([Verdicts](#verdicts-live-2026-12-25)).
   - The offset eases (0.08 s time constant) and never goes past the Spine1 → Head chain straight: past that the head would leave the HMD or the bones stretch.
4. **Spine fit.** The chain (Spine1, Spine2, Chest, Neck) is solved so the head bone lands exactly, with the smallest change of the local rotations (the sum of squares over those four plus the head joint, whose local rotation changes as the neck moves under the HMD-fixed head). Linearised it has a closed form (`ω_i = (r_i − c) × λ`, a 3×3 system), solved by damped Gauss-Newton. With the pelvis's and the head's rotations fixed, the change is a shear spread by lever arm. Mapped bones above the chain keep their global rotations.
5. **Collars, arms** ([body_retarget.md](body_retarget.md)); **legs** ([body_feet.md](body_feet.md)): each ankle onto its target, the leg seeded from the reference pose at the knee yaw, the knee turning about that yaw's hinge (+X turned) by the angle giving the hip–ankle distance (the flexed side of the straightest configuration, which is the leg's reach), then the thigh swinging the ankle onto the target.
6. **Locals.** The Root's translation is locked in the skeleton, so the displacement is written into its children (`Bone_Hips`, `Bone_Spine1`, [skeleton.md](reverse_engineering/skeleton.md#writing-a-full-body-pose-static-contract)).

- **Out of reach.** A foot out of reach even rolled (eyes above what the straight character spans: a jump, tiptoes past the character's height, a body lagging the HMD; a gait touchdown or toe-off under a standing hip) gets a straight leg pointed at its target, the gap reported (`foot-target err`, `unreachable`: more than 1 mm past the leg's reach; a foot rolled just into reach stands on a straight leg).
- Pinning the eyes by moving the whole body slides the feet; a Root on its reference spot with the eyes pinned floats them; the eyebrow bones (39/40) sit 1.7 cm above and 2 cm ahead of the eyeballs.

## Log

Every 10 s:

- `body: reach | planted off target L … R … frames | leg gap under the hip L avg … max … R … cm | posture's offset capped by the straight spine … frames`. The leg gap is the hip's height above the ground ankle height minus the leg's reach (> 0: the straight leg can't reach the ground under the hip); off target counts planted feet more than 1 cm from their target after the leg IK.
- `body: posture | EgoPoser's pelvis height over its rest standing avg … min … max …, standing reference avg …, applied (1 = straight legs) avg …, bent … of … frames | hip below straight legs: EgoPoser's posture avg … max …, posed avg … max … cm | spine shortened avg … max … min … cm (- stretched), raise left to the knees avg … max … cm (… frames > 1 cm) | knee flexion L avg … max … R … deg`. The hip heights are the Root below its straight-legged height: where EgoPoser's posture puts it, as posed. The spine's share is along the head → pelvis line against the seeded chain; the knee flexion is away from the leg's straightest.
- `body: lean (pelvis behind the head along its heading, player cm) | head pitch down < 20 deg: … | 20-45: … | >= 45: …`: standing frames binned by the HMD's pitch; per bin EgoPoser's pelvis behind its head joint and behind the HMD, the posed Root behind the posed eyes (÷ k), the HMD height. Read against [Pelvis behind the head](#pelvis-behind-the-head-looking-down).

## Alignment check

`vr/body_align.cpp`, read-only, every standing posed frame. The view comes from the HMD in `LOCAL` through the camera base (the table fill). The hands come from the controllers in STAGE through the facing P. The check compares the two paths end to end and names the frame a disagreement comes from. It catches a static hands-vs-view offset however it arises: the frames, room-scale's anchor or a move, the camera base, or the table. The problem was sporadic (OPEN in [first_person_camera.md](first_person_camera.md#open)), so the check stays on.

Every 10 s: `body: align | frames solved … evaluated … (base turning, skipped …) unmatched … | rendered view vs posed body: eye …, view rotation …, hand vs controller L … R … | why: …`, max and last of each.

- **Headline (end to end).** These compare the frame's slot-0 fill as rendered against the body posed that frame, at the camera-time character pose.
  - **eye** (mm): the rendered camera against the posed eye target.
  - **view rotation** (deg): the rendered view against the body's view of it, W·P·(head located in STAGE).
  - **hand vs controller** (mm, per hand): the posed hand bone as seen from the rendered view, against the controller's wrist as seen from the real head, times k. This is counted only while the grip is tracked and fully weighted, with no two-handed grip or held control. An arm that can't reach adds its `hand-grip err after IK`.
  - Good run: eye and view rotation ≈ 0, and hand ≈ the IK error. A static offset shows here first.
- **Attribution (why).**
  - **LOCAL tilt vs STAGE:** the body assumes both are gravity-aligned and keeps only the yaw of K·Q.
  - **HMD via LOCAL vs STAGE head:** the union pose carried through `tracking_in_local`, against the VIEW space located in STAGE. A few mm is the VIEW origin against the eyes' midpoint.
  - **Table rows vs body base:** the fill's rotation before the compose, against the base the camera view wrote. Anything in `Cam_Update` after the view would show here.
  - **Character tilt:** W off upright.
  - **Facing residual:** the angle of conj(K)·W·P·conj(Q). It is 0 when K·Q is a yaw. It rotates the hands about the eyes against the view.
  - **Character moved / turned between the solve and the camera:** what the physics step, room-scale's phase or the engine moved after the pose. This is transient by design: the camera follows the camera-time pose.
- **Base turning:** frames whose base turned since the solve took K (a snap or mouse turn: the body is a frame late by design) are skipped by the headline.
- **Unmatched:** a solved frame with no camera view or fill in the same frame (hold frames, transitions). If every frame is unmatched, the frame pairing broke, not the alignment.
- **Context lines:**
  - `tracking: STAGE in LOCAL located|changed: position … yaw … tilt …` at the first location and on every change (a recentre). SteamVR puts LOCAL where the HMD was at app start (run 3, 2026-12-24: on the desk).
  - `room: anchor reset (became live|teleport|recentre) | old -> new …` and `room: released …` ([room_scale.md](room_scale.md#report)).

## Pelvis behind the head (looking down)

Live 2026-12-26: looking down at the belt, the hips sit well behind the real ones (bad for reaching the secondary slot, [secondary_slot.md](secondary_slot.md)). Offline pass the same day (synthetic SMPL-H postures through the vendored network, `tools/egoposer_net.py` with `egoposer.pth`; exact head-joint and wrist inputs, a 0.4 s nod then a 0.67 s hold):

- **No interpretation bug found.** The input frames, the head-joint offset (`o_head` turned with the HMD), the scaling and the head-joint anchoring match the repo ([egoposer.md](egoposer.md)). The carrier hangs the Root on EgoPoser's head joint → pelvis line from the character's head bone; that anchor (5 cm below, 7.4 cm behind the eyes, against J15's 9.2 / 6.6 cm) puts the Root 0.7 cm back of EgoPoser's standing level and 2–2.5 cm *ahead* of it looking down 40–75°. Live, `pelvis off EgoPoser's` is 2–3 cm on average.
- **EgoPoser's own bias.** Standing level it places the pelvis within 0.5 cm. Looking down 40–75° with the flexion at the neck base and upper spine (an eye drop of 11–25 cm, as live), its pelvis is behind the true one by 5–6 cm with the arms hanging, 9 cm with the arms forward, 0–3 cm with the hands at the belt; with the flexion at the neck base only, 0–2.5 cm. The true pelvis is 6–14 cm behind the head joint in these postures; EgoPoser's 8–22 cm.
- **Live** (poser `last body` samples): the pelvis 15–25 cm behind the head joint whenever the head joint is 6–8 cm below its standing height (1.39–1.42 against 1.47 m), ~3 cm upright. That is EgoPoser's range on exact inputs, the top of it past any true posture tested: its bias explains 5–9 cm, the rest is either the real posture (a forward lean) or extra bias from real input (the grips, the player's proportions). The `body: lean` line separates them by pitch.
- **`body: lean`, live 2026-12-26** (short run, normal play with belt grabs; 9 windows, frame-weighted; posture-on frames include stick locomotion):

  | head pitch down | frames | EgoPoser behind its head joint | behind the HMD | posed behind the eyes | hmd y |
  |---|---|---|---|---|---|
  | < 20° | 2688 | 4.0 | 11.0 | 11.0 | 1.54 m |
  | 20–45° | 1703 | 7.5 | 17.0 | 15.2 | 1.49 m |
  | ≥ 45° | 2633 | 11.1 (windows 7.4–14.5) | 21.4 | 18.0 | 1.42 m |

  - ≥ 45°: 11 cm behind the head joint is inside a real posture's 6–14 cm and mid EgoPoser's 8–22. Real input adds no bias past the offline one. The earlier 15–25 cm `last body` samples were spot frames, not the mean.
  - The carrier adds nothing: posed matches EgoPoser upright and sits 1.8 / 3.4 cm *ahead* of it looking down (the head-bone anchor, as offline).
  - The posture: the eye drop (5 cm at 20–45°, 12 cm at ≥ 45°) is what neck-only flexion of ~27° / ~55° gives with a standing torso (eye 8–9 cm ahead of and 12–14 cm above the neck base). That model, anchored on the upright bucket, puts the true pelvis 15.6 and 17.4–18.5 cm behind the eyes. So EgoPoser's bias is +1.4 and +3–4 cm; the posed body is within ±1 cm of it in both buckets. A hip lean or upper-spine flexion would put the true pelvis further back, so the posed one would be *ahead* of it.
  - **Verdict:** in normal play the posed hips are not measurably behind the real ones. The carrier's anchor about cancels EgoPoser's bias. Leaning on the documented options would move the hips ≤ 2 cm. A belt-reach complaint more likely comes from the slot's own placement on the posed body ([secondary_slot.md](secondary_slot.md)) or from a specific posture this mix hides.
  - **Not separated yet:** hands at the belt vs hanging, the pitch spread inside ≥ 45°, standing still vs locomotion. A controlled capture separates them: each held ≥ 12 s, so that it fills one 10 s window. The postures are: stand tall looking ahead; neck-only look at the belt with the arms hanging; the same with the hands on the belt's front-left; a deliberate lean from the hips; repeated real grabs. Plus the user's report of where the virtual belt sits against the real one.

## Verdicts (live 2026-12-25)

- **The hip height** (EgoPoser's posture, step 3): straight legs standing and looking down, crouches bend the knees.
- **Chest jitter in stick locomotion: closed by Design 1 (run D).** The body is stable and the chest no longer pushes forward. Cause: the gait sized the stride from the game's speed (~0.7 m of stance travel per step at 4–6 m/s), and the pelvis height had no owner: the per-frame reach drop re-derived it from the feet, within the spine's singular last centimetre. Now the posture owns the hip height in every mode. Two stepper bugs that fed the drop were fixed with it ([body_feet.md](body_feet.md)). Excluded: the game's walk cycles (the user's call); a single prioritized solve (infeasible, the residual pumps something).
- **The stride:** a human gait's for the speed, what a standing hip can't reach a contact error (sized from the legs' reach it was a shuffle, the foot landing under the body); [body_gait.md](body_gait.md).

## OPEN

- **Pelvis behind the head looking down** ([above](#pelvis-behind-the-head-looking-down)): the first `body: lean` run shows the posed hips within ~1 cm of a neck-flexion posture, so no correction is warranted on it. Pending the controlled capture (above). Pick an option only if hands-at-belt ≥ 45° puts the posed Root > 3 cm past that model:
  - A pitch-conditioned correction of EgoPoser's horizontal head → pelvis offset, fitted offline from the numbers above (cheap; a fitted patch on the model, wrong for a real lean).
  - The horizontal pelvis from a fixed neck model (the HMD → neck base, the pelvis under it, as VR body IK such as VRIK does), EgoPoser kept for the height, the posture and leans past a dead band (deterministic; drops what EgoPoser knows about leaning).
  - The hip hinge (below), so a lean that EgoPoser does report bends at the hips instead of moving the pelvis.
- **The spine cap** (3 cm) is from an offline vertical chain. A hip hinge (tilting the pelvis forward about the hip joints) could take a drop past the spine's range before the knees; the pelvis's rotation is EgoPoser's today.
- **Calibration:** `player_eye_height` too high reads as a constant head drop (the spine and then the knees take it); window samples (`hmd y`) read 1.40–1.58 m against the conf's 1.55 m, mostly below (looking down, or the calibration).
