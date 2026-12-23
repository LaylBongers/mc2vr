# What the body solve takes from EgoPoser

`body_retarget::ego_features` turns the served body (resampled to the frame's display time, [body_timing.md](body_timing.md)) into `EgoFeatures` once per frame; the rest of the solve reads only these. Part of [full_body.md](full_body.md).

| Part | What pins it | From EgoPoser |
|---|---|---|
| Head | the HMD | — |
| Hands, wrist rotation | the controllers | — |
| Pelvis | hangs from the head | the head joint → pelvis direction and distance; the pelvis's yaw (the body's facing) |
| Spine, neck | land the head | joint rotations, rest-relative, as the seed; the spine fit changes them least ([body_placement.md](body_placement.md)) |
| Arms' twist | — | the shoulder and elbow rotations as the seed (the IK sets the segments' directions) |
| Collars | — | the shoulder joint's displacement under the chest, metres, scaled by the body scale |
| Elbows | shoulder and hand | the swivel about shoulder → wrist (reference: down tilted back) |
| Knees | hip and foot | the swivel about hip → ankle (reference: the body's forward), a weak pull |
| Feet | the ground | — ([body_feet.md](body_feet.md)) |

- Every row but the seed rotations is a quantity that doesn't depend on how either skeleton is built (bone lengths, rest angles, joint frames). The same collar angle moves a longer, sloped clavicle's shoulder farther than the template's; EgoPoser's elbow as a position, hung from our shoulder, falls on the inside of our arm; a knee joint's hinge axis depends on its joint frame ([body_retarget.md](body_retarget.md)).
- The spine is the raw-rotation transfer: both rest poses are the same neutral pose there, and the spine fit corrects the seed minimally.
- **Swivels** (`SwivelFrame`): the limb's axis root → end and a fixed reference direction across it, the same rule in EgoPoser's limb and ours, so the angle carries from one to the other. A middle joint within 1.5 cm (player metres) of the axis has no swivel (`elbow_ok` / `knee_ok` false).
- **Collar displacement:** EgoPoser's collar rotation relative to its chest (spine3) applied to the template's rest collar → shoulder vector, minus that vector (chest frame, template metres), × the body scale (the character's rest eye height over the template's).
