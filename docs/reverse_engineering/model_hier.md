# Model node list (HIER): what references it, and the rules for editing it

Everything in a Model that points at a HIER node, how (index or name hash), and what the engine does with it at load and per frame. The rule set for the asset toolset's node edits (append a hardpoint, add a bone, hide a mesh part). Static + verified from the data (all 3,007 Models of vz.wad + shell.wad), 2026-12-26. Node format and the bone/hardpoint split: [hardpoints.md](hardpoints.md#storage-the-hier-chunk-verified-from-data). Chunk formats: [asset_pipeline.md](asset_pipeline.md#model). Plates: `Model_ReadHierChunk`, `Model_ReadSegmChunk`, `Model_ReadPhy2Chunk`, `NodeStateMachine_ReadStam`, `NodeVisibility_Propagate`, `Hardpoint_FindForAttach`, `AnimControl_BindAndPlay`.

## Load

- The chunk dispatch (`ModelResource_Load` → runtime `0x024e99b0`, in `.securom`) switches on the tag: INFO, HIER, MTRL, SEGM, GEOM, PHY2, STAM, BSHP, MIXR, TINY. Each handler reads its chunk independently; no handler cross-checks counts against another chunk's.
- **HIER:** nodes copied into the Model (`+0x60`, count `+0x5c` from INFO); the `{hash, index}` array (`+0x64`) over every node is **sorted at load** (`FUN_0256a9c0` after the loop), so file order doesn't matter for lookups. The skeleton is the first N nodes, N = the number of flag-1 nodes, parents from the HIER parent field; bone names are `%.8x` of the hash. Hashes must be unique (binary search; 37 stock models do have duplicates: a lookup then returns either one).
- **SEGM:** raw copy of INFO `segm_count` entries; no sort, no validation.
- **PHY2:** copied raw and handed to `.securom` code (unread). **STAM:** parsed into a state-machine table ([node_state_machine.md](node_state_machine.md)).
- **Quality split:** a Model with Q0–Q2 blocks keeps INFO/HIER/MTRL/SEGM/STAM/PHY2 and part of GEOM in the Q3 file, and the rest of GEOM in the higher-quality file of the same name (the W8 `9C318A56`: Q3 holds 73 meshes, `civ_veh_car_w8_P001_Q2` a GEOM-only file with the other 75, including the LOD0 body). Both GEOMs fill one slot table (INFO `slot_count` 148; each GEOM's INDX names its slots). vz.wad: 1,771 models Q3 only, 1,072 Q2+Q3, 164 Q1+Q2+Q3; the filled slots are always a run ending at Q3, block `_P<3−q>_Q<q>`.
- **Overriding a split model** (static, `ResourcePackages_BlockSuppliesAsset` → `ResourcePackage_EntryBlockIs`): a quality-q block registers its file only if the newest package holding the `{hash, Model}` key names that block in slot `max(q, first filled slot)`. So a patched car needs, in our wad, one ASET entry `{hash, FFFF, FFFF, our Q2 block, our Q3 block, 19}`, our Q3 block with the patched base file, and our Q2 block with a copy of the stock Q2 file (same name and type hash). A missing Q2 slot or block would leave the stock Q2 file unregistered (the car loses its LOD0 meshes); there is no fallback to the older package. Mirror the stock naming (`<model>_P001_Q2.block`, INDX P = 1). The mod's `model` kind refuses such models today ([../mod_assets.md](../mod_assets.md#model-overrides)).

## Per frame

- **Node matrices** (scene slot 9, `FUN_00474990`): bones from the pose record's published bones, then every further node **in index order** as HIER local × node[parent]. A hardpoint's parent must have a lower index (true in every stock model).
- **Node visibility** (`NodeVisibility_Propagate`): walks the tree by `first_child` / `next_sibling`; a node draws only if its parent does. The child/sibling links are used at runtime, not just by the exporter. Bitsets of 33 dwords (≤ 1,056 nodes; the largest stock model has 265).
- **Attachment** (`Hardpoint_FindForAttach`): hardpoints resolve through the Model even before the object has a pose record, but then only the hardpoint's own local is used ([hardpoints.md](hardpoints.md#runtime-lookup)).

## Who references nodes

| Reference | How | Renumber-safe |
|---|---|---|
| HIER parent / first_child / next_sibling | index | no |
| Skeleton (hkaSkeleton, pose buffers) | first N nodes, built at load | count changes with a bone |
| SEGM `{node, slot, LOD mask}` | index (hardpoints carry meshes too) | no |
| SKIN PRMG palette runs `{first node, count}` | index (1 stock run reaches into hardpoints) | no |
| PHY2 part records | `{hash, index}` pair (39,415 pairs in stock data, the index always matching); parts, bodies and constraints point at each other by PHY2-relative offsets ([vehicle_doors.md](vehicle_doors.md#physics-phy2)) | rewrite the index (the fixup that consumes them, runtime `0x025075b0`, is unread) |
| STAM NODE / SWIT / command arguments | hash | yes |
| MIXR NAME (variant sets: NAME hashes, EXMX exclusion matrix, PROF profiles) | hash | yes |
| Animation tracks (`trnm`) | hash, bound at play time ([animation_binding.md](animation_binding.md)) | yes |
| TDB fields (SeatLink, Door, `_CarWheel`, VehiclePart, NodeHealth …) | hash | yes |
| Bone controllers, Hand Fixup, hardpoint lookups | hash | yes |
| INFO `node_count` | count | update |

Top-level TINY (`{count, u32 ids}`) and BSHP don't name nodes. The CSUM covers the file (the tool rewrites it).

## Rules for the toolset

**Append a hardpoint** (safe; no index moves): flag 0; unique hash; parent = an existing node (lower index by construction); local parent-relative; inverse bind = inverse of the model-space rest; bbox ±0.01; `first_child` −1, `next_sibling` −1; link it at the end of the parent's child chain (stock child order isn't sorted, so any position is accepted); INFO `node_count` + 1; CSUM. Nothing else changes. Any object with a model has a pose record once its instance exists ([pose_records.md](pose_records.md)), so hardpoint parent chains compose on props too.

**Add a bone:** it must go before the first hardpoint (the skeleton is the first N nodes), so every hardpoint index ≥ the insertion point shifts by one. Remap: HIER parent/child/sibling, SEGM nodes, SKIN palette runs, PHY2 node indices; INFO count. Hash references need nothing. Animations bind by hash and leave a bone without a track at its reference pose, so a bone appended after the existing bones (before the hardpoints) is safe for stock animations ([animation_binding.md](animation_binding.md#adding-a-bone)). Inserting a bone between existing bones additionally shifts bone indices: same remap; outside the Model nothing index-based targets a character skeleton (the ragdoll binds by hash: [animation_binding.md](animation_binding.md#ragdoll)), except one global animation cache sampled against the first character's skeleton (`FUN_00440590`, minor).

**Hide a mesh part:**
- The engine's native per-node visibility is STAM `show` / `hide`, but only for nodes in the STAM SWIT list, and it needs a state machine; it is the idiom for parts that change at runtime (damage variants).
- A part that should never draw: drop its SEGM entries (SEGM count in INFO) if it has a node and slot of its own.
- **The W8's steering wheel has neither:** it is triangles inside the LOD0 body mesh (node 3 body bone, slot 6, sub-mesh 2, range of material `CFC6F101`, the interior material shared with the dashboard), about 0.39 m across at x 0.23–0.62, y 0.68–1.03, z 0.47–0.81, in several vertex-disjoint strips; LOD1 (slot 0) has a 4-triangle remnant. Removing it is a geometry edit: degenerate its triangles in IBUF (keeps every count, range and the strip order), or rebuild the range's strip without them (then PRMT start/count, the merged list, AREA). The editor needs a triangle-selection tool (box + connected components) for this.

## OPEN

- Whether the PHY2 fixup (`0x025075b0`) trusts the node index or re-resolves the hash (mutated native code, readable; not read).
- Live: a patched car (Q3 edited, Q2 copied) loads and streams its LOD0; an appended hardpoint resolves (`Object_GetHardpointWorldMatrix`) on a car and on a player.
