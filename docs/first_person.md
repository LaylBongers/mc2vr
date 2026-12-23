# First person (OPEN)

The VR first-person mode: the player's real head is the camera, and the character's body is posed from the HMD and controllers ([full_body.md](full_body.md)). It is the HMD mode; without an HMD the camera falls back to a fixed eye point.

Notes: [first_person_camera.md](first_person_camera.md) (the camera: CamHuman's first-person view, snap turn, the eyes at the posed body), [room_scale.md](room_scale.md) (placement of the character in the room, planned), [vr_play_practice.md](vr_play_practice.md) (VR comfort and play practice from published sources). Input: [input_injection.md](input_injection.md). Game side: [reverse_engineering/camera_classes.md](reverse_engineering/camera_classes.md), [reverse_engineering/character_pose.md](reverse_engineering/character_pose.md), [reverse_engineering/human_physics.md](reverse_engineering/human_physics.md), [reverse_engineering/player_input.md](reverse_engineering/player_input.md).

## Frame order

`HumanPhysics_FrameStep` (`0x004c984c`) → animation (`0x004c990c`; the bone controllers run synchronously inside it) → `CameraTable_FillLoop` (`0x004c993a`) ([character_pose.md](reverse_engineering/character_pose.md#frame-order-game-thread-ingameshellstate_framepipeline)). So character placement goes into the physics step, the body pose into a bone controller, and the camera last. The HMD sample used must be the one the frame is rendered with, or the head and body lag the view; the render-side per-eye delta absorbs a residual, but only the rendered view's, not the body's.

## Strafing

The game has no strafe animations: with the stock animation A/D turns the character and walks sideways. With the tracked pose the gait steps sideways from the velocity ([body_gait.md](body_gait.md)).

## OPEN

- **Room-scale placement** ([room_scale.md](room_scale.md)): walking in the room doesn't move the character yet; the snap turn pivots about the recentre point rather than the head.
- **Heading:** whether the body facing follows the head yaw (dead zone) or the stick, and what gameplay "camera heading" (`Player.GetCameraXZHeading`, aim) should follow.
- **Aim** ([reverse_engineering/player_input.md](reverse_engineering/player_input.md#aim-ray)): empty-handed, the aim ray is the head ray from the HMD camera, one frame late, with the reticle at the view centre. With a VR gun in hand it's the gun's barrel ([weapons.md](weapons.md#aim-ray)); the shot leaves the muzzle toward the aim point, clamped by `MaxAimAngle`, with no aim assist ([reverse_engineering/weapon_fire.md](reverse_engineering/weapon_fire.md)).
- **Movement** ([reverse_engineering/human_physics.md](reverse_engineering/human_physics.md)): the player's stock crouch and the stance indices 2–6; how a room-scale displacement would enter `HumanPhysics_IntegrateProxy` (velocity field, substep split).
- **Mode coverage:** vehicles, turrets, binoculars and script shots keep their own camera classes; which get first-person variants, and how seated and standing play work in a vehicle seat.
- **Seated play:** a `play_mode=standing|seated` conf key and the seated eye origin ([vr_play_practice.md](vr_play_practice.md)).
- Near-camera fade or hide logic for the player model, if any.
