# Explosives: grenades, C4, mines

The Type-1 (secondary) inventory items and how a throw, a placement and a detonation run. Static + from the TDB, 2026-12-26; plates: `Inventory_SwitchSecondary`, `Inventory_SpawnHeldProjectile`, `Player_ComputeThrowVelocity`, `Weapon_FireShot_Body`, `Weapon_ReleaseTrigger`, `Human_OnActionStateChange`, `Human_HandleInventoryMessage`, `Player_DetonateWhileAirborne`, `Inventory_EquipTemporaryWeapon`, `Inventory_PickNextPrimary`, `Weapon_SetAimDir`, `PhysicsMsg_QueueVelocity`, `WeaponThrown_RegisterFields`, `WeaponTrigger_RegisterFields`, `TriggerEventQueue_Post`, `TriggerEvent_Dispatch`, `Projectile_FireTimerResponse`. State and event names: recovered by hash from strings in vz.wad ([engine_naming.md](engine_naming.md)). Inventory model: [weapon_inventory.md](weapon_inventory.md). Airstrike designators (thrown too, but Type 0): [support_items.md](support_items.md).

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
- The models are small one-piece hand props (the grenade 7 cm wide), fit to show on a belt. The projectiles reuse them (the grenade projectile model has the grenade node plus hardpoints `CFCF6A33` / `5AC24712`, toggled at spawn and release: presumably pin / lever; C4 has them too).
- **Every WeaponThrown row has `bLeftHanded`** (field hash `0xd0b65ed6`, the name recovered by hash): the stock throw is off-handed.
- **A stack is one object:** one weapon object per type in the inventory; the count is its reserve (RuntimeWeapon `+0x24`, max WeaponThrown MaxAmmoReserve; −1 or the InfiniteAmmo relation = infinite). Each throw spawns a projectile from AmmoTemplate and decrements the reserve. Pickups add to it (C4 crates: Pickup AmmoValue 6).
- RuntimeWeapon class (`+0x26 & 3`): 0 gun, 1 thrown (WeaponThrown), 2 **trigger** (WeaponTrigger, the detonator; not "placed").

## The throw (player, LB)

