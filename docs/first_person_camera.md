# First-person camera

`CamHuman_Update` is reimplemented (`reimpl/camera/cam_human_update.cpp`, [reimpl.md](reimpl.md)) and has a first-person view next to the stock orbit, split the way the engine's `CamCar_Update` splits its in-car view from its orbit ([reverse_engineering/camera_classes.md](reverse_engineering/camera_classes.md#camcar)). The first-person view is always on; `body_preview=orbit` keeps the stock orbit as a debug view of the posed body ([full_body.md](full_body.md)). Part of [first_person.md](first_person.md).

## The view

- **Shared with the orbit:** the target's pose and physics actor, the camera's timers and offset block, the look deltas, and after the view the working pose and `Cam_Update`.
- **Rotation:** yaw and pitch from the look input only. The camera's own turns (the realignment `FUN_0071d1e0`, the actor mode's turn toward its aim target) don't run: the view never rotates without the player's input. The pitch range is the camera's tuning curves' (pivot → look-at, without the actor mode's push); the heading is the one the orbit is measured in, without the pivot's sideways (shoulder) offset.
- **No camera pitch with the HMD:** while the HMD is in use (`render_size::hmd_in_use()`: session VISIBLE/FOCUSED), both views ignore pitch input, hold the normalized pitch at rest (0.5) so gameplay reading it sees neutral, and keep the view level; the head alone pitches the view. The orbit's camera-initiated pitch (realignment, the actor mode's blend) is held too. Yaw input stays: the mouse, a gamepad's look stick and the snap turn. Without an HMD, input works as stock.
- **No look assist:** first person hands `CamHuman_ComputeLookDeltas` no lock target (0, the stock input when nothing is locked), so the friction, the acceleration damping and the yaw pull toward the target don't run ([reverse_engineering/camera_classes.md](reverse_engineering/camera_classes.md#camhuman-on-foot)). Target selection is untouched: the aim target `+0x11c`, the grapple / hijack candidate `+0x15c` and the prompts still come from the look direction. Report: `fp: look assist off | frames=… with lock target=… | yaw to target avg … max … deg` (the frames where stock would have assisted).
- **Obstruction:** off (`+0x4fc = 0`, so `Cam_Update` skips the pull-in and the near-plane clearance), as `CamCar_Update` does in its in-car view.
- **No switch blend:** `+0x514 = 0` before `Cam_Update`, as the in-car view does, so a camera swap into first person (a vehicle exit) cuts instead of easing in over 2 s ([reverse_engineering/camera_classes.md](reverse_engineering/camera_classes.md#camera-switch-blend)).
- **Position without the body** (no HMD in use, or a pose error the log names): the character's pose position (its feet) + `first_person_eye_height` (1.65 m) up + `first_person_eye_forward` (0.15 m) along the view's horizontal forward, plus the HMD's offset in OpenXR `LOCAL` (origin at session start / recentre). The orbit's placement doesn't run: no boom offset (`+0x700`), no height smoothing (`+0x7c4`), no aim sway.
- Vehicles: the seat view ([vehicle_first_person.md](vehicle_first_person.md)). QTE (`script`), NPC-interaction (`script`) and ragdoll cameras keep their own classes; switching to and from them works.
- Report: `fp: window` (frames, character and eye positions).

## Snap turn

The `turn` command ([vr_commands.md](vr_commands.md)) pushed past 0.7 turns the view's yaw (`+0x618`) once by `snap_turn_deg` (conf, default 45), re-armed under 0.3. The edge is sampled in the frame's input (`vr/controls.cpp`) and taken in the first-person view with the look input, so the HMD offset rides on the turned base and the body follows the view. It is dropped while the base mode's controls don't see both look-turn ids (0xd, 0xe; [interaction_stage.md](interaction_stage.md#gating)), so cutscenes and disabled input don't turn. Right is the smaller yaw: the rotation is `RotationY(yaw+π)` in a right-handed world with +X to the left. With room-scale live the turn pivots at the eyes: the anchor rotates about the HMD and the body follows behind the turned view ([room_scale.md](room_scale.md#the-request-and-the-anchor)). Without it (no tracked body) the origin is the `LOCAL` recentre point, and a player standing off it sweeps sideways by their offset.

## Eyes at the posed body

The rendered eye is `base + K · p` ([camera.md](camera.md)): `base` the camera position `first_person_view` writes, `p` the HMD union position in `LOCAL` (the render space), K the base's LOCAL → world rotation (LOCAL x/y/z onto the camera's right/up/back; the base is level in VR). The body is posed in model space from STAGE through the facing P; STAGE relates to LOCAL by `tracking_in_local` (`xrLocateSpace` of the tracking space in LOCAL, every frame).

- The pose writer takes the HMD from the same union pose the frame's camera-table fill composes (`camera_table::frame_union`: sampled once per frame, the fill reuses it), carried into STAGE: its height places the eyes, its rotation turns the head.
- The camera sets `base = W · eye_model + W_pos − K · p` (`camera_table::union_offset`, the fill's own term). So `base + K · p` is the posed eye: head motion is counted once, by the body.
- `p` is relative to the room-scale anchor (`camera_table::anchored`, [room_scale.md](room_scale.md#the-request-and-the-anchor)) in the fill and in every absolute use; zero without room-scale.
- Rotation agrees by the facing rule `W · P = K · Q`: the head bone's world rotation `W · P · q_stage` equals the rendered `K · q_local` ([body_placement.md](body_placement.md)).
- The HMD stays layered on top through `g_CameraTable`.

## Playspace scale

One uniform scale from the player to the character: the character's rest eye height (its reference pose's eyeball bones) over the player's standing eye height (`player_eye_height`, [body_placement.md](body_placement.md)), set when the body's rig is built (`view_rewrite::set_playspace_scale`, the render's HMD world scale). It scales everything tracked: the head's position (the camera-table offset), the eye separation (the per-eye deltas), and in the body the STAGE heights and the pelvis and hands relative to the head. A standing player is at the character's eye height, a crouch scales with it, and stereo and motion parallax agree (the world reads 1/scale in size). Scaling the head's position alone is a translation gain against a real eye separation, a cue conflict; 1:1 puts a shorter player's character in a permanent crouch and leaves a taller one's feet off the ground.

## Own body in view

- The first-person view sets its camera's near plane (`+0x5e0`) to 5 cm (`first_person::kNearPlane`); the stock value clips away the chest and arms, 10–25 cm from the eyes.
- The camera-table slot doesn't take the camera's near directly: it composes the entry's lens settings through three blend layers (DOF, fov, near/far; `CamSlot_ComposeSettings`), and the near/far layer can blend toward a stored record instead of the live camera (it holds 0.3 m while the camera asks for 0.05). So the composer is reimplemented (`reimpl/camera/slot_settings.cpp`) and takes the first-person camera's own near past that layer.
- Against the depth-precision cost the scene depth is reversed-Z on a float buffer, whose precision is relative and nearly independent of the near plane ([depth_precision.md](depth_precision.md)).

## The camera's internals

From the reimplementation: yaw (`+0x618`) and normalized pitch (`+0x61c`) come from the look deltas; in the physics actor's aim mode (actor `+0x2f4`) the yaw turns toward the actor's aim target while there's no yaw input, and the view pitch blends toward it. The pivot is a Bezier over pitch (`+0x718`, three points) in the character's frame, turned by the yaw; the view heading is the pivot's direction from the character, and the view pitch is the direction from the pivot to a second Bezier point (`+0x73c`). The orbit's matrix is `RotationX(−pitch)·RotationY(heading+π)` at the pivot, plus a decaying offset (`+0x700`), with the height smoothed (`+0x7c4`) and the aim sway on top.

## OPEN

- **Hiding the head.** Bone scale doesn't survive publication: a bone controller scaling the head down in `OnPose` runs, but the published pose drops scale ([character_pose.md](reverse_engineering/character_pose.md#bone-controllers)). Options: the render side (zero the head bones' rows in the player mesh's `BoneMatrixArray` on the eye passes only; needs the skin-bone → skeleton mapping and the player's records, and keeps the shadow), or a mesh/part-level hide if the model has separable head parts (unexplored). Moving the head bone away would stretch vertices partly weighted to the neck.
- **Near plane:** distant z-fighting, and whether the inside of the head shows (hair cards, eyes; back faces of the head mesh are culled).
