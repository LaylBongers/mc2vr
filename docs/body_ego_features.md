# What the body solve takes from EgoPoser

`body_retarget::ego_features` turns the served body (resampled to the frame's display time, [body_timing.md](body_timing.md)) into `EgoFeatures` once per frame; the rest of the solve reads only these. Part of [full_body.md](full_body.md).

| Part | What pins it | From EgoPoser |
|---|---|---|
| Head | the HMD | — |
| Hands, wrist rotation | the controllers | — |
| Pelvis | hangs from the head | the head joint → pelvis direction (the line the hip moves on); the pelvis's yaw (the body's facing); the distance only as a metric (`pelvis off EgoPoser's`) |
| Hip height, leg posture | the head above it (the feet don't move it: the stride is planned at it) | the pelvis's height above the floor against its standing height ([below](#leg-posture)), applied to the character's straight-legged hip height |
| Spine, neck | land the head | joint rotations, rest-relative, as the seed; the spine fit changes them least ([body_placement.md](body_placement.md)) |
| Arms' twist | — | the shoulder and elbow rotations as the seed (the IK sets the segments' directions) |
| Collars | — | the shoulder joint's displacement under the chest, metres, scaled by the body scale |
| Elbows | shoulder and hand | the swivel about shoulder → wrist (reference: down tilted back) |
| Knees | hip and foot | the swivel about hip → ankle (reference: the body's forward), a weak pull; the flexion follows from the hip height |
| Feet | the ground | — ([body_feet.md](body_feet.md)) |

- Every row but the seed rotations is a quantity that doesn't depend on how either skeleton is built (bone lengths, rest angles, joint frames). The same collar angle moves a longer, sloped clavicle's shoulder farther than the template's; EgoPoser's elbow as a position, hung from our shoulder, falls on the inside of our arm; a knee joint's hinge axis depends on its joint frame ([body_retarget.md](body_retarget.md)).
- The spine is the raw-rotation transfer: both rest poses are the same neutral pose there, and the spine fit corrects the seed minimally.
- **Swivels** (`SwivelFrame`): the limb's axis root → end and a fixed reference direction across it, the same rule in EgoPoser's limb and ours, so the angle carries from one to the other. A middle joint within 1.5 cm (player metres) of the axis has no swivel (`elbow_ok` / `knee_ok` false).
- **Collar displacement:** EgoPoser's collar rotation relative to its chest (spine3) applied to the template's rest collar → shoulder vector, minus that vector (chest frame, template metres), × the body scale (the character's rest eye height over the template's).

## Leg posture

`EgoFeatures::posture`: EgoPoser's pelvis height above the STAGE floor over its own standing pelvis height, the template's rest pelvis above its soles (0.9727 m) unscaled as the server unscales (÷ s, s = k / `smpl_to_char`, the same `player_eye_height`). Proportion-free; `solve` applies it to the character's straight-legged hip height ([body_placement.md](body_placement.md#the-solve)).

- **Why the pelvis's height.** It is the tracked head (exact) minus EgoPoser's torso, the part the head trajectory constrains best; the floor is the real one. Looking down in the last run it stayed at 0.90–0.95 m STAGE (1.00–1.06 of its standing height) while the HMD dropped: it knew the player stood.
- **Not its legs.** Its feet carry contact errors (3–9 cm above its floor, most when looking down) and drift against the pelvis ([body_feet.md](body_feet.md)), so pelvis-above-feet or its hip–knee–ankle flexion would read a look down as a crouch. Its knees also sit off the hip → ankle axis at rest, so its swivel says nothing about flexion.
- **Standing reference** (`Plant::stand_ref`): its standing value isn't 1 (its body floats a few cm; a `player_eye_height` off by a few cm shifts it as much), and a fixed reference below it loses that much of every crouch. Learned from the posture while above it or less than 4% below it (3 s time constant, 0.9–1.15), kept across stepper resets.
- **Gate and smoothing:** the drop below the reference f (a share of it) bends the legs by `f·(1 − exp(−(f/0.025)²))`: ~1 cm of noise almost nothing, a crouch all of it without an offset; then 0.12 s smoothing. Offline: ±1 cm of pelvis noise standing, knees ≤ 3°; a 20 cm crouch, the hip within 0.4 cm of EgoPoser's.
