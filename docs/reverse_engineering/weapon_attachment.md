# Weapon attachment, hardpoints and weapon physics

How a held or holstered weapon gets its world pose, and how weapon physics turns on and off. Static, 2026-12-22; per-address detail on the Ghidra plates (`AttachSys_*`, `Inventory_AttachTo*`, `Object_GetHardpoint*`, `Physics_GetActor`). Mod-side use: [../weapons.md](../weapons.md). Ownership: [weapon_inventory.md](weapon_inventory.md).

**"VM" in this note** (checked 2026-12-22) means the `jmp [slot]` thunk's **file** slot value points to a stub that enters the VM entry `0x01b950a0` (plain `push blob; call` or the obfuscated `push; push; push; pushfd; sub [esp+4],k; popfd; ret` form). The **runtime** slot values are not read yet. The loader can patch such slots to native forwarders, and `vm_thunks_runtime.csv`'s "unpatched" is known to be wrong at least once ([securom_vm.md](securom_vm.md)). OPEN: read them live with `debug_vm_dump`. Functions whose slot only replaces a stolen prologue instruction are plaintext and not labelled VM ([securom_vm.md](securom_vm.md), stolen-instruction slots).

## Attachment system

- **Link:** relation `RuntimePhysicalLink` (`0x00df8110`), record 0x28 bytes: `+0` parent hardpoint hash (on the parent), `+4` child handle, `+8` local pose `{pos3, serial, quat4}`. Written with `Relation_Set(relation, parent, child, key = child, &record)`, by the equip and holster attaches and by `Weapon_Fire`'s muzzle-flash FX.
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
- Callable (file-level VM stubs behind plaintext thunks): `Object_GetHardpointWorldMatrix`, `Object_GetHardpointLocalMatrix`, `Hardpoint_Find`. This is the native path behind the VM-protected Lua `GetHardpointPosition`.
- **`Equipment` hardpoints:** `+0xc` EquipLocal (weapon grip: **the VR grab point**), `+0x10` EquipRemote (human hand), `+0x14` / `+0x18` Offhand Local / Remote (**the second-hand grip**).
- **Muzzle:** `Weapon_GetMuzzlePose`, from the weapon component (`0x017bdc58`) `+0x34` hash. `MuzzleFlashHardpoint` / `ShellEjectHardpoint` are template fields.
- **Holster slots:** relation `0x00df6988`, record 0x1c bytes: `+0` Priority, `+4` LocalHardpoint (weapon), `+8` RemoteHardpoint (human), `+0xc..+0x18` stow/equip idle/run human actions. `Inventory_FindFreeHolsterSlot` returns the first one whose remote hardpoint is free and exists on the rig.
- **`Inventory_AttachToHolster(human, link)`**, EDI = weapon (plaintext body, gate `0x004adbd0`):
  - Slot = the holster by current hardpoint (`0x00526a70`, VM stub), else `Inventory_FindFreeHolsterSlot`.
  - Local = inverse(the weapon's `slot.LocalHardpoint`); parent = `slot.RemoteHardpoint`.
  - **No free slot:** identity pose, parent 0, and the weapon is hidden (`0x00649bf0(w)+0x10 |= 1`).
  - Then `Relation_Set` and `Weapon_SetOwner`.
  - **No animation.** The stow/equip actions play only in `Inventory_HolsterPrimary`.
- **Our own links:** any `Relation_Set(RuntimePhysicalLink, human, weapon, weapon, &{parentHash, weapon, localPose})` gets composed every frame. Shoulder slots = an existing player hardpoint (e.g. a holster RemoteHardpoint) plus our offset as the local pose.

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

- **Live:** which bones the player's EquipRemoteHardpoint resolves to (the right hand, bone 82, or a helper bone 99–115), plus the weapon's grip and muzzle hashes.
- Whether `+0x84` on a removed-from-world actor updates the pose that rendering and the muzzle read.
- Whether a standing human is re-queued every frame.
- Whether a raw bone-name hash works as a link's parent hash (a shoulder slot on a bone).
