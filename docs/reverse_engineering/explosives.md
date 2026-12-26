# Explosives: grenades, C4, mines

The Type-1 (secondary) inventory items and how a throw, a placement and a detonation run. Static + from the TDB, 2026-12-26; plates: `Inventory_SwitchSecondary`, `Inventory_SpawnHeldProjectile`, `Player_ComputeThrowVelocity`, `Weapon_FireShot_Body`, `Weapon_ReleaseTrigger`, `Human_OnActionStateChange`, `Human_HandleInventoryMessage`, `Player_ThrowWhileAirborne`, `PhysicsMsg_QueueVelocity`, `WeaponThrown_RegisterFields`, `WeaponTrigger_RegisterFields`. State and event names: recovered by hash from strings in vz.wad ([engine_naming.md](engine_naming.md)). Inventory model: [weapon_inventory.md](weapon_inventory.md). Airstrike designators (thrown too, but Type 0): [support_items.md](support_items.md).

## Templates (TDB)

Every `Equipment` row with TYPE 1 (`tools/tdb_dump.py … dump Equipment`):

| template | model (Q3) | WeaponThrown | ammo template |
|---|---|---|---|
| Grenade `80002331` | `0847080C`, 1 node, 7 × 13 cm | reserve 9, 9/13/16 m/s at −45/0/45°, ThrowAngle 20, bCook | Grenade Projectile `80002332` (fuse TriggerOnTimer 3 s) |
| Grenade (AI) `80008A0B` | the same | the same | `80008A0A` (fuse 5 s) |
| C4 `80005FD3` | `849972EE`, 21 × 29 cm | reserve 5, 6.5 m/s, TriggerTemplate = C4 Detonator | C4 Projectile `80005FD4` (`Sticky`, fuse 600 s) |
| Proximity Mine `80006EA2` | `578A0D82` | reserve 10, 18 m/s, gravity 2 | `80006EA1` |
| C4 Detonator `80005FD5` | `D3B23E7E`, 25 cm | — (`WeaponTrigger` {TriggerName = C4's EquipmentName, bBroadcast 0}) | — |
| Secondary Equipment `80005FD1` | none | — | — (a pickup stub) |

- **No `EquipmentDock` rows on any of them**, and `EquipRemoteHardpoint` = 0. The give path (`Inventory_AttachToHardpoint`, first free) finds no slot: parent 0, hidden ([weapon_attachment.md](weapon_attachment.md#hardpoints)). Confirmed: hidden for lack of docks. (A hand attach would hide them too, but selection doesn't attach them: below.)
- The models are small one-piece hand props (the grenade 7 cm wide), fit to show on a belt. The projectiles reuse them (the grenade projectile model has the grenade node plus records `CFCF6A33` / `5AC24712`, toggled at spawn and release: presumably pin / lever; C4 has them too).
- **Every WeaponThrown row has `bLeftHanded`** (field hash `0xd0b65ed6`, the name recovered by hash): the stock throw is off-handed.
- **A stack is one object:** one weapon object per type in the inventory; the count is its reserve (RuntimeWeapon `+0x24`, max WeaponThrown MaxAmmoReserve; −1 or the InfiniteAmmo relation = infinite). Each throw spawns a projectile from AmmoTemplate and decrements the reserve. Pickups add to it (C4 crates: Pickup AmmoValue 6).
- RuntimeWeapon class (`+0x26 & 3`): 0 gun, 1 thrown (WeaponThrown), 2 **trigger** (WeaponTrigger, the detonator; not "placed").

## The throw (player, LB)

1. **Selection:** inv `+4` is the selected secondary, cycled by `Inventory_SwitchSecondary` (D-pad, `0x0069de9b`). It's only a selection: `Inventory_PutInHand` skips the hand attach for TYPE 1, so the object stays where it is (hidden in stock).
2. **LB press** (`ControllerPlayer_UpdateOnFoot` LB block): `Weapon_CanFire`, then `Weapon_PullTrigger(inv +4)` (inv `+0x20` = the grenade, trigger bit). The action states follow: `GrabGrenade` → `HoldGrenade` → `ThrowGrenadeIdle` / `ThrowGrenadeRun` (AI: `AIGrabGrenade`, `AIHoldGrenade`, `AIThrowGrenade`).
3. **Animation event `createexplosiveprop`** (`0x6ccca67d`, a key in 24 Animation files, delivered to `Human_HandleInventoryMessage`) → `Inventory_SpawnHeldProjectile(human)`: reserve −1, spawn AmmoTemplate, link it (`RuntimePhysicalLink`, identity pose) to the **left palm** `FA761573` (`bLeftHanded`; else the right palm `F450ED0D`), physics out of the world, inv **`+0x1c` = the held projectile**. The grenade seen in hand is this projectile; its fuse (TriggerOnTimer) runs from now (cooking; a fuse that fires in hand clears inv `+0x1c`, `FUN_0051a0a0`).
4. **LB release:** `Player_ComputeThrowVelocity` (aim pitch + ThrowAngle, speed interpolated from the three pitch/velocity pairs) → `Weapon_SetAimDir(dir)` (rw `+0xc`) and `Weapon_ReleaseTrigger(w, speed)` (thrown: rw `+0x28` = speed; `Weapon_BeginThrowAnim` when rw `+0x2c & 2`).
5. **Animation event `releasegrenade`** (`0xd052ab6a`, 42 Animation files; casing guessed, the data's events are lower case) or `Weapon_FireShot` from the fire update → the thrown release (`Weapon_FireShot_Body`):
   - unlink inv `+0x1c`, actor SetTransform + AddToWorld at its current (hand) pose;
   - `RuntimeProjectileThrown` (store `0x017bde38`) of the projectile = WeaponThrown GravityScale;
   - **release point fix-up:** if the projectile lies behind the thrower along the throw direction (horizontal plane: dot(throw dir, thrower − projectile) > 0), it's moved forward by twice that distance (mirrored in front), `SceneObject_SetPose`;
   - show `CFCF6A33`, hide `5AC24712`;
   - `PhysicsMsg_QueueVelocity` twice: `{proj, speed, dir, 0}` → SetLinearVelocity(speed · dir) (speed < 0: `{1, (0, −1, 0)}`, a drop), then `{proj, −15, (1, 0, 0), 1}` → SetAngularVelocity (spin); applied in the next `PhysicsActor_DispatchMessages`;
   - inv `+0x1c` = 0; a temporary weapon in inv `+0` is removed (designators).
6. **Airborne:** in `Jump`, `JumpTakeoffMoving` / `Stationary`, `JumpLandMoving` / `Stationary` and `Fall` no throw animation plays; `Player_ThrowWhileAirborne` pulls, releases and releases the trigger in one frame.

**For a VR throw** (design: the game's speed, the VR hand's aim, a trajectory preview; no momentum): spawn the projectile into the hand with `Inventory_SpawnHeldProjectile` (needs inv `+0x20` = the weapon: `Weapon_PullTrigger` first); at release compute the speed as `Player_ComputeThrowVelocity` does but from the hand's direction (pitch + ThrowAngle, clamped ±90°, speed interpolated between the three pitch/velocity pairs), `Weapon_SetAimDir` + `Weapon_ReleaseTrigger(w, speed)`, then the thrown branch. The release pose is the projectile's linked (hand) pose, subject to the fix-up above.

**Preview inputs (static):** initial position = the projectile's pose at release (after the fix-up); initial velocity = speed · dir exactly (SetLinearVelocity, no impulse/mass term); spin −15 rad/s about X; gravity = world gravity × GravityScale (1.0 grenade and C4, 2.0 mine; the inventory template's `PhysicsPropertyGravityScaler` 1.5 is on the weapon object, not the projectile); projectile `ControllerVelocity` MaxVelocity 25 m/s (grenade; C4 2.5 / mine 5 with Min = Max: presumably a constant-speed controller, OPEN); `Buoyancy` (water only); `PhysicsPropertyFakeContinuous` TYPE 1; `_PropPhysics` HasRealPhysics 0. Bounces: Havok contact (OPEN).

## C4

- Thrown like a grenade (class 1); the projectile is `Sticky`, fuse 600 s, and has ObjectScript `ScriptName` = C4's EquipmentName hash.
- **Detonator:** on the action-state changes after the throw (`Human_OnActionStateChange`, states `0xdbbc44e9` / `0xdfd8fac6` / `0xe65af5d5`) a busy thrown weapon with a WeaponThrown TriggerTemplate gets it equipped as a **temporary weapon** (`Inventory_EquipTemporaryWeapon(TriggerTemplate)`): the C4 Detonator in hand.
- **Detonation:** firing the detonator (class 2) → `Weapon_FireShot_Body` → `0x00520b60` (VM/mutated) with WeaponTrigger `{TriggerName, bBroadcast}`: inferred to message the thrower's objects whose script name matches (the C4 projectiles).

## Keeping a docked secondary on the belt

`Inventory_SetWeaponVisibility` hides on foot (mode 2) only Type-0 links not in inv `+0` ([weapon_inventory.md](weapon_inventory.md#give-remove-draw-and-holster-paths-static-2026-12-22)). A Type-1 link with `+4` ≠ 0 (a dock) is **shown** on foot and hidden in mode 1 (vehicle seats; shown again on foot); links with `+4` = 0 keep their hidden bit. Stock never docks one.

What places or moves a Type-1 link (static 2026-12-26):
- **Docks it:** `Inventory_AttachToHardpoint` first-free on give (`Inventory_GiveWeapon` / the loadout) and `Inventory_Unequip` paths; `Inventory_AttachToHolster` / `FUN_00666190` keep it at the slot named by link `+4`. With `EquipmentDock` rows on the explosive templates, the stock give path docks them.
- **Doesn't move it:** `Inventory_SwitchSecondary` (`Inventory_Unequip` leaves a TYPE 1 where it is; `Inventory_PutInHand`, native `0x02976000` read in full, skips the hand attach for TYPE 1 and only sets link flag 1); the throw (the projectile is a separate object); `Weapon_AddAmmo` (same-type pickup).
- **Undocks and hides it: `Inventory_EquipWeapon`** (reimplemented: the hand attach with EquipRemote 0 → parent 0, hidden, `+4` = 0). Its TYPE-1 callers: the pickup commit of a new explosive type, and **`EquipmentLink_OnLoaded` re-equipping a link flagged in hand** (the selected secondary has flag 1 from `Inventory_PutInHand`), i.e. every wake/stream-in of the player.
- **Removes it:** `Inventory_DropWeapon`, `DestroyAllWeapons` (scenes, `SetAllWeapons`; re-given through the loadout, docked again).
- So the override is one place: in the reimplemented `Inventory_EquipWeapon`, a TYPE 1 with no EquipRemote keeps (or gets, first free) its dock instead of the parent-0 attach. Built (2026-12-26): [../belt.md](../belt.md).

## OPEN

- **Detonation:** `0x00520b60` → `0x025349F0` is a VM entry (`push; call 0x01b950a0`), not yet lazily patched in any logged run (the detonator was never fired): read slot `0x024D2FE8` after one detonation (`debug_vm_dump`), then read its native target.
- **World gravity and the integrator:** who reads `RuntimeProjectileThrown` (no direct reference in the image: presumably a system iterating the store) and the Havok world gravity value; whether `ControllerVelocity` clamps the thrown speed (13–16 m/s, under the grenade's 25). A short live log of a projectile's positions after release would fit g · scale and any drag.
- How the Proximity Mine arms; whether `Weapon_PullTrigger` plays the windup or the state machine does (bCook).
- What happens to an explosive at reserve 0 (stays in the inventory, or is removed).
