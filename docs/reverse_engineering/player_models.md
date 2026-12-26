# Player character models

The playable mercs' Models and how their heads are built. From the data, 2026-12-25 (vz.wad + shell.wad; every Model holding the `Bone_Head` hash: 128, all humans). Format: [asset_pipeline.md](asset_pipeline.md#model). Use: [../head_hiding.md](../head_hiding.md).

## Models

Names verified: `hash_of(name)` = the file hash.

- Mattias: `pmc_hum_mattias` `0BBA3066`, `_v2` `1DC4F961`, `_v3` `A3C1FABC`, `_v4` `25C98327`, `_chickensuit` `DFDF5B5D`.
- Chris: `pmc_hum_chris` `39F47E08`, `_v2` `98C5EE9B`, `_v3` `76C37A7E`, `_v4` `80D4D35D`, `_chickensuit` `77E59F1F`.
- Jennifer: `pmc_hum_jen` `15D89832`, `_v2` `D0C6D545`, `_v3` `E6C4B950`, `_v4` `E8B7F083`, `_v5` `C6B57C66`, `_chickensuit` `D9588A21`.
- At runtime (live 2026-12-25, the `headhide: applied` line): the player was `pmc_hum_mattias` `0BBA3066`.

## Skeletons differ per outfit

HIER node counts: mattias 116 / v2 95 / v3 100 / v4 112 / chickensuit 102; chris 94 / 96 / 92 / 90 / 89; jen 92 / 92 / 88 / 91 / 92 (v5) / 90. `Bone_Head` is node 26 in mattias and mattias_v4, 22 in v2, 31 in v3, 25 in the chickensuit, 29 in chris, 28 in jen. The 116-bone layout in [skeleton.md](skeleton.md#the-player-skeleton-live-dump-2026-12-20) is `pmc_hum_mattias` only (v4 shares its first 99 indices). All 16 carry every bone the body solve uses, under the same parents, and the same rest proportions; the solve finds them by hash ([skeleton.md](skeleton.md#bone-resolution)). That HIER node indices equal the Havok skeleton's bone indices is verified (count and hashes) for `0BBA3066` only.

## Head layout (`pmc_hum_mattias`)

Four LOD sets; SEGM LOD mask bits 1/2/4/8 = LOD0–3.

- **LOD0 head = slot 4 (node 0, mask 1)**, one SKIN mesh, 5 PRMGs: face skin `head_mattias` `50853F01` (+ the neck skin), `teeth` `5F0819E5` (head bones only), `hair` `0B451385` (`alpha_test`, `two_sided`), and a small mouth piece in `head_mattias_low` `ACB89D8E` (the LOD2–3 head's material); all `cast_shadow`. The face skin, neck skin, hair and mouth-piece ranges mix neck/chest weight in (≈100–435 vertices each).
- **Eyes:** rigid meshes, slots 20/21 on nodes 37/36 (the eyeball bones), all LODs; `63DA703F` and the cornea `E6AB5D65` (`alpha_blend`, `two_sided`, `cast_shadow`).
- **Collar:** slot 2 (node 100), material `B97F113E`, 214 vertices, bones 20/25 only, y 1.50–1.61 m. The same material is the whole LOD1 head (slot 7).
- **Body:** slots 0, 1, 3, no head-bone weights. LOD1–3 heads: slots 7, 13, 15; their hair in slots 10, 14.
- Nodes 99–115 (at the origin) each carry one skinned LOD slot (the hashes match `Bone_hair1/2`, `Bone_head2/3/4`); the LOD0 head hangs on node 0.

So the head is a separate mesh: hiding slot 4 and the eye slots leaves the body whole; the cut is at the top of the neck (≈ y 1.48 m), the collar remains.

## Other outfits

- Same pattern: a LOD0 head SKIN (face skin, mouth, face-detail materials), rigid eyes, hair as its own PRMG or slot. Head gear is in the model: mattias_v4 a rigid mesh on `Bone_Head` (`3F17E54D`, `C894E5DF`, likely glasses), mattias_v3 a 614-vertex rigid hat on `Bone_Head`; jen's hair is a head-only slot.
- **Head and body share a material in:** mattias_v3 (the hair material `0B451385` is also a hood reaching the chest: 5024 vertices, 910 body-only), both of `B97F113E`'s uses above, the chickensuits (the chicken head and the suit), chris_v2/v4 (`98473D15`: glasses and a neck piece), and others: the per-model list from `mc2vr_packager suggest-head` is in [../head_hiding.md](../head_hiding.md#assets). The 51 head-weighted vertices in a body mesh are mattias_v2's coat collar (`C0EFBC10`).
- No separate head, hair or hat models exist for the players (rigid hats without the head hash weren't searched).
