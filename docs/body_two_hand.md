# Two-handed grip pose

The body's pose for a gun held in two hands, in the arm step of the body solve ([body_retarget.md](body_retarget.md)): `body_retarget::TwoHand`, `two_hand_aim`, `support_palm_in_gun`, model space. The grip itself (which hand holds, the grab point): [weapons.md](weapons.md). The gun frame is the main palm helper's (hardpoint `FA761573` / `F450ED0D`, identity attach, [weapon_attachment.md](reverse_engineering/weapon_attachment.md)); palm = hand bone · the palm's reference local.

- **Main hand:** its grip (the palm helper where the main grip alone puts it) stays; the gun turns about it until the grab point (weapon space, unscaled: the gun is world-sized) lies on the line from the grip to the support hand's *tracked* palm (its palm helper where its own grip puts it), the gun's up the main grip's up projected across that line (the controller's roll). The hand bone's rotation = that gun frame · palm reference⁻¹, its target = grip − rotation · palm offset; then the main arm's IK. The engine's attachment pass carries the gun along and the barrel aim (`Weapon_UpdateFire`, the muzzle's forward) fires along it. Pivoting at the grip, not the wrist, keeps the gun from swinging by the palm's 10 cm offset.
- **Support hand:** pinned to the grab point on the gun as posed (after the main IK), rotated by `support_palm_in_gun`: palm up under the barrel, forearm forward and across, `kSupportYawDeg` 35° off the barrel (the right hand the left's mirror, S·L·S); then its IK. The fingers keep their reference pose (no grip curl).
- **The grab point, not the barrel line,** is put on the hand line, so the support hand sits where the real one is: segment grab points lie on grip → muzzle, ~9° above a rifle's +Z; an off-hand point (a foregrip below the bore) works the same way.
- **Blend:** `vr/full_body.cpp` ramps the weight over `kTwoHandBlendS` 0.12 s in and out (rotation slerped, targets lerped), only while both controllers are located this frame; a grip by the other hand or on another gun waits until the last one blended out.
- **Log** (every 10 s while applied): `body: two-hand grip frames … (blending …) | main-hand aim correction avg … max … deg | support pin from its tracked palm avg … max … cm | support hand err after IK max … cm` (the correction: the main palm's rotation away from its single-hand one; the pin: how far the support hand is pulled from its controller).

## OPEN

- Live check: the support hand's rotation and the fingers on the barrel, the blend.
