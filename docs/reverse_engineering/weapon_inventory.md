# Weapon inventory and pickup

How a human owns weapons, and what the vanilla pickup does. Static, 2026-12-22; per-address detail is on the Ghidra plates (`Inventory_*`, `Human_Pickup*`, `Weapon_SetOwner`). Mod-side use: [../weapons.md](../weapons.md). Attachment: [weapon_attachment.md](weapon_attachment.md). Fire: [weapon_fire.md](weapon_fire.md).

**Slots are lazily patched to native code** ([vm_thunk_patches.md](vm_thunk_patches.md#lazy-patching-live-2026-12-22-debug_weapon_census)). Runtime targets seen live (2026-12-22), all plain in the file image and statically readable:
- `Weapon_AddAmmo` → `0x006bc540`;
- `Object_DestroyPickup` → `0x024e8b70`;
- `Inventory_PickNextPrimary` → `0x02500f50`;
- holster by hardpoint (`0x00526a70`) → `0x025022d0`;
- `FUN_004f32c0` → `0x004e3a68`;
- human → player (`0x006cdd10`) → `0x00675cf0`;
- the `Human_PickupWeapon` prologue → its gate `0x00493591`;
- `Inventory_Unequip` and `Inventory_DetachWeapon` stay at their relocated native code (`0x02974000`, `0x03280000`).

## Model

- **Weapons are world objects that change owner.** A held, holstered or ground weapon is one object. There is no type-plus-ammo record that respawns it.
- **Ownership:** relation `RuntimeEquipmentLink` (`0x00df8510`), one record per human↔weapon pair. `+4` = attachment hardpoint (cleared on holster), `+8` flags: 1 = in hand, 2 = temporary (spawned, e.g. a designator). The weapon side is `Weapon_SetOwner` (RuntimeWeapon `+0x18` owner, `+0x1c` owner entry).
- **`RuntimeInventory`** (`0x017be3d8`, per human):
  - `+0` primary in hand; `+4` secondary in hand (category 1 = explosives, not the second gun);
  - `+0xc` / `+0x10` previous (holstered) primary / secondary; `+0x14` previous temporary secondary;
  - `+0x18` pending pickup; `+0x20` busy weapon; `+0x2c` flags (2 = holster then draw, 4 = switching, 8 = locked).
- **`RuntimeWeapon`** (`0x017bdc08`, per weapon object): `+0x24` reserve and `+0x30` clip (u16); `+0x26 & 3` class (0 gun, 1 thrown, 2 placed). Fire-related fields: [weapon_fire.md](weapon_fire.md).
- **Templates:**
  - `Equipment` (`0x017bbdb8`): `+0` Type (0 primary, 1 secondary), `+4` EquipmentClass, `+8` EquipmentName, hardpoints `+0xc..+0x18` ([weapon_attachment.md](weapon_attachment.md)), `+0x1c` bDualWield.
  - `WeaponProjectileBase` (`0x017bb778`): **`+8` AmmoTemplate, the "same type" key**; `+0x10` RateOfFire; `+0x14`/`+0x18` MaxAimAngle/AI; `+0x1c` max clip; `+0x1e` max reserve; `+0x20` FireFromReticle; `+0x27` reserve modifier.
  - Max reserve = `+0x1e` + (owner's ControllerPlayer `+8` upgrade level × `+0x27`).
- **Ammo is per weapon object.** There is no per-type pool.
- **Pickup records** (relation `0x00df6908` "Pickup", on ground weapons and crates): `+0` type (0 Health, 1 Ammo, 2 Weapon, 3 VehicleHealth, 4 VehicleAmmo, 5 Cash, 6 Fuel), `+8` AmmoGuid, `+0xc` AmmoValue, `+0x18` PickupEffect.

## Operations

- `Inventory_AddWeapon`: set owner, physics off, insert the link. The weapon is left holstered (`Inventory_AttachToHardpoint`).
- `Inventory_EquipWeapon`: into the hand (inv `+0`, link flag 1). The old gun is re-holstered (`Inventory_AttachToHolster`, plaintext, no animation; [weapon_attachment.md](weapon_attachment.md#holster-slots)) and becomes inv `+0xc`.
- `Inventory_SwitchPrimary` (RB) → `Inventory_HolsterPrimary` → `Inventory_DrawPending`; the next gun is picked by `Inventory_PickNextPrimary` (native `0x02500f50`).
  - `Inventory_HolsterPrimary` plays the holster record's stow action (idle/run) and sets inv flag 4, which blocks firing; `Inventory_OnHolsterDone` ends it.
- **Instant unequip** (no animation): `Inventory_OnHolsterDone(human, 0)` → `Inventory_Unequip` (relocated mutated native code): event `0xd8db0afe`, link flag 1 cleared, holster attach. Result: inv `+0` = 0, inv `+0xc` = the weapon.
- `Inventory_DropWeapon`: detach (`Inventory_DetachWeapon` → `Inventory_RemoveWeapon`), physics impulse; the object stays as the ground item.
- **No cap** in add, equip or the link relation. The 2-primary limit exists only in `Human_PickupWeapon`'s replace choice.
- Native behind lazily patched thunks (targets above): `Weapon_AddAmmo`, `Object_DestroyPickup`, `Inventory_PickNextPrimary`.
- **Load:** `EquipmentLink_OnLoaded` (system "EquipmentLink", descriptor `0x00bcc4c4` slot 6) resets RuntimeInventory and re-attaches every link: holster if not in hand, equip if in hand. Weapons probably persist as links. The `PrimaryCurrentAmmo` / `HolsteredPrimary*` strings are HUD variables, not save fields.
- Lua surface: `Human.Inventory.*` table at `0x00b99f98`, plus `LuaWeapon_*` reserve get/set (plain RuntimeWeapon `+0x24`).

## Ammo and cleanup (static, 2026-12-22)

- **The reserve counts magazines; the clip counts rounds.**
  - `Weapon_CompleteReload` sets clip = max clip, throwing away the rounds left in it, and reserve −1, unless ammo is infinite: template max reserve −1, or the owner in the InfiniteAmmo relation `0x00df8b10` (`Relation_Contains`).
  - `Weapon_Reload` (native `0x004bc0c0`): for human-held guns it starts the reload animation (event `0xe8b72721`, inv `+0x20` = weapon, `+0x32 |= 1`); `Human_HandleInventoryMessage` → `Weapon_FinishReload` completes it.
- **`Weapon_AddAmmo(weapon, magazines)`** (native `0x006bc540`): reserve = clamp(reserve + n, 0, max), with max = WPB `+0x1e` + upgrade level × (s8) WPB `+0x27`. The level is from the owner's controller store `[0x024ddb7c]` `+8`, which isn't null-checked, so call it for player-owned or unowned weapons only. It doesn't touch the clip.
- **Destroy:** `Object_DestroyPickup` (native `0x024e8b70`) queues local objects on the deferred destroy queue (`Object_QueueDestroy`). It does no inventory or link cleanup: detach first.
- **SceneObject `+0x1a`:** `0x01` dead, `0x02` dynamic, `0x04` spawn-time template flag, `0x08` net-related, bits 4–7 plus `+0x1b` a network field.
- **`0x02` is read by a despawn sweep**, `SceneObject_SweepDynamicObjects` (native `0x024ec700`, reached through a runtime slot only).
  - First, for each player, `SceneObject_ClearDynamicFlagTree(character)` clears `0x02` on the character and its `RuntimePhysicalLink` children.
  - Then every object still carrying `0x02` (except those whose `0x017bdd60` component has `+0x9c & 0x80`) is queued for destruction.
  - So an owned weapon survives as a link child of the player; a weapon that isn't linked and still has `0x02` is destroyed. `Inventory_AddWeapon` / `Weapon_SetOwner` don't touch the flag.

## Vanilla pickup

- **Offer:** `PlayerModeOnFoot_GetContextAction` → `Human_FindNearbyWeaponPickup`. `Human_PickupIsNewWeapon` picks action 2 (PickupWeapon) or 3 (TakeAmmo) and sets it at player `+0x88`/`+0x8c`. The player `+0x04` list holds PlayerMode objects (OnFoot, Pda, PdaMenu, Binoculars, Script, Null).
- **Press** (button 5): both actions call `Human_PickupWeapon(h, target, 0)`. For a primary it posts `0x8768c3b1`, and `Human_HandleInventoryMessage` commits with `bCommit=1`.
- **`Human_PickupWeapon` commit:**
  - **Same type** (a carried weapon's AmmoTemplate == the pickup's AmmoGuid): `Weapon_AddAmmo(carried, AmmoValue)`, then destroy the ground object. Its own reserve is ignored.
  - **Otherwise:** pick the gun to replace (more than 1 primary → the one in hand, else inv `+0xc`). `Inventory_DropWeapon(old)`, then `Inventory_AddWeapon` + `Inventory_EquipWeapon(new)`.
  - **Clone** (body `0x0052984c–0x005298f2`), only for ordinary handles: `Handle_GetParent` (here: instance → source template), `Object_SpawnFromTemplate` at the ground pose, copy reserve (and clip for guns), `Object_DestroyPickup(original)`.
  - **Handles with `0xc0000000` bits aren't cloned:** the ground object itself is added and equipped. Handle classes (inferred from the net serializers `FUN_006f65a0` / `FUN_0056a6f0`): top bits `00` = ordinary (sent raw), `0x4…` = network-mapped, negative = not transmittable. So re-linking a former ground object is an engine path.
- **A dropped weapon** (from `Inventory_DropWeapon`) differs from an owned one by:
  - no owner;
  - physics in the world;
  - trigger released;
  - instance record (`0x017bf2d8`) `+0x1a |= 2` (also set by every Lua spawner; no reader found; guess "dynamic / cleanup-eligible");
  - visibility bit cleared.
  
  Pickup records come from the template; no despawn timer was found.
- **Live (2026-12-22):**
  - Enemy-dropped guns are class-1 handles (`0x4000xxxx`), so vanilla adds them directly, without the clone.
  - Their SceneObject `+0x1a` has `0x02` (dynamic, see Ammo and cleanup); the player's guns have `0x04`, a spawn-time template flag (it scales the hibernation distance, `Object_GetHibernationDistance`), not ownership.
  - They carry their own ammo: clip 30 / reserve 3, clip 30 / reserve 1, clip 1 / reserve 2 seen.
  - The player's rifle showed reserve 12–13 against a template max of 7: the reserve counts magazines and the max includes the upgrade term (below).
  - `EquipmentLink_OnLoaded` runs often in gameplay (bursts of ~20 within a few seconds). Its argument (`[esp+4]`) is the human: it runs from `Object_OnRestored` (`0x004f833c`) when a human with links is deserialized, i.e. woken from hibernation or streamed in. For the player presumably only on load or respawn.
- **Walk-over crates:** `Pickup_TryApply` (`0x005289a0`, not a defined Ghidra function), called from the mutated `Human_TryAutoPickups` (`0x024f9a10`).

## OPEN

- When `SceneObject_SweepDynamicObjects` runs (its gate `[0x01174c07]`, settings key `0x4d2bde43`, is off by default), and what the sweep exemption (store `0x017bdd60` `+0x9c & 0x80`) is.
- How the HUD shows the reserve (magazines, or × max clip).
- Whether `EquipmentLink_OnLoaded` ever runs for the player outside load or respawn (filter its argument).
- Whether a ground weapon's AmmoValue is template or per-instance data, and whether the drop writes it.
- **Three primaries:** readers of inv `+0xc` / the picker assume one holstered gun:
  - the draw paths (`Inventory_DrawPending`, `FUN_00527b70`), RB/D-pad/Lua/command-8 `Inventory_SwitchPrimary`;
  - the HUD (`HudWeapons_PollChanged`, `FUN_005ee1a0`) and the weapon camera params (`FUN_0071c1d0`);
  - AI idioms; `SetAllWeapons` (re-gives through the holster path);
  - `EquipmentLink_OnLoaded`, which re-holsters through `Inventory_FindFreeHolsterSlot`, so a third gun may end up hidden with no parent.
  
  `EquipmentLink_OnLoaded` runs on hibernation wake / stream-in of the human (Model above).
- Event `0x8602e37d`, and the replication paths `0x00529e98` / `FUN_006f9360`. (The pickup's non-standard-player replace path ends in `Object_QueueDestroy`.)
