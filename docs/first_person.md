# First person (OPEN — in progress)

Goal: a VR first-person mode, built into the engine, where **the user's real head is the truth and the character follows it**:
- Head motion moves the character's head.
- Roomscale walking moves the character.
- The user's real height carries over.
- Crouching, and even a slight lean down, bends the character by the same amount. It's continuous, not a stance switch.
- Hitboxes follow the body.
- Both standing and seated modes are supported.
- The motion controllers drive the hands and the aim.
- The body's pose comes from the HMD and controllers, not the game's animation ([full_body.md](full_body.md)).
- First person is for HMD mode. Without an HMD it is supported only if it falls out of this practically.

Game side: [reverse_engineering/camera_classes.md](reverse_engineering/camera_classes.md), [reverse_engineering/character_pose.md](reverse_engineering/character_pose.md), [reverse_engineering/human_physics.md](reverse_engineering/human_physics.md), [reverse_engineering/player_input.md](reverse_engineering/player_input.md).

## VR play-mode practice (current choices, from the sources below)

Sources: Meta's [seven design decisions](https://developers.meta.com/horizon/resources/seven-design-decisions/) and [modern VR design patterns](https://developers.meta.com/horizon/blog/lessons-from-the-frontlines-modern-vr-design-patterns/) (2017, still the reference), the Road to VR [comfort-settings checklist](https://roadtovr.com/vr-comfort-settings-checklist-glossary-developers-players/), [IEEE VR 2018 on head–wall collisions](https://doi.ieeecomputersociety.org/10.1109/VR.2018.8446221), Godot's [room-scale XR](https://docs.godotengine.org/en/stable/tutorials/xr/xr_room_scale.html) (basis for the per-frame algorithm in step 1 below). Practice from VR bodies/mods is noted where it's convention, not a study.

- **Both seated and standing**, switchable mid-session (about half of players sit).
  - **Standing** uses a floor origin: the real head height counts, and the body is fitted to it.
  - **Seated** uses an eye origin: we set the virtual eye height and lose the floor.
- Offer a quick recenter / height recalibration, and prompt for it when the posture changes, since calibrating seated and playing standing is off.
- **Crouch, two kinds.** Real crouch and lean are continuous, from the measured head drop below the calibrated standing height. An artificial crouch button is also available, for seated play and accessibility. Gameplay never *requires* a physical crouch.
- **Walls: never stop or push the camera.** The camera always is the HMD. The body is what collides. When the head enters geometry, fade to black by penetration depth (fully black where the polygon could be seen through). Block teleport/locomotion shortcuts while faded. A slightly thicker head/body volume keeps the fade rare.
- **Turning.**
  - Snap turn (30–45°) is the comfort default; smooth turn is an option.
  - Movement runs at fixed velocity (no acceleration).
  - An optional vignette.
  - A single **Comfort vs Immersive** preset sets these, rather than individual knobs alone.
- **Body.** The head and eyes follow the player. Body yaw follows the head with a dead zone, then turns smoothly toward it; this is the convention from VR bodies and mods, not a study. The pose, legs included, comes from the HMD and controllers ([full_body.md](full_body.md)). Waist-rooted spine IK alone can't crouch under things. "Incorrect arms are worse than no arms."

## Pipeline (per game frame, game thread)

HMD pose (play-space) → **character placement** → **body pose** → **camera** = the HMD eyes.

1. **Placement.** This is Godot's *character-body-centric* room scale: the game's character stays authoritative, and the play-space origin is re-derived around it. Godot rates it "easier to combine with traditional game mechanics" than its origin-centric variant. Per frame:
   1. Body target = HMD position minus a neck offset rotated by the head, with height zeroed, so nodding or tilting doesn't move the body. Move the body there through its controller, then shift the play-space origin back by the distance the body *actually* moved, so the player stays centred over the body. In this engine that is `HumanPhysics_IntegrateProxy`, the game's `hkpCharacterProxy` integrate inside `HumanPhysics_FrameStep` ([human_physics.md](reverse_engineering/human_physics.md)): the room-scale displacement goes in as velocity over the step, and the position after the substeps is the actual motion.
   2. Body yaw follows the head (dead zone, per the body bullet above); the origin counter-rotates so the view doesn't turn.
   3. If the body fell short of its target by more than about 1 cm, it's **blocked**. Skip stick turn and locomotion that frame but keep gravity, and fade by the head–body gap (from a few cm). The camera is never pulled back: the head can stay in the wall behind the fade until the player steps back.
   4. Otherwise apply stick locomotion along the body heading. Snap/smooth turn rotates *around the body*, not around the play-space centre, which avoids the circular sweep when the player stands off-centre.

   Stick locomotion and body yaw map onto the engine's **character commands**. `ControllerPlayer_UpdateOnFoot` posts move (id 1) and facing (id 2) commands; they're drained into the physics actor's movement intent before the physics step ([player_input.md](reverse_engineering/player_input.md)). Ours keep that path, which keeps speed tiers, turning, slopes and animation selection stock:
   - the move direction is relative to the body/head heading instead of the third-person camera;
   - the facing comes from the body-yaw rule.

   The room-scale displacement is the one part that bypasses commands, because it's measured motion, not a request.
2. **Body pose.** After animation, our bone controller ([character_pose.md](reverse_engineering/character_pose.md#bone-controllers)) writes the full-body pose estimated from the HMD and controllers, pinned to them by IK ([full_body.md](full_body.md)).
3. **Height and calibration** (per the practice above).
   - Standing (floor origin): real height is calibrated against the character's eye height.
   - Seated (eye origin): a fixed offset lifts the head to the character's standing eye height, and head motion stays relative.
   - Crouch depth: the measured drop from the calibrated standing height, plus the artificial crouch input.
4. **Camera.** In first person, `CamHuman` becomes the HMD camera: its position is the character's eye point after step 2 (which tracks the HMD by construction). The render-side per-eye delta stays as it is ([camera.md](camera.md)). Its yaw/pitch feed gameplay heading and aim.
5. **Hitboxes and capsule.**
   - The hit bodies follow the bent pose, if they're pose-driven (`BodyBones_Sample` / `BoneCtrlPhysicsActor`, unverified).
   - The movement capsule follows the HMD height. The engine has discrete stance capsules: standing `ProxyCapsuleHeight`, crouch `ProxyCapsuleCrouchHeight`, and short ones. It also has a penetration-checked switch, `HumanPhysics_TrySetStance`, so standing up under an obstacle fails cleanly ([human_physics.md](reverse_engineering/human_physics.md#stances)).
   - Two options:
     - map head height onto those stances with hysteresis, using the engine's own shapes and animation states;
     - resize the capsule continuously (Havok capsule vertex edit plus a phantom re-cache, unverified).

     Start with the stances; the visual body bend (step 2) stays continuous either way.
   - When standing up is refused, the real head is above the allowed height, so the penetration fade covers it.
   - Godot suggests separate head and body shapes as the more accurate option.
6. **Calibration moments.** Record the standing/seated reference on a "ready" confirmation (loading screen or menu), not at spawn: the headset may not be on yet, or the player may be away from the tracking centre. Recalibrate on request. Develop and test standing and walking early; seated testing hides room-scale bugs.

## Implemented

**Camera** (always on since 2026-12-22: the former `first_person` conf key is gone; `body_preview=orbit` is the debug view of the stock orbit, [full_body.md](full_body.md)). `CamHuman_Update` is reimplemented (`reimpl/camera/cam_human_update.cpp`, [reimpl.md](reimpl.md)) and has a first-person view next to the stock orbit, split the way the engine's own `CamCar_Update` splits its in-car view from its orbit ([reverse_engineering/camera_classes.md](reverse_engineering/camera_classes.md#camcar)):
- **Shared with the orbit:** the target's pose and physics actor, the camera's timers and offset block, the look deltas, and after the view the working pose and `Cam_Update`.
- **Rotation:** yaw and pitch from the look input only. The camera's own turns (the realignment `FUN_0071d1e0`, the actor mode's turn toward its aim target) don't run, because the view never rotates without the player's input. The pitch range is the camera's tuning curves' (pivot → look-at, without the actor mode's push). The heading is the one the orbit is measured in, without the pivot's sideways (shoulder) offset.
- **Position:** the eye point from `vr/first_person.cpp`: the character's pose position + `first_person_eye_height` (1.65 m) up + `first_person_eye_forward` (0.15 m) along the view's horizontal forward. The orbit's placement doesn't run: no boom offset (`+0x700`), no height smoothing (`+0x7c4`), no aim sway (it would move the view without the head moving).
- **VR: no camera pitch.** While the HMD is in use (`render_size::hmd_in_use()`: session VISIBLE/FOCUSED), both views ignore pitch input, hold the normalized pitch at rest (0.5) so gameplay reading it sees neutral, and keep the view level; the head alone pitches the view. The orbit's camera-initiated pitch (realignment, the actor mode's blend toward its aim target) is held too. Yaw input stays: the mouse, a gamepad's look stick, and the controllers' snap turn (below). Without an HMD, input works as stock.
- **Snap turn** (2026-12-23, built, not live-verified): the controllers' `turn` command (`vr/controls`) pushed past 0.7 turns the view's yaw (`+0x618`) once by `snap_turn_deg` (conf, default 45), re-armed under 0.3, and dropped while the base mode's controls don't see both look-turn ids (0xd, 0xe; the interaction stage's mask rule), so cutscenes and disabled input don't turn. Taken in the first-person view with the look input, so the HMD offset rides on the turned base and the body follows the view (facing, [full_body.md](full_body.md#placement-slice--temporary)). Right is the smaller yaw (the rotation is `RotationY(yaw+π)` in a right-handed world with +X to the left; derived, live check). The turn pivots about the character's origin, the `LOCAL` recentre point, so a player standing off it sweeps sideways by their offset; pivoting about the head is the room-scale track ([full_body.md](full_body.md#open)).
- **No look assist** (2026-12-22, built, not live-verified): the look is the player's alone. First person hands `CamHuman_ComputeLookDeltas` no lock target (0, the stock input when nothing is locked), so the friction, the acceleration damping and the yaw pull toward the target don't run ([reverse_engineering/camera_classes.md](reverse_engineering/camera_classes.md#camhuman-on-foot)). Target selection is untouched: the aim target `+0x11c`, the grapple / hijack candidate `+0x15c` and the prompts still come from the look direction. Report: `fp: look assist off | frames=… with lock target=… | yaw to target avg … max … deg` (the frames where stock would have assisted, and the yaw offset its pull would have worked against).
- **Obstruction:** off (`+0x4fc = 0`, so `Cam_Update` skips the pull-in and the near-plane clearance), as `CamCar_Update` does in its in-car view.
- The HMD stays layered on top through `g_CameraTable` ([camera.md](camera.md)).
- The character's pose position is at its feet (ground level). The resulting view height is feet + 1.65 m plus the HMD's offset in the OpenXR `LOCAL` space, whose origin is the head position at session start / recentre. No SteamVR height is used. Seated, that puts the eye at about the right height.
- Vehicle, QTE (`script`), NPC-interaction (`script`) and ragdoll cameras keep their own classes, and switching to and from them works (live-verified 2026-11-11 with the earlier hook).
- Report: `fp: window` (frames, character and eye positions).
- Not live-verified in this form yet (2026-12-20); the earlier version overwrote the finished orbit matrix's position (MidHook, then a direct call).

**Body** ([full_body.md](full_body.md#retargeting-built)): with the HMD in use, the character takes the tracked pose, and the camera sits at its eyes (below).

### Camera at the posed eyes

The rendered eye is `base + K · p` ([camera.md](camera.md)): `base` the camera position `first_person_view` writes, `p` the HMD union position in `LOCAL` (the render space, origin at the last recentre), K the base's LOCAL → world rotation (LOCAL x/y/z onto the camera's right/up/back; the base is level in VR). The body is posed in model space from STAGE (floor origin, room setup) through the facing P; STAGE relates to LOCAL by `tracking_in_local` (`xrLocateSpace` of the tracking space in LOCAL, every frame).

- The pose writer takes the HMD from the same union pose the frame's camera-table fill will compose (`camera_table::frame_union`: sampled once per frame, the fill reuses it), carried into STAGE: its height places the eyes, its rotation turns the head.
- The camera then sets `base = W · eye_model + W_pos − K · p` (`camera_table::union_offset`, the fill's own term with the measured row signs). So `base + K · p` is the posed eye: head motion is counted once, by the body; the HMD offset only cancels the part of the base it would add.
- Rotation agrees by the facing rule `W · P = K · Q`: the head bone's world rotation `W · P · q_stage` equals the rendered `K · q_local`.
- The posed eye moves with the head through the body (the HMD height, the HMD-driven head bone, EgoPoser's spine); walking in the room doesn't move it yet (room-scale, OPEN).
- Not posed (no HMD in use, or an error the log names): the stock first-person eye point above. The camera is inside the head mesh until head hiding exists.

**Head hiding:** not implemented. A bone controller that scaled the head down in `OnPose` attached and ran every frame, but the published pose drops scale ([character_pose.md](reverse_engineering/character_pose.md#bone-controllers)), so the head stayed; that controller (our own engine bone controller with a hand-built vtable, attached through `BoneControllerRuntime_AddController`) is in git history as the starting point for the body pose. Hiding needs another way (OPEN).

**The camera's internals (from the reimplementation):** yaw (`+0x618`) and normalized pitch (`+0x61c`) come from the look deltas; in the physics actor's aim mode (actor `+0x2f4`) the yaw turns toward the actor's aim target while there's no yaw input, and the view pitch blends toward it. The pivot is a Bezier over pitch (`+0x718`, three points) in the character's frame, turned by the yaw; the view heading is the pivot's direction from the character, and the view pitch is the direction from the pivot to a second Bezier point (`+0x73c`). The matrix is `RotationX(−pitch)·RotationY(heading+π)` at the pivot, plus a decaying offset (`+0x700`), with the height smoothed (`+0x7c4`) and the aim sway on top. The first-person view is the place for head-driven yaw and body coupling.

## Frame order

`HumanPhysics_FrameStep` (`0x004c984c`) → animation (`0x004c990c`, the bone controllers run synchronously inside it, live-verified) → `CameraTable_FillLoop` (`0x004c993a`) ([character_pose.md](reverse_engineering/character_pose.md#frame-order-game-thread-ingameshellstate_framepipeline)). So placement (step 1) goes into the physics step, the body pose (step 2) into a bone controller, and the camera (step 4) last. The HMD sample used must be the one the frame is rendered with, or the head and body lag the view; the render-side per-eye delta absorbs a residual, but only the rendered view's, not the body's.

## OPEN

- **Head offset policy.** Without the body (no HMD pose), the HMD's `LOCAL` offset is relative to wherever the last recentre happened. With the body, the camera is at the posed eyes (above), and the room-scale placement is the open part ([full_body.md](full_body.md#open)).
- **Hiding the head.** Bone scale doesn't survive publication. Options: the render side (zero the head bones' rows in the player mesh's `BoneMatrixArray` on the eye passes only; needs the skin-bone → skeleton mapping and the player's records, and keeps the shadow), or a mesh/part-level hide if the character model has separable head parts (unexplored). Moving the head bone away instead would stretch vertices that are partly weighted to the neck.
- **Own body in view.** The first-person view sets its camera's near plane (`+0x5e0`) to 5 cm (`first_person::kNearPlane`); the stock value clipped away the chest and arms, 10–25 cm from the eyes. The camera-table slot doesn't take the camera's near directly: it composes the entry's lens settings through three blend layers (DOF, fov, near/far; `CamSlot_ComposeSettings`, Ghidra plate), and the near/far layer can blend toward a stored record instead of the live camera (live 2026-12-20: it held 0.3 m while the camera asked for 0.05). So the composer is reimplemented (`reimpl/camera/slot_settings.cpp`) and takes the first-person camera's own near past that layer. Not yet live-checked: distant z-fighting (depth precision drops about 4×) and whether the inside of the head shows (hair cards, eyes: back faces of the head mesh are culled). Head hiding stays OPEN (above). Against the depth-precision cost the scene depth is reversed-Z on a float buffer, whose precision is relative and nearly independent of the near plane ([depth_precision.md](depth_precision.md)); not yet seen live.
- **Strafing.** With the stock animation, A/D makes the character turn and walk sideways (the game has no strafe animations). With the pose from the trackers the procedural stepper steps sideways from the velocity ([full_body.md](full_body.md)).
- **Standing height mapping: proportional** (2026-12-20), as a uniform playspace scale. The scale is the character's rest eye height (1.708 m, the reference pose's eyeball bones) over the player's standing eye height (`poser_eye_height`), set when the body's rig is built (`view_rewrite::set_playspace_scale`: the render's HMD world scale). It scales everything tracked: the head's position (the camera-table offset), the eye separation (the per-eye deltas), and in the body the STAGE heights and the pelvis and hands relative to the head ([full_body.md](full_body.md)). A standing player is at the character's eye height, a crouch scales with it, and stereo and motion parallax agree (the world reads 1/scale in size). Scaling the head's position alone was a translation gain against a real eye separation, a cue conflict. 1:1 would put a shorter player's character in a permanent crouch (the leg IK bending the knees) and leave a taller one's feet off the ground.
- **Movement** (mapped statically, [human_physics.md](reverse_engineering/human_physics.md)): the per-id semantics of `HumanPhysics_ApplyCommand`; the player's stock crouch and the stance indices 2–6; how the displacement is injected into `HumanPhysics_IntegrateProxy` (velocity field, substep split). The look stick lands in `CamHuman`'s own input fields ([camera_classes.md](reverse_engineering/camera_classes.md#camhuman-on-foot)).
- **Heading:** whether body facing follows the head yaw (dead zone) or the stick, and what gameplay "camera heading" (`Player.GetCameraXZHeading`, aim) should follow.
- **Aim** ([player_input.md](reverse_engineering/player_input.md#aim-ray)). The stock aim ray is cast from the `g_CameraTable` slot through the reticle, so in first person it follows the HMD camera, one frame late, and the reticle belongs at the view centre. Shooting in first person is not tested yet.
  - With a VR gun in hand the reimplemented `Player_UpdateAimRay` casts from the active gun's muzzle along its barrel (built 2026-12-22, [weapons.md](weapons.md#aim-ray)); empty-handed it stays the head ray.
  - The shot leaves the muzzle hardpoint toward the weapon's aim point, gated and clamped by `MaxAimAngle` around the barrel; no aim assist on the shot, and none on the look in first person (above) ([weapon_fire.md](reverse_engineering/weapon_fire.md), VR plan in [weapons.md](weapons.md)).
- **Mode coverage:** vehicles, turrets, binoculars and script shots keep their own classes; decide which get first-person variants, and how seated/standing work in a vehicle seat.
- Near-camera fade/hide logic for the player model, if any.
