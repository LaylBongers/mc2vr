# First person in vehicles (OPEN)

The first-person view carried into vehicle seats, then motion-controller steering. Implemented for CamCar seats (cars, boats, bikes) and the transitions, 2026-12-23, not live-verified yet: `reimpl/camera/cam_car_update.cpp`, `vr/seat_view.cpp`, `vr/view_fade.cpp`. Part of [first_person.md](first_person.md). Game side: [reverse_engineering/camera_classes.md](reverse_engineering/camera_classes.md#vehicle-camera-presets) (which camera a seat gets, CamCar's in-car view, the switch blend, CamTurret), [reverse_engineering/vehicle_occupancy.md](reverse_engineering/vehicle_occupancy.md) (enter/seat/exit timeline, the seat, its flags and frame).

## Scope (decided 2026-12-23)

- **First person:** every seat whose occupant can see out: cars, boats, bikes (CamCar), open-air turrets, including those on tanks (CamTurret).
- **Third person (stock camera), temporarily:** seats whose interior is opaque and hides the player. The game marks exactly these: `SeatParameters.bIsRiderInvisible` (bit 7 of the row's flag dword) is set on 80 of 393 seats: every tank driver, the APC/LAV/M2A3/WZ551/ZBD2000 drivers and passengers, the enclosed LAV/M2A3/WZ551 gunners, the destroyer's guns, a few helicopter cabins. The open-air gunners, including the tanks' (`Tank Default (Gunner)`), don't have it. So the seat's own flag decides, not a mod table (the camera class can't: the LAV driver has a car preset).
- **Helicopters:** third person for now (CamHeli is a chase camera); first-person heli controls are wanted later.

## The view (as the engine's own in-car view)

- CamCar already splits an in-car view from its orbit; `CamCar_Update` is reimplemented ([reimpl.md](reimpl.md)) and, for a first-person seat (seated, not `bIsRiderInvisible`, first person on), shows the seat view instead of either (`seat_view::seat_camera`). The toggle request is consumed without leaving it; look-back (R3) is dropped (the head turns instead). Other seats run the stock camera.
- **Eye:** not the preset's `FirstPersonOffset` (a centre-line hood camera). The seat frame is the rider's root: the seat hardpoint's world frame (identity attach), composed at camera time from the vehicle and the link's hardpoint (`Object_GetHardpointWorldMatrix` of the rider's `RuntimePhysicalLink` record to the vehicle, times its local pose), since the attach pass runs after the camera. Without such a link, the rider's own root (one frame behind). The seat eye is that frame times the seated pelvis plus the reference pose's pelvis → eyes (model space): the seated hips with an upright torso, the same anchor the seated body will use (pelvis from the seat animation, the spine up to the player's head). The head and torso of the seat animations (steering, the get-in's lean) don't move it; only the hips are read (the body controller's `OnPose` reports them while the character is a rider; `full_body` never poses a rider). Not the animated eyes: live (2026-12-23) the head was still 22 cm toward the door 0.2 s after the seat moment and settled by 2 s, and the steering poses move it ±10 cm. The cut waits in black until the pelvis moves < 1.5 mm/frame for 12 frames (at most 1.5 s). Not chosen: decoding the seated clips offline into a per-clip eye table (deterministic, a sizable Havok RE job), or a measured table per animation class and seat. The seat frame itself matched the rider's root exactly (0.0 cm, the axes to 1e-4). Not the animated head per frame: the seat animation's head motion would move the view without the player's head.
- **No switch blend:** the engine blends a camera swap over 2 s (human ↔ car), but its own first-person view never blends: it cuts out of it and cancels a blend into it. Every VR first-person view (on foot, seat) does the same: no pose blend across the transitions. CamHuman's first-person view cancels it too, so the exit cuts.
- **Rotation:** vehicle-locked, without the preset's pitch (the head pitches). A level-horizon option only if bumps prove uncomfortable.
- Obstruction off, near plane 5 cm through `CamSlot_ComposeSettings`, as on foot ([first_person_camera.md](first_person_camera.md)).

## Seated baseline

- At the seat moment (the base mode becomes PlayerModeVehicle: `Vehicle_AttachToSeat` has run, after the get-in animation, the hijack QTE, or an immediate enter), the player's horizontal STAGE position and torso yaw are recorded (the torso's, so a player looking sideways while getting in still faces forward). The height isn't recorded: it's the calibrated standing eye height (`player_eye_height`: the poser, the camera's playspace scale and the body use it too). So the head's offset is h = (x − x₀, y − eye height, z − z₀) in the yaw₀ frame, scaled by the playspace scale k, and the rendered eye = seat eye + K_vehicle · k · h. Standing straight puts the eyes on the seat's eyes wherever the player stands and faces; leaning and crouching move them by the real amount, independent of the posture at the seat moment. Kept in STAGE and mapped through the current `tracking_in_local`, so a runtime recentre of LOCAL doesn't move the seat view. The torso heading is EgoPoser's chest joint (from the newest served body), else the HMD's heading.
- The seat eye is the seated character's rest eye in the seat, so it corresponds to the player standing straight. A player really sitting (planned `play_mode=seated`, [full_body.md](full_body.md#open)) would take the seated eye height instead.
- On exit the on-foot mapping returns (LOCAL as before).

## Transition

Freeze, implemented; `vehicle_transition=freeze|ride|ride_vignette` once ride exists (the eye follows the animated head into the seat: artificial translation and a ~90° turn, the worst case for comfort; with or without a vignette).

- **Freeze:** from the enter request (the rider's row exists and the body stops posing, possibly a frame before VehicleEnter, whose on-foot frame would show the fallback eye), the camera base stays world-fixed at the last one shown (the head still tracks; zero artificial motion), and the stock enter animation plays: the character walks out of the view and climbs in. At the seat moment a fade (0.2 s) to black; once the seated pose has settled, the seat is taken (eye, baseline), the view cuts to the seat, and fades in (0.25 s).
- **Where:** the freeze replaces the base at the camera-table fill (`camera_table::on_entry_filled` → `seat_view::on_entry_base`, slot 0, before the HMD compose), so it holds for any camera class (the vehicle's, the exit's on-foot one, ragdoll). The hijack QTE's `script` camera is never frozen. The fade (`vr/view_fade`) is a black quad over each eye image after the HUD panel.
- **State machine** (`seat_view::poll`, once per frame): on foot → entering (VehicleEnter: freeze) → to seat (a new PlayerModeVehicle: fade out) → seated (cut, fade in) → exiting (back to OnFoot: freeze, fade out; cut once `Rider_GetSeat` is 0 and the base mode is OnFoot). A seat change (another PlayerModeVehicle) goes through to seat again; an enter that ends without a seat goes through exiting. Black is held 3 polls on each side of a cut (the VP uploaded in a frame is the previous fill's); a transition waiting 5 s in black ends anyway (`seat: ERROR … still pending`).

- Exit: fade out at the exit start (the base mode returns to OnFoot while the rider is still seated: the get-out animation plays under the on-foot camera), up again once `Rider_GetSeat` is 0 (detached). Bail-outs and immediate exits do both in one frame, and a bail-out may pass through the ragdoll camera first.
- Seat changes (0xa → 0xb): the old seat's camera stays through the move; fade at the new Vehicle mode, re-take the seat eye and baseline.
- The fade module is generic; the wall fade will use it too ([vr_play_practice.md](vr_play_practice.md)).

## Logs

- `seat: <phase> -> <phase> (<why>; seat …, frame …)` on every transition; `seat: freeze at base y … (the fill before: …)`; `seat: taken seat … flags … (first person | rider invisible: stock camera) eye model (…) = pelvis (…) + upright (…) [animated eyes (…)] after … s in black (settled | NOT settled) | baseline valid|none standing (…) head now y … (… from standing) forward (…) from torso|head` at each cut; every 2 s while seated `seat: frame check | rider root - seat frame (…) cm, forward dot … up dot … | pelvis now (…), its eye - the seat eye (…) cm | animated eyes - seat eye (…) cm` (the seat's axes; the rider's root is one frame behind, so only meaningful at rest); `seat: ERROR no animated eye sample …` (a fallback eye (0, 0.8, 0.05) in the seat frame).
- Every 10 s while not on foot: `seat: window phase … | seat view frames … (from the rider's root …, no seat frame …) | frozen fills … (script camera kept …) | cuts … timeouts … fallback eyes … no baseline … | fade …`; `fade: window draws=… failures=…`.

## Seated body (after the camera)

- Pelvis and legs from the game's seat animation; the spine solved from that pelvis to the eye target, the arms by the existing two-bone IK to the grips ([body_retarget.md](body_retarget.md)); EgoPoser seeds only the upper body's free degrees (its lower body has nothing to say about a seat). Then hands on the wheel, and steering from them.

## OPEN

- **Live 2026-12-23:** the freeze (after a fix: the compose had rewritten the frozen base with the live rows), the seat view following the car, the standing height. The eye 22 cm left (sampled before the get-in settled: now the settled pelvis + upright torso) and a jump up at the freeze (now frozen from the enter request). Still to check: both fixes, how long the cut waits; the interiors from the seat; the enter/exit timings against the fade; the exit's cut (no 2 s swoop); bail-out (the fade comes up on the ragdoll camera, stock); the hijack QTE unfrozen.
- **Turrets next:** open-air gunner seats are still the stock CamTurret.
- **Re-baseline on request** while seated (no mod recentre command exists yet).
- **Tilted base:** the eye / HMD-offset composition has only run with a level camera base ([camera.md](camera.md)).
- **Head hiding:** seated, the animated head is where the eyes go ([first_person_camera.md](first_person_camera.md#open)).
- **Turrets (design):** the gun follows the camera (the aim ray from the camera slot → `Weapon_SetAimPoint`), and `Player_UpdateAimRay` is already ours. So the first-person gunner's view is the seat frame like a car, and the aim is a ray we choose (head, or later a controller); CamTurret's clamped world yaw/pitch become the aim limits. What turns the turret mesh, and whether the gunner's seat hardpoint rides on it: not traced.
- **Speed fov** (CamCar slot 19): whether it reaches culling or LOD in VR.
