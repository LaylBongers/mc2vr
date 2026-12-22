# Weapon inventory and pickup

How a human owns weapons, and what the vanilla pickup does. Static, 2026-12-22; per-address detail is on the Ghidra plates (`Inventory_*`, `Human_Pickup*`, `Weapon_SetOwner`). Mod-side use: [../weapons.md](../weapons.md). Attachment: [weapon_attachment.md](weapon_attachment.md). Fire: [weapon_fire.md](weapon_fire.md).

**"VM" in this note** (checked 2026-12-22) means the `jmp [slot]` thunk's **file** slot value points to a stub that enters the VM entry `0x01b950a0` (plain `push blob; call` or the obfuscated `push; push; push; pushfd; sub [esp+4],k; popfd; ret` form). The **runtime** slot values are not read yet. The loader can patch such slots to native forwarders, and `vm_thunks_runtime.csv`'s "unpatched" is known to be wrong at least once ([securom_vm.md](securom_vm.md)). OPEN: read them live with `debug_vm_dump`. Functions whose slot only replaces a stolen prologue instruction are plaintext and not labelled VM ([securom_vm.md](securom_vm.md), stolen-instruction slots).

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
- `Inventory_SwitchPrimary` (RB) → `Inventory_HolsterPrimary` → `Inventory_DrawPending`; the next gun is picked by `Inventory_PickNextPrimary` (VM stub).
  - `Inventory_HolsterPrimary` plays the holster record's stow action (idle/run) and sets inv flag 4, which blocks firing; `Inventory_OnHolsterDone` ends it.
- **Instant unequip** (no animation): `Inventory_OnHolsterDone(human, 0)` → `Inventory_Unequip` (relocated mutated native code): event `0xd8db0afe`, link flag 1 cleared, holster attach. Result: inv `+0` = 0, inv `+0xc` = the weapon.
- `Inventory_DropWeapon`: detach (`Inventory_DetachWeapon` → `Inventory_RemoveWeapon`), physics impulse; the object stays as the ground item.
- **No cap** in add, equip or the link relation. The 2-primary limit exists only in `Human_PickupWeapon`'s replace choice.
- VM stubs at the file level (callable either way): `Weapon_AddAmmo`, `Object_DestroyPickup`, `Inventory_PickNextPrimary`.
- **Load:** `EquipmentLink_OnLoaded` (system "EquipmentLink", descriptor `0x00bcc4c4` slot 6) resets RuntimeInventory and re-attaches every link: holster if not in hand, equip if in hand. Weapons probably persist as links. The `PrimaryCurrentAmmo` / `HolsteredPrimary*` strings are HUD variables, not save fields.
- Lua surface: `Human.Inventory.*` table at `0x00b99f98`, plus `LuaWeapon_*` reserve get/set (plain RuntimeWeapon `+0x24`).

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
- **Walk-over crates:** `Pickup_TryApply` (`0x005289a0`, not a defined Ghidra function), called from the mutated `Human_TryAutoPickups` (`0x024f9a10`).

## OPEN

- The reader of instance record `+0x1a` bit 2, and the handle class `Object_SpawnFromTemplate` produces (counter `world+0x10`). These decide whether VR grab can keep the ground object or should clone like vanilla.
- Whether a ground weapon's AmmoValue is template or per-instance data, and whether the drop writes it.
- **Three primaries:** readers of inv `+0xc` / the picker assume one holstered gun:
  - the draw paths (`Inventory_DrawPending`, `FUN_00527b70`), RB/D-pad/Lua/command-8 `Inventory_SwitchPrimary`;
  - the HUD (`HudWeapons_PollChanged`, `FUN_005ee1a0`) and the weapon camera params (`FUN_0071c1d0`);
  - AI idioms; `SetAllWeapons` (re-gives through the holster path);
  - `EquipmentLink_OnLoaded`, which re-holsters through `Inventory_FindFreeHolsterSlot`, so a third gun may end up hidden with no parent.
  
  When `EquipmentLink_OnLoaded` runs (load only, or also streaming/net resync) is unknown.
- `0x004f32c0` (replace path for non-standard players), event `0x8602e37d`, and the replication paths `0x00529e98` / `FUN_006f9360`.
