# VR play practice

Published VR comfort and play practice that the first-person mode is measured against ([first_person.md](first_person.md)). Sources: Meta's [seven design decisions](https://developers.meta.com/horizon/resources/seven-design-decisions/) and [modern VR design patterns](https://developers.meta.com/horizon/blog/lessons-from-the-frontlines-modern-vr-design-patterns/), the Road to VR [comfort-settings checklist](https://roadtovr.com/vr-comfort-settings-checklist-glossary-developers-players/), [IEEE VR 2018 on head–wall collisions](https://doi.ieeecomputersociety.org/10.1109/VR.2018.8446221), Godot's [room-scale XR](https://docs.godotengine.org/en/stable/tutorials/xr/xr_room_scale.html). Practice from VR bodies and mods is marked as convention.

- **Seated and standing:** about half of players sit, and switching mid-session is common.
  - Standing uses a floor origin: the real head height counts, and the body is fitted to it.
  - Seated uses an eye origin: the virtual eye height is set, and the floor is lost.
- **Recentre and height recalibration** on request, prompted when the posture changes: calibrating seated and playing standing is off.
- **Crouch:** real crouch and lean are continuous, from the measured head drop below the standing height. An artificial crouch input serves seated play and accessibility, so a physical crouch is never required.
- **Walls:** the camera always is the HMD; the body is what collides. When the head enters geometry the view fades to black by penetration depth (fully black where the polygon could be seen through), and locomotion shortcuts are blocked while faded. A slightly thicker head and body volume keeps the fade rare.
- **Turning and locomotion:** snap turn (30–45°) as the comfort default, smooth turn as an option; movement at fixed velocity (no acceleration); an optional vignette; one Comfort vs Immersive preset over individual knobs.
- **Body** (convention): the head and eyes follow the player; body yaw follows the head with a dead zone, then turns smoothly toward it. Waist-rooted spine IK alone can't crouch under things. Incorrect arms read worse than no arms.
