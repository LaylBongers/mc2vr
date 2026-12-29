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
- **Ownership:** relation `RuntimeEquipmentLink` (`0x00df8510`), one 0x0c-byte record per human↔weapon pair (`+0` weapon; generic relation storage: `Relation_Set` and the relation's copy slot `+0x54` memcpy the record size, word `+0x24` = 0x0c). `+4` = the hardpoint the weapon is attached to now (the hand while in hand, the holster's RemoteHardpoint when holstered, 0 when hidden for lack of a slot); every attach writes it, and re-holsters look the slot up by it ([weapon_attachment.md](weapon_attachment.md#hardpoints)). `+8` flags: 1 = in hand, 2 = temporary (spawned, e.g. a designator; destroyed on unequip), 4 = a temporary kept on holster, 0x10 = attach pending (no instance record yet; retried by `FUN_00666190`). `+9..+0xb` is padding (below). The weapon side is `Weapon_SetOwner` (RuntimeWeapon `+0x18` owner, `+0x1c` owner entry).
- **`RuntimeInventory`** (`0x017be3d8`, per human):
  - `+0` primary in hand; `+4` secondary in hand (category 1 = explosives, not the second gun);
  - `+0xc` / `+0x10` previous (holstered) primary / secondary; `+0x14` previous temporary secondary;
  - `+0x18` pending pickup; `+0x1c` the thrown projectile held in hand (`Inventory_SpawnHeldProjectile`, [explosives.md](explosives.md)); `+0x20` busy weapon; `+0x24` the equip/stow action playing; `+0x28` visibility mode (`Inventory_SetWeaponVisibility`: 0 all shown, 1 all hidden, 2 holstered primaries hidden); `+0x2c` flags (2 = holster then draw, 4 = switching, 8 = locked).
- **`RuntimeWeapon`** (`0x017bdc08`, per weapon object): `+0x24` reserve and `+0x30` clip (u16); `+0x26 & 3` class (0 gun, 1 thrown, 2 trigger: the C4 detonator); thrown: `+0x28` throw speed. Explosives and designators: [explosives.md](explosives.md), [support_items.md](support_items.md), [designators.md](designators.md). Fire-related fields: [weapon_fire.md](weapon_fire.md).
- **Templates:**
  - `Equipment` (`0x017bbdb8`): `+0` Type (0 primary, 1 secondary), `+4` EquipmentClass (the `Lti_LazyNameHash` of a plain category word, the bone-name hash: live 2026-12-22 the AK is `rifle` `D0459A41`, the RPG `rocket` `5434C7ED`; pistol / SMG words unconfirmed, [weapons.md](../weapons.md) OPEN), `+8` EquipmentName, hardpoints `+0xc..+0x18` ([weapon_attachment.md](weapon_attachment.md)), `+0x1c` bDualWield.
  - `WeaponProjectileBase` (`0x017bb778`): **`+8` AmmoTemplate, the "same type" key**; `+0x10` RateOfFire; `+0x14`/`+0x18` MaxAimAngle/AI; `+0x1c` max clip; `+0x1e` max reserve; `+0x20` FireFromReticle; `+0x27` reserve modifier.
  - Max reserve = `+0x1e` + (owner's ControllerPlayer `+8` upgrade level × `+0x27`).
- **Ammo is per weapon object.** There is no per-type pool.
- **Pickup records** (relation `0x00df6908` "Pickup", on ground weapons and crates): `+0` type (0 Health, 1 Ammo, 2 Weapon, 3 VehicleHealth, 4 VehicleAmmo, 5 Cash, 6 Fuel), `+8` AmmoGuid, `+0xc` AmmoValue, `+0x18` PickupEffect.

## Operations

- `Inventory_AddWeapon`: set owner, physics off, insert the link. It doesn't attach: the caller holsters (`Inventory_GiveWeapon`, the loadout: `Inventory_AttachToHardpoint`) or equips.
- `Inventory_EquipWeapon` (cdecl(human, weapon, link) → 1/0; reimplemented, [../reimpl.md](../reimpl.md)): into the hand (inv `+0`, link flag 1), re-linked to the hand hardpoint with `Relation_Set` (replacing any record for the pair), physics actor removed from the world, `Weapon_SetOwner`, weapon event `0x78b68f3b`. The old gun's link `+4` is zeroed and it's re-holstered (`Inventory_AttachToHolster`, plaintext, no animation, so the first free slot; [weapon_attachment.md](weapon_attachment.md#hardpoints)) and becomes inv `+0xc`. A secondary (type 1) goes to inv `+4` (the old one to `+0x10`, or `+0x14` for a temporary link); replacing one clears the in-hand flag of the *primary's* link (an original quirk). Refuses (0) when the inventory is locked or a busy weapon isn't reloading. It doesn't clear the hidden bit: the per-frame visibility pass shows the held gun (below).
- `Inventory_SwitchPrimary` (cdecl(human, weapon), AL; reimplemented, [../reimpl.md](../reimpl.md)) → `Inventory_HolsterPrimary` → `Inventory_DrawPending`; the next gun is picked by `Inventory_PickNextPrimary` (EAX = human, cdecl(0, 0, current); native `0x02500f50`). Callers: the controller (RB, D-pad right), `Weapon_ExecuteCommand` (command 8), `LuaAirstrike_RemoveDesignator`, `LuaInventory_EquipWeapon`, `Inventory_RemoveTemporaryWeapon` (animated), `FUN_006f9360` (network). `Inventory_DrawPending` is also reached from `Inventory_OnHolsterDone` (flag 2) and `LuaHuman_EquipWeapon`.
  - `Inventory_HolsterPrimary` plays the holster record's stow action (idle/run) and sets inv flag 4, which blocks firing; `Inventory_OnHolsterDone` ends it. Exception: when the primary is a temporary link (`flags & 2`) or the human has no action graph, `Inventory_HolsterPrimary` skips the stow animation and calls `Inventory_OnHolsterDone` immediately.
- **Instant unequip** (no animation): `Inventory_OnHolsterDone(human, weapon | 0)` (cdecl; it sets inv `+0` = 0 whatever weapon it was given (with flag 2 it runs `Inventory_DrawPending` instead and leaves inv `+0`), `Inventory_Unequip` itself doesn't touch inv `+0`/`+0xc`) → `Inventory_Unequip` (EAX = weapon, cdecl human; relocated mutated native code `0x02974000`): event `0xd8db0afe`, link flag 1 cleared; a temporary link (2 without 4, or 4 with 8) is destroyed (`FUN_00528210`); a type-1 (secondary) isn't attached; otherwise `Inventory_AttachToHardpoint(human, link, bHolsterFree = 1, …)`. Result: inv `+0` = 0, inv `+0xc` = the weapon. It does nothing while the inventory is locked (flag 8) or while a busy weapon (inv `+0x20`) isn't reloading; a reloading one has its reload cancelled.
- `Inventory_DropWeapon`: detach (`Inventory_DetachWeapon`: EAX = weapon, cdecl human, AL; fails while locked → `Inventory_RemoveWeapon`), physics impulse, hidden bit cleared; the object stays as the ground item.
- **No cap** in add, equip or the link relation. The 2-primary limit exists only in `Human_PickupWeapon`'s replace choice.
- Native behind lazily patched thunks (targets above): `Weapon_AddAmmo`, `Object_DestroyPickup`, `Inventory_PickNextPrimary`.
- **Load:** `EquipmentLink_OnLoaded` (system "EquipmentLink", descriptor `0x00bcc4c4` slot 6) resets RuntimeInventory and re-attaches every link: holster if not in hand, equip if in hand. It runs on hibernation wake / stream-in, not from save data: **a savegame holds no links**, only the master script's Lua table with `{template GUID, reserve}` per weapon, in-hand primary first ([savegame.md](savegame.md)). The `PrimaryCurrentAmmo` / `HolsteredPrimary*` strings are HUD variables, not save fields.
- **Enumerating a human's weapons:** `LuaHuman_GetAllWeapons` (Lua `GetAllWeapons`) walks its `RuntimeEquipmentLink` records with `RelationIter_Begin` (EAX = human, ESI = 0x20-byte iterator, stdcall(rel, 0, 1)) / `RelationIter_Next`, reading each child from the relation's `+0x60` table; the caller returns the iterator's pool node (lock `0x00edaaa4`, free list `0x00edaac0`). Layout on the plates and in `game::RelationIter`. The VR starting-gun pass uses the same walk.
- Lua surface: `Human.Inventory.*` table at `0x00b99f98`, plus `LuaWeapon_*` reserve get/set (plain RuntimeWeapon `+0x24`).

## Give, remove, draw and holster paths (static 2026-12-22)

Who gives, strips, draws and holsters a human's weapons. Per-address detail on the plates; plaintext unless noted. Mod-side design: [../weapons.md](../weapons.md).

- **Give:**
  - `Inventory_GiveWeapon(weapon, bInHand)` (ESI = human): `Inventory_AddWeapon` + `Inventory_AttachToHardpoint` (first free holster); bInHand → `Inventory_SetPrimaryInstant`. Callers: the loadout `Inventory_GiveLoadout` only.
  - **Template loadout:** TDB `EquipmentLink` rows (child template, DockHardpoint, bIsEquipped) become `RuntimeEquipmentLink`s when the character spawns (`Object_InstantiateTemplate`, [tdb_format.md](tdb_format.md#loading-static-2026-12-26)): NPCs get their gear this way (`Grenade (AI)` equipped). The player's guns are re-given from the save (below).
  - Loadout `Inventory_GiveLoadout` ← `Inventory_SetAllWeapons` ← `LuaInventory_SetAllWeapons` (DestroyAllWeapons first) and the net sync `FUN_006f9360`. Holsters each gun, gives one in hand, sets the secondary.
  - `Human_PickupWeapon` commit (add + `Inventory_EquipWeapon`) ← the Y press, `Human_HandleInventoryMessage`, `LuaInventory_EquipWeapon` (unowned weapon), net `FUN_006f9360`, and `0x0054b56b`/`0x0054b59b` (unidentified).
  - `Inventory_EquipTemporaryWeapon` (`0x00529e90`; EAX = human, cdecl(template, a2, a3, bKeep, bPull)): spawn + add (flag 2; bKeep: flag 4, kept on unequip until flag 8) + equip (a TYPE 1 becomes inv `+4`); bPull pulls its trigger at once. ← the designator (`EquipDesignator`, bPull), `Human_OnActionStateChange` (the C4 detonator, bKeep: [explosives.md](explosives.md#c4)), net.
  - Lua weapon bindings are only `Human.{Enable,Disable}Weapons`, `Human.{Equip,Stow}Weapon`, `Human.Inventory.*` and `EquipDesignator`: no other give binding.
- **Strip:** `DestroyAllWeapons` (`0x00528250` → native `0x024f1d10`, `Inventory_DetachWeapon` per link) ← `LuaInventory_SetAllWeapons`, the Lua binding, net. `LuaHuman_DisableWeapons` doesn't remove: instant unequip, all hidden (`Inventory_SetWeaponVisibility(1)`), inventory locked (flag 8). `LuaHuman_EnableWeapons` unlocks, shows, and **draws a picked primary instantly** (`Inventory_DrawWeapon(0, h, 1)`). The save starting inside the HQ with guns "removed" then given back on exit fits Disable/Enable (or SetAllWeapons); which one the script uses is OPEN.
- **Draw (into the hand):** two primitives.
  - `Inventory_EquipWeapon` ← the pickup commit, `Inventory_EquipTemporaryWeapon` (×2), `EquipmentLink_OnLoaded` (links flagged in hand). That's all, static and in the mutated code.
  - `Inventory_DrawWeapon` (`0x00527950`, EAX = weapon | 0 = pick, cdecl(human, bAttach); gate `0x0050f6d7`) → `Inventory_PutInHand` (native `0x02976000`: flag 1, owner, hand attach when bAttach). ← `Inventory_DrawPending` (animated: plays the equip action, attaches later through `Inventory_ReattachHeldWeapons`), `Inventory_SetPrimaryInstant`, `LuaHuman_SetWeaponsEnabled`, `Inventory_RemoveTemporaryWeapon` (instant), net `FUN_006fc660`.
  - `Inventory_SetPrimaryInstant` (`0x00527b70`) writes inv `+0` = weapon after `Inventory_DrawWeapon` without checking it.
  - The secondary (inv `+4`, explosives) has its own instant switch, `Inventory_SwitchSecondary` (`0x00527d50`, reimplemented: [../reimpl.md](../reimpl.md); the rotation: [explosives.md](explosives.md#selection-and-the-cycle-static-2026-12-26)). It's a selection only: `Inventory_PutInHand` skips the hand attach for TYPE 1, so the object stays where the give path put it (hidden in stock: no docks); `Inventory_EquipWeapon` does hand-attach it (hidden) ([explosives.md](explosives.md#keeping-a-docked-secondary-in-its-slot)).
- **Holster:** every placement goes through `Inventory_AttachToHardpoint` (holster flags) or `Inventory_AttachToHolster` ([weapon_attachment.md](weapon_attachment.md#hardpoints)). Both, and the four draw primitives above (`Inventory_EquipWeapon`, `Inventory_DrawWeapon`, `Inventory_SetPrimaryInstant`, `Inventory_DrawPending`), are reimplemented ([../reimpl.md](../reimpl.md)).
  - `Inventory_AttachToHardpoint` ← give and loadout (first free), `Inventory_Unequip` (first free; ← `Inventory_OnHolsterDone`, `Inventory_SwitchSecondary`), `FUN_00666190` (deferred attach, by `+4`).
  - `Inventory_AttachToHolster` ← `Inventory_EquipWeapon` (the old primary), `EquipmentLink_OnLoaded`.
  - `Inventory_OnHolsterDone` ← `Inventory_HolsterPrimary` (animated; ← `Inventory_SwitchPrimary`, `LuaHuman_StowWeapon`), the holster-done messages `0x88b9740d` / `0xadd664ac` (data-driven), `Inventory_SetPrimaryInstant`, `LuaHuman_SetWeaponsEnabled` (disable), net `FUN_006fc660`.
- **Temporary weapons:** `Inventory_RemoveTemporaryWeapon` (`0x0052a1d0` → native `0x03270000`): animated → `Inventory_SwitchPrimary(h, 0)`; instant → destroy + `Inventory_DrawWeapon(0, h, 1)`. Both re-draw a primary. `LuaAirstrike_RemoveDesignator` calls `Inventory_SwitchPrimary` itself.
- **Visibility per frame:** `WeaponSystem_FrameUpdate` (call `0x0051da70`; the other plaintext calls: `FUN_0051c280` `0x0051c328`, net `0x006fc686`/`0x006fc6a8`; `LuaHuman_SetWeaponsEnabled` from `.securom`) calls `Inventory_SetWeaponVisibility` (EAX = human, cdecl(mode); native `0x02975000`, read in full: plate) per human with mode 1 when its state record's `+0x20` is set, else mode 2, from the batch loop over the frame's events (the queue at `0x01531ff0`), for a human whose mode changed or is 2: it runs on state-change events, not every frame (live 2026-12-26: inv `+0x28` stayed 0, Lua EnableWeapons' all-shown mode, for minutes of gameplay). Per link with `+4` ≠ 0 it calls `Weapon_SetVisible` (`0x0051a580` → native `0x00607230`: hidden bit, message `0x8e6c18e` when hiding), visible = mode ≠ 1 and not (mode 2, Equipment type 0, not inv `+0`); links with `+4` = 0 are left alone; every hidden weapon (any `+4`) also gets `Weapon_ResetOnHide` ([weapon_fire.md](weapon_fire.md#one-busy-weapon-per-inventory)). So on foot a held gun is shown and holstered primaries hidden as of the last such event; a gun with no holster (`+4` = 0) keeps its hidden bit.
- **Draw animation:** `Inventory_DrawPending` plays the equip action of the HolsterSlot record keyed (weapon, link `+4`), run or idle by `0x0051dc60`, only when the human has an action graph (relation `0x00df8990`); without a record the draw attaches at once.
- **Vehicles:** no inventory call on the vehicle path was found statically. The press (`0x0069d239`) posts an event (`0x00423b30`). Human state changes (`FUN_0051c340`) drive `Inventory_SetWeaponVisibility` (`FUN_0051c280`, and again per frame in `WeaponSystem_FrameUpdate` `0x0051da70`): mode 1 when the new state's record has `+0x20` set. So a vehicle seat probably **hides** the held gun (still inv `+0`, flag 1) rather than holstering it (inferred; OPEN).

## Scene starts (static 2026-12-22)

What takes the player into a scene, for the VR rule that no gun stays in hand through one ([../weapons.md](../weapons.md#scenes)). Plates: `Player_SetCinematicMode`, `Player_SetCinematicMode_Body`, `Player_PushMode`, `Player_RemoveMode`, `LuaArg_GetHandle`, `LuaHuman_DisableWeapons`.
- **Lua `Human.DisableWeapons(human)`** (`LuaHuman_DisableWeapons` `0x005be220`: `return LuaHuman_SetWeaponsEnabled(L, 0)`): the instant unequip of the gun in hand, all hidden, inventory locked (Strip, above). Lua-only; the HQ uses it.
- **Cinematic mode:** `Player_SetCinematicMode` (thunk `0x006a2250` → mutated `.text` body `0x006b41b0`; EAX = player, stdcall(bEnable, b2, f, i)) creates the **script PlayerMode** (vtable `0x00bce6a0`, the constant's only use) at player `+0x1b4` and pushes it on the mode stack (`Player_PushMode`: its OnEnter `PlayerModeScript_CreateCamera` builds the `script` camera); disable removes it. Callers: `LuaPlayer_SetCinematicMode` (`0x005dc039`, Lua `Player.SetCinematicMode(player, bEnable, b2, f, i)`, also `Player.InCinematicMode`) and the network mirror of player 0's cinematic mode onto another player (`FUN_006bafa0`, `0x006baffa`). It does nothing to weapons itself.
- **The `script` camera has a second owner:** `0x0046b530` (an object with vtable `0x00bb3af8`, no static caller, mutated) builds one too. The vehicle-hijack QTE and an NPC interaction showed the `script` camera live ([camera_classes.md](camera_classes.md)), so which of the two they use is OPEN.
- **Vehicles:** neither path is on the vehicle enter/exit code; a seat changes the weapons' visibility only (live 2026-12-22, inventory and flags unchanged in a car).

## Dual wield (static 2026-12-22)

- **Not implemented in code.** The Equipment template descriptor (`Equipment_RegisterFields`) registers `OffhandEquipLocalHardpoint` (`+0x14`), `OffhandEquipRemoteHardpoint` (`+0x18`) and `bDualWield` (`+0x1c`). None of the 19 Equipment store lookups in disassembled code (inventory, Lua, HUD, animation `FUN_0073b760`) reads them; the attach reads `+0xc`/`+0x10` only.
- One in-hand primary (inv `+0`), one in-hand secondary (inv `+4`, explosives), one busy weapon (inv `+0x20`, [weapon_fire.md](weapon_fire.md#one-busy-weapon-per-inventory)). inv `+8` has no known reader.
- The live census saw Offhand Remote = bone 61 (left palm helper) and Offhand Local = 0 on every gun seen ([weapon_attachment.md](weapon_attachment.md#hardpoints)): data for a left-hand pose the code never uses (the left hand's place on the gun comes from the animation).
- Mod-side design for a second hand: [../weapons.md](../weapons.md#two-hands-open).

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

## EquipmentLink padding (static 2026-12-22)

`+9..+0xb` of the `RuntimeEquipmentLink` record carries no engine data, which the VR slots rely on ([../weapons.md](../weapons.md)):
- The flags at `+8` are a byte-wide bitfield unit: every access in the 65 code references to the relation (`.text` and the relocated native code in `.securom`) is a byte op (`test/and/or byte [rec+8]`).
- `Inventory_AddWeapon` builds a fresh record writing `+0`, `+4` and the byte `+8` only (`+8` = `(stack & 0xe0) | 0`: bits 5–7 aren't declared fields either); `+9..+0xb` is whatever the stack held (zero there, by a reused event message).
- The record copy in `FUN_00672fc0` (`0x00673fd3`, `Relation_Set` of a rebuilt record) keeps `+0`/`+4`, rebuilds `+8` as `(old & 1) | (stack & 0xe0)` and leaves `+9..+0xb` as stack garbage. So no reader can depend on those bytes.
- Every other copy is raw (`Relation_Set`, slot `+0x54`), so the bytes survive inserts and updates. The save doesn't keep them: links aren't saved at all ([savegame.md](savegame.md)); the guns come back through `SetAllWeapons` and first-free placement.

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
- Event `0x8602e37d`; the net paths `FUN_006f9360` (inventory sync), `FUN_006fc5a0` / `FUN_006fc660` (draw / holster / visibility replication).
- What the vehicle seat does to the held gun (hidden or holstered), and which HQ script call strips and restores the guns: the VR inventory log line (`weapons: inventory of …`: hand, link flags, hidden, slots, visibility mode `+0x28`, flags `+0x2c`, logged on change; [../weapons.md](../weapons.md)) answers both in a run.
