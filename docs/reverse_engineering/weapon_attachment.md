# Weapon attachment, hardpoints and weapon physics

How a held or holstered weapon gets its world pose, and how weapon physics turns on and off. Static, 2026-12-22; per-address detail on the Ghidra plates (`AttachSys_*`, `Inventory_AttachTo*`, `Object_GetHardpoint*`, `Physics_GetActor`). Mod-side use: [../weapons.md](../weapons.md). Ownership: [weapon_inventory.md](weapon_inventory.md).

**Slots are lazily patched to native code** ([vm_thunk_patches.md](vm_thunk_patches.md#lazy-patching-live-2026-12-22-debug_weapon_census)). Runtime targets seen live (2026-12-22), all plain in the file image and statically readable:
- `Object_GetHardpointWorldMatrix` → `0x005fa400`;
- `Object_GetHardpointLocalMatrix` → `0x006a2260`;
- `Hardpoint_Find` → `0x02507df0`;
- the `AttachSys_ComposeChildren` and `Inventory_AttachToHolster` prologues → their gates `0x004cc7bd` / `0x004adbd0`.

## Attachment system

- **Link:** relation `RuntimePhysicalLink` (`0x00df8110`), record 0x28 bytes: `+0` parent hardpoint hash (on the parent), `+4` child handle, `+8` local pose `{pos3, serial, quat4}`. Written with `Relation_Set(relation, parent, child, key = child, &record)` (stdcall, `ret 0x14`; insert-or-update), by the equip and holster attaches and by `Weapon_Fire`'s muzzle-flash FX. The attaches also write the EquipmentLink's `+4` (the parent hash).
- **Hidden bit:** u16 `+0x10` bit 0 of the object's instance record (`FUN_00649bf0`, EAX = handle). Set by a parent-0 attach (no free holster) and by an equip with no hand hardpoint; cleared by `Inventory_DropWeapon`, `LuaObject_SetVisible` and others. Neither the equip nor a later holster attach clears it, so a hidden gun stays hidden until something does.
- **Equip:** `Inventory_AttachToHardpoint` sets parent = `Equipment+0x10` EquipRemoteHardpoint (human side), and local = inverse of the weapon-local `Equipment+0xc` EquipLocalHardpoint (the weapon's grip). **The weapon's grip lands on the human's hand hardpoint.**
- **Per frame:**
  - Listeners on `SceneObject` (`SceneObject_SetPose`) and on the link relation queue the root ancestor (`AttachSys_QueueRoot`).
  - `AttachSys_DispatchTasks` runs the compose step: child world = parent hardpoint × local (`AttachSys_ComposeChildren`, plaintext body, gate `0x004cc7bd`).
  - `AttachSys_Flush` applies each result with `PhysicsActor::SetTransform` (vt `+0x84`).
  - Animated objects re-queue every frame through `AnimSystem_PostUpdate` → `SceneObject_SetPose` (inferred).
- **Frame order** (`InGameShellState_FramePipeline`): `AnimSystem_FrameUpdate` → `CameraTable_FillLoop` → `AttachSys_DispatchTasks` (`0x004c99bb`) → `AttachSys_Flush` (`0x004c99c0`) → **`WeaponSystem_FrameUpdate`** (`0x004c99cd`) → render submit. So firing and rendering see this frame's attached pose.

## Hardpoints

- Named with `Lti_LazyNameHash`, the same hash as bones (`game::bone_name_hash`). The string "PgHardpoints::FindTransforms(): Pose has no root node index" suggests nodes resolved against the pose.
- **Lookups read the published bones** (`Hardpoint_Find(out, rig, worldRecord|0, animPoseRecord, rig+8)`, EAX = hash). A hardpoint follows whatever the bone controllers publish, including ours ([character_pose.md](character_pose.md)).
- Callable, native behind lazily patched thunks (targets above): `Object_GetHardpointWorldMatrix`, `Object_GetHardpointLocalMatrix`, `Hardpoint_Find`. This is the native path behind the VM-protected Lua `GetHardpointPosition`.
- **`Equipment` hardpoints:** `+0xc` EquipLocal (weapon grip), `+0x10` EquipRemote (human hand), `+0x14` / `+0x18` Offhand Local / Remote (second-hand grip).
- **Live (2026-12-22, `debug_weapon_census`; every rifle and launcher seen):**
  - **Hardpoints are bones**, resolved by bone-name hash. EquipRemote `F450ED0D` = **bone 83** (the right palm helper, child of `Bone_RHand` 82). Offhand Remote `FA761573` = **bone 61** (the left palm helper). Bone names work as hardpoint hashes (`Bone_RHand`, `Bone_Head` … resolve; made-up names don't).
  - The hand hardpoint rides rigidly on the hand: a constant (0.096, −0.021, −0.002) m in `Bone_RHand`'s frame across poses.
  - **EquipLocal and Offhand Local are 0** (no weapon-side grip hardpoint): the weapon's origin is its grip, and its pose-store pose equals the hand hardpoint exactly.
  - Muzzle `B1486EF3` (rifles) at (0.005, 0.097, 0.619) in weapon space.
- **Muzzle:** `Weapon_GetMuzzlePose`, from the weapon component (`0x017bdc58`) `+0x34` hash. `MuzzleFlashHardpoint` / `ShellEjectHardpoint` are template fields.
- **Holster slots** (static 2026-12-22): relation `0x00df6988`, **one set per weapon** (the iterators run on the weapon handle), record 0x1c bytes: `+0` Priority, `+4` LocalHardpoint (weapon), `+8` RemoteHardpoint (human), `+0xc..+0x18` stow/equip idle/run human actions. A gun's holster place is the weapon's data: rifles and the RPG name different remote hardpoints.
  - **Occupancy is by link parent only:** a slot is taken when any `RuntimePhysicalLink` child of the human has parent == its RemoteHardpoint. Links parented elsewhere (our `Bone_Chest` shoulder links) don't block a stock holster.
  - `Inventory_FindFreeHolsterSlot` (EAX = weapon, cdecl(human); plaintext, the prologue jump only computes the relation pointer): the first slot that is free and exists on the rig (`0x00688710`).
  - `Inventory_FindHolsterSlotByHardpoint` (`0x00526a70` → native `0x025022d0`, cdecl(human, weapon, hash)): the slot whose RemoteHardpoint == hash, if free of other children and on the rig. With hash = EquipmentLink `+4` it keeps a re-holstered gun where it was.
- **Two placement functions, same rule** (both reimplemented; for the VR player's guns the VR slots replace the holster slots, [../weapons.md](../weapons.md)): slot → local = inverse(the weapon's `slot.LocalHardpoint`), parent = `slot.RemoteHardpoint`, EquipmentLink `+4` = parent, `Relation_Set`. **No slot:** identity pose, parent 0, hidden (`0x00649bf0(w)+0x10 |= 1`). No animation (the stow/equip actions play only in `Inventory_HolsterPrimary`).
  - **`Inventory_AttachToHolster(human, link)`**, EDI = weapon (plaintext body, gate `0x004adbd0`): a temporary link (flag 2 without 4) is destroyed instead. Slot = by hardpoint (`+4`), else first free. Then `Weapon_SetOwner`. ← `Inventory_EquipWeapon` (old primary), `EquipmentLink_OnLoaded`.
  - **`Inventory_AttachToHardpoint`** (EAX = Equipment | 0, EDI = weapon, cdecl(human, link | 0, bHolsterFree, bReholster)): bHolsterFree → first free; bReholster (ignored for a link in hand) → by `+4`, first free only when `+4` is 0, and an unmatched `+4` hides the gun. Neither → the hand. ← give/loadout (first free), `Inventory_Unequip` (first free), `FUN_00666190` (bReholster), and the hand attaches.
- **What reads the placement later:** the re-holster lookups (by `+4`); `Inventory_SetWeaponVisibility`, every frame on foot (shows / hides only links with `+4` ≠ 0, so a parent-0 gun keeps its hidden bit; [weapon_inventory.md](weapon_inventory.md#give-remove-draw-and-holster-paths-static-2026-12-22)); `Inventory_DrawPending` (the equip action of the slot keyed by `+4`); `EquipmentLink_OnLoaded` (re-holsters by `+4`). The HUD reads inv `+0`/`+0xc`.
- **Bone hashes work as link parents** (live 2026-12-22): a `RuntimePhysicalLink` record with parent = `Bone_Chest`'s hash kept a gun within 0.00–0.06 m of its target point while the tracked body moved (an earlier, visible form of the VR slots).
- **Our own links:** any `Relation_Set(RuntimePhysicalLink, human, weapon, weapon, &{parentHash, weapon, localPose})` gets composed every frame (not used now: the VR slots are invisible, [../weapons.md](../weapons.md)).

## A gun in the left hand

Static 2026-12-22, for the second hand (built, [../weapons.md](../weapons.md#two-hands-phase-a-built-open)):
- The hand attach is all in the reimplemented `Inventory_AttachToHardpoint` / `Inventory_EquipWeapon` (ours): parent = a human hardpoint hash, local = the inverse of the weapon's grip hardpoint, `Relation_Set` on `RuntimePhysicalLink`, link `+4` = parent. A left-hand attach is the same call with parent = bone 61's hash (`FA761573`, the left palm helper, the guns' Offhand Remote) and a left grip pose: nothing in the engine assumes the right hand there.
- **The left palm's frame is the right one's mirror image** (static, 2026-12-22, from the player skeleton's reference pose in the `debug_skeleton_dump` log): bone 61's model rotation = S·R83·S with S = diag(−1, 1, 1) (residual ~1°), and both palm helpers sit at the same offset from their hand bones, T ≈ (0.096, −0.021, ±0.0015). R83 (model, rows) = (0.917 0.090 −0.388) (−0.398 0.236 −0.886) (0.012 0.968 0.252), matching the live census of the right palm. The right hand's identity local pose (EquipLocal = 0: the gun frame is the palm frame, live) on bone 61 is therefore the mirrored hold, barrel forward and top up: the same identity local is used for the left hand (no census measurement needed).
- **The visibility pass would hide it** (handled: the reimplemented pass counts link flag 1 as in hand, [../reimpl.md](../reimpl.md)): `Inventory_SetWeaponVisibility` (thunk `0x00529ce0` → relocated `0x02975000`; callers `0x0051da70`, `0x0051c328`, net `0x006fc686`/`0x006fc6a8`) hides in mode 2 (on foot) every type-0 link with `+4` ≠ 0 that isn't inv `+0`, so a second in-hand gun is hidden every frame unless that pass changes.
- Muzzle and fire are per weapon (`Weapon_GetMuzzlePose`, the hardpoint on the weapon itself): nothing per hand.

## Physics

`Physics_GetActor(handle)` → actor vtable:

| Slot | Role |
|---|---|
| `+0x1c` | AddToWorld |
| `+0x20` | RemoveFromWorld |
| `+0x84` | SetTransform(pose*, body \| -1) |
| `+0x90` | ApplyImpulse(vec3*) |
| `+0xe0` | type query |

- Owning a weapon removes it from the world (`Inventory_AddWeapon`).
- The drop does: pose → `+0x84` → `+0x1c` → `+0x90` (0, 2, 0).

## OPEN

- Whether `+0x84` on a removed-from-world actor updates the pose that rendering and the muzzle read.
- **The player is not queued every frame.** Live, the human was among the queued roots in 331–896 of ~900 frames per window, and in 0 for one window. Presumably it's queued only when its SceneObject pose changes. Whether bone motion alone (idle animation, our IK) re-poses an attached weapon without a queue is open. For VR, queue the player's root every frame (`AttachSys_QueueRoot`) unless a run shows the weapon following the hand anyway.
- VR stowed guns: hidden, EquipmentLink hardpoint 0, PhysicalLink parent `Bone_Chest` (identity local) — an attached child that the visibility pass ignores ([../weapons.md](../weapons.md)).
