# Animation files and how tracks bind to bones

Static + from the data, 2026-12-26 (all 4,261 Animation files of vz.wad). Plates: `AnimationResource_Load`, `AnimControl_BindAndPlay`, `AnimPoseController_OnPose`. The pose pipeline the bound animation feeds: [character_pose.md](character_pose.md), [skeleton.md](skeleton.md).

## The file

- Type `animation` (`18166555`), resource vtable `0x00bcd2f8` (Load at `+0x18`, as the Model's). UCFX, chunks read **by position**, not by tag:
  - skeletal (4,232): `info` (2 bytes), `data` (a Havok 5.5 packfile: wavelet 4,103 / interleaved 73 / delta 56; layout and decoder: [animation_format.md](animation_format.md)), `trnm`, optional `evnt`;
  - material (29): `MANM`, `MINF`/`TRCK` ([asset_names.md](asset_names.md)).
- **`trnm`** = `{u16 track count, i16 root-motion track (−1 none), u32 (skipped by the loader), u32 bone-name hash per track}` → resource `+0x18`. The hashes are the skeleton bone names (`Bone_Hips` `24C5009C`, the palm helper `FA761573`, the holster bones `DF2D0826` / `3846CB35` …). A character clip lists 62 tracks for a 116-bone skeleton: clips cover a subset. The skipped word is not checked against the model (no skeleton signature).
- The root-motion track's first-to-last displacement is precomputed (`+0x2c`); `evnt` holds named events (`+0x24` count, `+0x28` 12-byte entries).

## Binding

- `AnimControl_BindAndPlay` (Object.PlayAnimation's worker) maps **each track's hash through the object's skeleton name map** (pose record `+0` → hash table) to a u16 bone index per track, once when the clip starts; a hash the skeleton lacks gets the map's default.
- Which clip plays is chosen by name through best-match AnimationTables (action → handle → clip): [vehicle_seat_animations.md](vehicle_seat_animations.md#animationtable-files). The human anim graph's clip nodes weren't traced, but its clips are shared by the 16 player skeletons, whose bone indices differ ([player_models.md](player_models.md#skeletons-differ-per-outfit)): that only works with name binding (from the data).
- `AnimPoseController` copies the source's whole local pose over the stack pose, which starts at the reference pose: a bone no track drives keeps its reference local, so it follows its parent rigidly.

## Adding a bone

- Stock animations don't know the bone: it stays at its reference pose under its parent (moves with it), unless a bone controller writes it ([character_pose.md](character_pose.md#bone-controllers)). Nothing in the animation data is index-based, so renumbering doesn't break them.
- What is index-based is inside the Model (palettes, SEGM, PHY2, HIER links: [model_hier.md](model_hier.md#who-references-nodes)).

## Ragdoll

Static + data, 2026-12-26 (plate `RagdollPhysicsActor_CreateBodies`). The human ragdoll is its own Model, `B9BAC8B5` (13 bones named with the character bone hashes: `Bone_Hips`, `Bone_Spine2` `66A26CFF`, `Bone_Chest`, `Bone_Head`, upper/lower arms and legs; PHY2: 24 parts, 12 bodies, 11 constraints). Its bone indices match no outfit (Hips is 1 there, 4 in mattias), so ragdoll ↔ character goes by hash (the code looks ragdoll parts up by bone hash; `BodyBones_Sample` reads the 12 body bones by hash from the name map). No skeleton-mapper or ragdoll-instance data exists in any wad. Adding or inserting bones in a player model doesn't disturb it, as long as these 13 names stay.
- One index-based leftover: `FUN_00440590` samples animation `C3873D40` once, globally, against the first character's skeleton.

## OPEN

- The human anim graph's binding code (inferred from the data only).
- The missing-bone default (`map +0x24`): presumably −1 = track ignored.
- What `FUN_00440590`'s global table is used for, and whether it assumes one skeleton layout.