1. **Selection:** inv `+4` is the selected secondary, cycled by `Inventory_SwitchSecondary` (below). It's only a selection: `Inventory_PutInHand` skips the hand attach for TYPE 1, so the object stays where it is (hidden in stock).
2. **LB press** (`ControllerPlayer_UpdateOnFoot` LB block): `Weapon_CanFire`, then `Weapon_PullTrigger(inv +4)` (inv `+0x20` = the grenade, trigger bit). **The pull requests the action state itself** (native `0x024e6a10`, thrown branch: refused while rw `+0x2c & 1`; `EventQueue12_Post {owner, GrabGrenade}`, `AIGrabGrenade` with bAlt, `0x9332feb1` when `FUN_006cdab0`; trigger branch: `TriggerDetonator` `0x0798a42d`). The states follow: `GrabGrenade` → `HoldGrenade` → `ThrowGrenadeIdle` / `ThrowGrenadeRun` (AI: `AIGrabGrenade`, `AIHoldGrenade`, `AIThrowGrenade`).
3. **Animation event `createexplosiveprop`** (`0x6ccca67d`, a key in 24 Animation files, delivered to `Human_HandleInventoryMessage`) → `Inventory_SpawnHeldProjectile(human)`: reserve −1, spawn AmmoTemplate, link it (`RuntimePhysicalLink`, identity pose) to the **left palm** `FA761573` (`bLeftHanded`; else the right palm `F450ED0D`), physics out of the world, inv **`+0x1c` = the held projectile**. The grenade seen in hand is this projectile; its fuse (TriggerOnTimer) runs from now (cooking; a fuse that fires in hand clears inv `+0x1c`, `Projectile_FireTimerResponse`). It also adds the projectile to the **projectile-owner relation** `g_Rel_ProjectileOwner` (`0x00df8290`): parent = the projectile, child = `0xCAF30DA8` (every thrown projectile alike), record = the thrower.
4. **LB release:** `Player_ComputeThrowVelocity` (EAX = weapon, ECX = out dir, cdecl(player, &speed): pitch = asin(aim.y) from player `+0x13c`, the direction re-pitched to pitch + ThrowAngle clamped ±90°, speed a smoothstep on the aim pitch between the three pitch/velocity pairs, ÷7 unless player `+0` = 1, which `Player_Init` sets) → `Weapon_SetAimDir(dir)` (EAX = weapon, ESI = dir: rw `+0xc`) and `Weapon_ReleaseTrigger(w, speed)` (thrown: rw `+0x28` = speed; `Weapon_BeginThrowAnim` when rw `+0x2c & 2`, which sets `+0x2c` bit 0; busy kept while bit 0). rw `+0x2c`: 1 = throw animation started, 2 = projectile spawned.
5. **Animation event `releasegrenade`** (`0xd052ab6a`, 42 Animation files; casing guessed, the data's events are lower case) or `Weapon_FireShot` from the fire update → the thrown release (`Weapon_FireShot_Body`):
   - unlink inv `+0x1c`, actor SetTransform + AddToWorld at its current (hand) pose;
   - `RuntimeProjectileThrown` (store `0x017bde38`) of the projectile = WeaponThrown GravityScale;
   - **release point fix-up:** if the projectile lies behind the thrower along the throw direction (horizontal plane: dot(throw dir, thrower − projectile) > 0), it's moved forward by twice that distance (mirrored in front), `SceneObject_SetPose`;
   - show `CFCF6A33`, hide `5AC24712`;
   - `PhysicsMsg_QueueVelocity` twice: `{proj, speed, dir, 0}` → SetLinearVelocity(speed · dir) (speed < 0: `{1, (0, −1, 0)}`, a drop), then `{proj, −15, (1, 0, 0), 1}` → SetAngularVelocity (spin); applied in the next `PhysicsActor_DispatchMessages`;
   - inv `+0x1c` = 0; a temporary weapon in inv `+0` is removed (designators).
6. **Entering the throw state** (`Human_OnActionStateChange`, `ThrowGrenadeIdle` / `Run` / `AIThrowGrenade` from a non-throw state): rw `+0x2c &= ~3`; a WeaponThrown `TriggerTemplate` → inv `+0x20` = 0 and `Inventory_EquipTemporaryWeapon(TriggerTemplate, 0, 0, bKeep 1, bPull 0)` (C4 → the detonator, below). For AI owners (`FUN_006cda20` false) `FUN_00519680` lets an interrupted throw's grenade go.
7. **Airborne detonation, no airborne throw:** `Player_DetonateWhileAirborne` (formerly read as an airborne throw) acts only on a class-2 secondary (the detonator) with LB pressed in `Jump`, `JumpTakeoffMoving` / `Stationary`, `JumpLandMoving` / `Stationary` and `Fall`: `Weapon_PullTrigger`, the trigger branch of the release, `Weapon_ReleaseTrigger(det, −1)`, inv `+0x20` = 0, in one frame. The engine's instant detonation sequence.

**The VR throw** (the game's speed, the hand's aim, no momentum) is built on these: [../belt.md](../belt.md#use). The thrown and trigger branches of `Weapon_FireShot` read neither wcomp nor pose, so `Weapon_FireShot(w, rw, 0, 0)` is the release the `releasegrenade` event makes.

**Preview inputs (static):** initial position = the projectile's pose at release (after the fix-up); initial velocity = speed · dir exactly (SetLinearVelocity, no impulse/mass term); spin −15 rad/s about X; gravity = world gravity × GravityScale (1.0 grenade and C4, 2.0 mine; the inventory template's `PhysicsPropertyGravityScaler` 1.5 is on the weapon object, not the projectile); projectile `ControllerVelocity` MaxVelocity 25 m/s (grenade; C4 2.5 / mine 5 with Min = Max: presumably a constant-speed controller, OPEN); `Buoyancy` (water only); `PhysicsPropertyFakeContinuous` TYPE 1; `_PropPhysics` HasRealPhysics 0. Bounces: Havok contact (OPEN).

## C4

- Thrown like a grenade (class 1); the projectile is `Sticky`, fuse 600 s, and has ObjectScript `ScriptName` = C4's EquipmentName hash.
- **Detonator:** entering the throw state (step 6) equips the TriggerTemplate as a **kept temporary secondary**: the C4 Detonator (Equipment TYPE 1) becomes inv `+4`, link flags 2 | 4, the C4 moves to inv `+0x14` (the previous temporary secondary). A later C4 throw with inv `+0x14` set re-equips the existing kept temporaries instead of spawning another.
- **Not removed when its C4 is gone** (static 2026-12-26, not exhaustive: scripts not searched): `TriggerEvent_Dispatch` doesn't touch it, `Projectile_FireTimerResponse` only clears inv `+0x1c` / `+0x20` for a projectile still in hand, `Inventory_RemoveTemporaryWeapon` only handles a temporary in inv `+0`; the detonator leaves only through a switch away after its fire (flag 8). The VR belt treats it as available only while it has targets and switches away otherwise ([../belt.md](../belt.md#the-selection-upkeep)).
- **In the cycle:** `Inventory_SwitchSecondary` rotates inv `+4` / `+0x10` / `+0x14` (a 3-cycle; from a kept link with `+0x10` unlinked it swaps `+0x10` / `+0x14` first), so the detonator takes turns with the grenade and the C4. Unequipping it keeps it (flag 4) until flag 8 is set.
- **Detonation:** LB on the detonator: `Weapon_PullTrigger` requests `TriggerDetonator`; the animation (or `Player_DetonateWhileAirborne`) runs the release, `Weapon_FireShot_Body`'s trigger branch: rw `+0x20` = 0, `TriggerEventQueue_Post({owner (rw +0x18), TriggerName, bBroadcast})`, then `FUN_005a14f0` / `FUN_005a06a0` / `FUN_00648820` on the weapon's `0x017be298` component. `Weapon_ReleaseTrigger` of a trigger weapon sets link flag 8 on a kept link: **the next unequip (a switch away) destroys the detonator.**
- **What the trigger does** (static 2026-12-26, high confidence; the slot `0x024D2FE8` resolved live to the gate `0x00538EE1`):
  - `TriggerEventQueue_Post` (`0x00520b60`, a stolen-instruction function: the gate runs `cmp byte [0x0123d4f8], 0` and jumps back) only queues the 12-byte event (global queue `0x0123c7f8`, 256 entries, one mask bit per subscriber, dropped when full or disabled). Other posters: `Player_DetonateWhileAirborne`, `Human_HandleInventoryMessage` (twice), `FUN_00519680`, `FUN_006f7682`.
  - Next frame `WeaponSystem_FrameUpdate` drains it (`TriggerEventQueue_Read`) into `TriggerEvent_Dispatch` (thunk `0x0051b160` → `0x02501C30`, mutated code in `.securom`, read with `tools/securom_trace.py`): it walks `g_Rel_ProjectileOwner` **by child = TriggerName** (an inlined `RelationIter_Begin`, by-child index `rel +0x50`) and calls `Projectile_FireTimerResponse(projectile)` for **every** row whose thrower = the event's owner (any thrower with bBroadcast): the projectile's TimerResponse fires early, i.e. it explodes (SpawnGuid), runs `OnTimer` and is destroyed.
  - **The C4 Detonator's TriggerName is `0xCAF30DA8`**, the child every thrown projectile gets: the detonator sets off all of the thrower's live thrown projectiles: every C4 and also a grenade still in flight or a placed proximity mine (rows of destroyed objects presumably go with them: not traced). (The Satellite Designator, also a WeaponTrigger, has TriggerName `0x0629F240`: not traced.)
  - **Nothing removes the detonator** on this path, nor checks for C4: with none left the dispatch finds no row and does nothing; the detonator stays selected and fires again on the next press (in stock each press plays `TriggerDetonator` again) until a switch away destroys it (flag 8).

## Selection and the cycle (static 2026-12-26)

- The D-pad (id 3 pressed, ids 1 and 2 neither held nor pressed, `0x0069de9b`) calls `Inventory_SwitchSecondary(human, 0)` (reimplemented, [../reimpl.md](../reimpl.md)): refused while locked or a busy weapon isn't a reloading gun; `Inventory_Unequip(old)` (a TYPE 1 stays put); next = inv `+0x10`, else the picker `Inventory_PickNextPrimary(1, 0, current)` (native `0x02500f50`: the first owned TYPE 1 not in hand and not current); from a kept old link (flag 4) `+0x10` / `+0x14` swap instead unless `+0x10` carries the object label `0xCAF30DA8` (`g_Rel_ObjectLabel` `0x00df7108`, the relation of `LuaObject_AddLabel`); then `+4` ← `+0x10`, `+0x10` ← `+0x14` (or the old one), `+0x14` ← the old one; `Inventory_PutInHand(new)`.
- **Nothing to switch to** (one secondary owned): the old one goes to `+0x10` and the selection becomes empty (`+4` = 0), refused; the next switch selects it again. The stock D-pad with one explosive toggles it.
- **No reserve check anywhere:** the cycle selects empty explosives; LB on one only plays the dry-fire noise (`0x4997b44a`). **An explosive at reserve 0 stays in the inventory and selectable** (nothing in the throw, release or state-change paths removes it). No auto-switch away from an empty one was found statically (OPEN: a script or the HUD might do it).

## Keeping a docked secondary on the belt

`Inventory_SetWeaponVisibility` hides on foot (mode 2) only Type-0 links not in inv `+0` ([weapon_inventory.md](weapon_inventory.md#give-remove-draw-and-holster-paths-static-2026-12-22)). A Type-1 link with `+4` ≠ 0 (a dock) is **shown** on foot and hidden in mode 1 (vehicle seats; shown again on foot); links with `+4` = 0 keep their hidden bit. Stock never docks one.

What places or moves a Type-1 link (static 2026-12-26):
- **Docks it:** `Inventory_AttachToHardpoint` first-free on give (`Inventory_GiveWeapon` / the loadout) and `Inventory_Unequip` paths; `Inventory_AttachToHolster` / `FUN_00666190` keep it at the slot named by link `+4`. With `EquipmentDock` rows on the explosive templates, the stock give path docks them.
- **Doesn't move it:** `Inventory_SwitchSecondary` (`Inventory_Unequip` leaves a TYPE 1 where it is; `Inventory_PutInHand`, native `0x02976000` read in full, skips the hand attach for TYPE 1 and only sets link flag 1); the throw (the projectile is a separate object); `Weapon_AddAmmo` (same-type pickup).
- **Undocks and hides it: `Inventory_EquipWeapon`** (reimplemented: the hand attach with EquipRemote 0 → parent 0, hidden, `+4` = 0). Its TYPE-1 callers: the pickup commit of a new explosive type, and **`EquipmentLink_OnLoaded` re-equipping a link flagged in hand** (the selected secondary has flag 1 from `Inventory_PutInHand`), i.e. every wake/stream-in of the player.
- **Removes it:** `Inventory_DropWeapon`, `DestroyAllWeapons` (scenes, `SetAllWeapons`; re-given through the loadout, docked again).
- So the VR belt's dock rule lives in the placements (`Inventory_AttachToHardpoint`'s holster branch, `Inventory_AttachToHolster`: only the selected, available secondary docks) and is applied at the selection's transitions: the reimplemented `Inventory_EquipWeapon` (a TYPE 1 with no EquipRemote is placed instead of the parent-0 attach) and `Inventory_SwitchSecondary` (the old one off the dock, the new one on). Built (2026-12-26): [../belt.md](../belt.md#engine-side-reimplweaponsinventory_secondaryhpp).

## OPEN

- `thunk_FUN_02569090`, called by `Player_DetonateWhileAirborne` after the release (not by the VR detonation): its role.
- Whether a script or the HUD moves the selection off an empty explosive.
- **World gravity and the integrator:** who reads `RuntimeProjectileThrown` (no direct reference in the image: presumably a system iterating the store) and the Havok world gravity value; whether `ControllerVelocity` clamps the thrown speed (13–16 m/s, under the grenade's 25). A short live log of a projectile's positions after release would fit g · scale and any drag.
- How the Proximity Mine arms; whether `Weapon_PullTrigger` plays the windup or the state machine does (bCook).
