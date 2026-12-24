# Camera shake

Camera shake is off while the HMD is in use (`render_size::hmd_in_use`). A shake the player's head didn't make moves the whole world in the headset. Static analysis 2026-12-24; not live-verified yet.

## Game side

Plates: `CamShake_ApplyToPose`, `Cam_HandleEvent`.

- **One write path:** every shake source writes the camera's shake state (`cam+0x80`) only in `Cam_HandleEvent`'s event switch. That covers damage, explosions, `CameraShake` objects (the point-impulse events fade out at 50 m) and weapon fire (`wcomp+0x58`, posted through the broadcast queue, [weapon_fire.md](reverse_engineering/weapon_fire.md)). No Lua binding triggers shake.
- **One apply point:** the shake reaches the pose only in `CamShake_ApplyToPose`, the last call of base `Cam_Update` (`0x0070fef6`), on the output pose. Every camera class goes through it, including the reimplemented `CamHuman_Update` and `CamCar_Update`. The camera-table fill composes the HMD pose onto that output ([camera.md](camera.md)), so before this change the shake reached the headset.

## The change

`hooks::Cam_ApplyShake` replaces the call at `0x0070fef6` (`hooks/reimpl.cpp` `kCallSites`; the original is plaintext and stays callable).

- **HMD off:** it runs the original.
- **HMD in use:** it runs the original on a copy of the pose and drops the copy. The shake state still steps: list entries expire (the list holds 16), the springs settle and the LCG advances. Skipping the call would fill the list, and the stored impulses would jolt the view when the HMD comes off.

## OPEN

- The binocular/sniper camera (class id 4) also gets one-shot look kicks from weapon fire (`CamShake_ScopeRecoilKick`, `cam+0x40c/+0x410`). `CamHuman_ComputeLookDeltas` and `FUN_00715550` add these to the yaw/pitch deltas, so they bypass the apply point. They matter only if VR uses that camera.
- Live verification: get hit and stand near explosions with the HMD on, then take the HMD off.
