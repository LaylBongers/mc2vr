# Body feet: the stepper

Where each ankle stands and how the foot points and rolls: `vr/foot_plant.cpp`, called by the solve's leg step ([body_placement.md](body_placement.md)); its state (`body_retarget::Plant`) lives per character in `vr/full_body.cpp`. Moving faster than a walk's start, the gait cycle decides when the feet step and where they land ([body_gait.md](body_gait.md)); everything else here holds in both modes.

- **EgoPoser's legs don't enter** except as the knee hint. EgoPoser sees only the head and hands; its legs are a learned guess, and its errors are contact errors: an absolute foot height 3–9 cm above its floor on exact inputs (most when looking down), ankles drifting against the pelvis while standing (up to 0.31 m/s). Planting from those signals needs thresholds above that noise, which miss real stance shifts.
- **Rest stance.** Each ankle's rest spot is under its hip joint across (the Thigh bone's reference offset from the Root) and at the reference Foot bone's place fore and aft, under the placed Root, turned by the pelvis's yaw, on the ground. The reference pose is a bind pose with the legs spread: its ankle positions read wide.
- **Velocity.** The Root's horizontal world velocity, smoothed over 0.1 s: walking in the room, the stick and turns all move it. A jump of over 1.5 m in a frame (a teleport) re-plants both feet.
- **Planted.** The ankle is locked at a world position on the ground (bone 0's height plus the rest ankle height), at a locked world yaw. Model space follows the character's world transform (`Inputs::world_q/t`).
- **Rolling (the foot's two rockers).** A planted foot the leg can't reach rolls toward the hip by the smallest angle that brings the ankle into reach: behind the hip (along the foot) it lifts its heel about the toe joint (the toe-off), up to 45°, the toes staying on the floor; ahead of the hip it lifts its toes about the heel's contact (on the ground behind the ankle by 0.35 of the toe joint's horizontal distance; the skeleton has no heel bone), up to 25°, the toes following the foot. With the eyes pinned at standing height and the legs straight, a flat foot can't stand ahead of or behind the hip: rolling is where a stride comes from. A foot ahead of the hip lifting its heel moves its ankle away from the hip.
- **The stepper's triggers** (standing, shuffling, turning on the spot; a planted foot):
  - out of reach even rolled to the most: steps at once, regardless of the other foot (the leg would drag it), when the spot is at least 2 cm closer to the hip than the foot; with the legs short of the ground even under the hip the feet stay on their toes;
  - farther than 0.15 × the leg (about 13 cm) from its spot, horizontally, half that moving (over 0.2 m/s); moving, the component trailing behind the spot along the motion doesn't count;
  - turned more than 40° from the pelvis's yaw (a snap turn is 30–45°).

  Distance and turn steps go one foot at a time, the more urgent first, and only while the other foot stands.
- **The spot** is the rest spot led by the velocity over half a step (at most 0.35 × the leg), pulled toward the hip until the leg reaches it (0.97 of the reach). Standing, the legs are at full reach, so the spot is nearly under the hip. A step goes to the spot even when the leg can't reach the ground there: under the hip is the nearest the foot can be, and a foot left behind drags.
- **A step** moves the ankle from its lock (its roll fading out) to the live spot along a smoothstep, in an arc of half the step's length (2 cm to 0.1 × the leg), turning to the pelvis's yaw, then plants there; 0.35 s.
- **Landing contact.** Late in a swing the foot rolls up to 8° toward the side facing its motion (forward: toes up, heel first; backward: heel up, forefoot first; sideways: flat), flat at contact.
- **Crossing.** A landing stays 5 cm on its own side of the other foot, across the pelvis's facing.
- **Knees.** The knee's yaw is halfway between the pelvis's and the foot's, pulled toward EgoPoser's knee swivel (carried onto our hip → foot target axis, as the yaw of that knee direction, [body_ego_features.md](body_ego_features.md)) by half their difference, clamped to 40°; a straight EgoPoser leg gives no pull.
- **Reset:** a new character, or more than 0.5 s without a solve: both feet plant at their rest spots.

## Log

Every 10 s: `body: feet planted/step frames L …/… (steps distance … turn … reach … gait …) R … | planted slide L avg … max … R … mm | pelvis speed avg … max … m/s | knee hint L avg … max … R … deg`. The slide is a flat planted ankle's horizontal motion in the world between frames (0 by construction while reachable); the steps are counted by why they began; the knee hint is how far EgoPoser's knee turned the knee yaw from its default.
