# Hardpoints: where they live, who uses them, how to add one

What a hardpoint is on disk, which engine systems use hardpoints and which use bones, and how to add an attachment point the engine's way. Static + from the data, 2026-12-25 (all 3,007 Models of vz.wad + shell.wad; the world TDB). Runtime lookup: [below](#runtime-lookup), [weapon_attachment.md](weapon_attachment.md#hardpoints). Model format: [asset_pipeline.md](asset_pipeline.md#model); everything that references a node, and the edit rules: [model_hier.md](model_hier.md). Plates: `Model_ReadHierChunk`, `Hardpoint_Find`, `Hardpoint_FindForAttach`, `PgHardpoints_FindIndex`, `AttachSys_ComposeChildren`, `FUN_00742070`.

## Storage: the HIER chunk (verified from data)

- **There is no separate hardpoint file or chunk. The hardpoint set is the Model**, and its hardpoints are the Model's flag-0 HIER nodes. `Model_ReadHierChunk` fills, on the Model: `+0x5c` node count, `+0x60` the 0xb0-byte nodes, `+0x64` a `{hash, node index}` array over **every** node (`+0x6c` count, sorted once after the loop). These are exactly the set offsets `Hardpoint_Find` reads (the bone-name map's `+0x08` points at the Model).
- **HIER flag bit 0 = skeleton bone.** The hkaSkeleton is built from the first N nodes, N = the number of flag-1 nodes, so **bones come first, then hardpoints** (true in every stock model). Flag-0 nodes are the hardpoints (PgHardpoints): not in the skeleton, no animation track, posed as parent × local.
- Node on disk: `{u32 hash, u16 flag, i16 first_child, i16 parent, i16 next_sibling, u32 0, local 4x4, inverse bind 4x4, bbox}` (row-major, translation in row 3; local is parent-relative; inverse bind = inverse of the model-space rest pose). In memory `+4` holds the parent (`src/assets/model.hpp` `HierNode` is the disk order). Hardpoints take part in the sibling chains (a hardpoint's `next_sibling` may be a bone). Pure locator hardpoints have bbox ±0.01.
- **Check:** the AK (`5FBA3915`): 3 bones (root, `MagazineA`, `8DE5AD74`) + 7 hardpoints; muzzle `B1486EF3` at (0.005, 0.097, 0.619), `HP_ReloadGun` (0, 0.063, 0.141), `3DF6AA10` under `MagazineA`: equal to the live census ([weapon_attachment.md](weapon_attachment.md#open)). The RPG (`076BED6B`) has 1 bone; `MagazineA` is a hardpoint there.
- Hardpoints also **carry meshes**: SEGM may name a hardpoint (NPC body-part nodes, vehicle lights and wheel LOD meshes), so a rigid mesh can ride a hardpoint.

## Characters

- **Player models: all nodes are bones** (all 16 `pmc_hum_*`; chris and his outfits have one hardpoint, `E2509E59` under `EFE13EB0`, unidentified).
- **Holster docks** (TDB `EquipmentDock`, several rows per weapon; [weapon_attachment.md](weapon_attachment.md#hardpoints)): rifles, launchers and the RPG all list the same four RemoteHardpoints, pistols another four, LocalHardpoint = the weapon's side hardpoints `8EE9CC77` / `E03385F6`. On the players the back pair `DF2D0826` / `3846CB35` (under `Bone_Chest`, (0.174, −0.144, ±0.084)) and the hip pair `1C2E8837` / `629B2990` (under `Bone_Hips`, (±0.175, 0.026, 0)) are **bones**. The other four (`84FDD93A` / `1627E091` chest, `A60978DC` / `BF4AAD1B` hips, same offsets) are **hardpoints** on ~30 NPC models. The designators' `38469E35` is on no model. So the exporter emitted the same kind of point either way; the engine accepts both.
- **Per model:** each outfit has its own HIER (different indices), but the dock and palm hashes, parents and offsets are the same in all 16.
- No stock grenade, C4, belt, PDA or thigh point exists: the docks are the only stow points (back ×2, hips ×2). The items: [explosives.md](explosives.md), [support_items.md](support_items.md), [designators.md](designators.md).

## Vehicles: moving parts are bones, attach points are hardpoints

Census over every template with a model (bone / hardpoint):

| Use | Field | Node kind |
|---|---|---|
| Seats | `SeatLink.Hardpoint` | hardpoint (3,479 / 1 bone) |
| Entrances | `EntranceLink.Hardpoint` | hardpoint (3,766 / 1) |
| Barrels, muzzles | `WeaponBarrel.Hardpoint` | hardpoint (78) |
| Lights, exhausts, spinners | `VehiclePart.PartName` (`VehiclePartType`: LightBrake, LightReverse, LightFront, SpinnyThing, LandingGear, Exhaust…) | hardpoint (3,981; the 14 SpinnyThings are bones) |
| `ConnectPoint.BoneName` | | hardpoint (288) |
| Gun/handlebar grips `E68BCD4D` / `A99F98B3` | | hardpoint, under the turret or handlebar bone (8 mounted guns, the Sportbike) |
| Doors | `Door.DoorBoneName` | bone (1,949) |
| Turrets | `Turret.BoneYaw` / `BonePitch` | bone (761 / 941) |
| Road wheels | `_CarWheel.SuspBone` / `VisRotBone` | bone (1,948 / 873) |
| Rotors, spinners | `Rotor.RotorHubBoneName`, `BoneCtrlLocalRotation.ControlledBone`, `BoneCtrlFakeWheel` | bone |
| Damage zones | `NodeHealth.NAME` | either (7,490 / 1,468) |

- **Rotation is procedural, on bones:** bone controllers (`BoneControllerRuntime`, [character_pose.md](character_pose.md#bone-controllers)) and the car physics write the bones; hardpoints under a moving bone follow it. The pattern for an interactable: **a moving bone driven by a controller, with grip hardpoints on it**, which the Hand Fixup IK targets (`FUN_00742070`, flags 0x78: both hands to `E68BCD4D` / `A99F98B3`).
- **W8** (`9C318A56`, template `800085CF`): 88 nodes, 36 bones. Bones: body, 4 wheel hubs (SuspBone = VisYawBone) each with a spin child (VisRotBone), hood/trunk/roof/bumper panels and 4 door bones, each the parent of two mesh nodes. Hardpoints: 4 seats and 4 entrances under the body (node 3), lights/exhaust (VehiclePart), damage panels with their meshes, the wheel LOD meshes under the spin bones, and the effect points `C88A3631` / `A40B15D4` (55 / 60 vehicle models; named only by the Model's own STAM `StartEmitter` calls: [node_state_machine.md](node_state_machine.md#commands)). **No steering-wheel node and no seat-grip hardpoints:** the wheel is triangles inside the body mesh ([model_hier.md](model_hier.md#rules-for-the-toolset)), and cars give the driver no hand target ([vehicle_steering.md](vehicle_steering.md#the-wheel-the-player-holds)).

## Doors

A door is a bone swung by a `BoneCtrlDoor` controller, with switchable mesh nodes under it and a PHY2 constraint; damage and break-off run in the Model's STAM state machine: [vehicle_doors.md](vehicle_doors.md), [node_state_machine.md](node_state_machine.md).

## Runtime lookup

- Lookups by code (`Object_GetHardpointWorldMatrix` → `Hardpoint_Find`) need the object's **pose record** (`PoseStore_GetOwnerObject`): bones first, then hardpoints through the Model ([weapon_attachment.md](weapon_attachment.md#hardpoints)). **Every object with a model gets one** when its render instance is built (any template, a `ModelName`-only prop included; only TinyGeometryObject objects don't): [pose_records.md](pose_records.md).
- Attachments (`AttachSys_ComposeChildren` body `0x004fc6bc`, `Hardpoint_FindForAttach`) pass the pose record and also the parent's Model (from `g_Rel_ObjectModel`). Without a pose record (model not loaded yet, or a TinyGeometryObject) a hardpoint still resolves, but only its own HIER local is used (no hardpoint-parent chain, no bone).
- **Chains compose:** `AttachSys_ComposeChildren` recurses into children's children (`0x004fce94`), so car → rig → wheel works with one root queue.

## Adding a hardpoint

What must stay consistent, and the rules for appending a hardpoint or adding a bone: [model_hier.md](model_hier.md#rules-for-the-toolset). In short: a hardpoint goes at the end of HIER (no index moves; INFO count, the parent's child chain, CSUM); a bone must precede the hardpoints, which renumbers SEGM, palettes, PHY2 and the HIER links, but animations bind by name hash, so stock animations survive it ([animation_binding.md](animation_binding.md)). One HIER per model (no per-LOD copies). Per costume: the same hardpoint in each of the 16 player models, parent found by hash (`Bone_Hips` `24C5009C`, `Bone_Chest` `4C7733ED`, …).

**Recommendation:**
- **Player stow points (grenades, C4, flares, PDA, designator): new hardpoints** under the player's bones, appended to each player Model through a model override (the stock-override route already used by the head hide; built: a fragment the player models include, [../mod_assets.md](../mod_assets.md#model), [../secondary_slot.md](../secondary_slot.md)). Same kind as the NPCs' dock points, no skeleton change. Players and props have a pose record, so the parent chain composes. Runtime: a `RuntimePhysicalLink` parented to the hardpoint's hash, or `EquipmentDock`-style rows if the item is an inventory item.
- **Vehicle interiors:** hardpoints for fixed points (an `HP_VR_SteeringWheel` mount under the body bone). For a part that **moves** (a turning steering wheel): a **bone** with grip hardpoints on it, driven by a bone controller, as the mounted guns and the bike handlebar do. Cars are Q3 + Q2 split models: a car patch must carry both files ([model_hier.md](model_hier.md#load)).
- **The toolset** models HIER as one node list (hash/name, kind bone | hardpoint, parent, local TRS, mesh slots) and derives first_child / next_sibling / inverse bind / the bones-first order / INFO on write, remapping the index references of [model_hier.md](model_hier.md#who-references-nodes). A name table for hashes (`asset_names.md`) is needed for display.

## OPEN

- Live: a patched player model with an added hardpoint resolves through `Object_GetHardpointWorldMatrix` and follows the animated parent (static evidence only; no stock player has a hardpoint).
- Chris's hardpoint `E2509E59` (8 models): a locator 2.3 cm along +Z of bone `EFE13EB0` (head height; the bone is in 53 animations), no mesh; named by no code, TDB field, STAM or animation.
- Doors, STAM: the OPEN items of [vehicle_doors.md](vehicle_doors.md#open) and [node_state_machine.md](node_state_machine.md#open).
