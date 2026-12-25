# Asset pipeline: packages, resources, the Model format

How assets get from the .wad files into the engine, and what a Model file holds: enough to add a mesh of our own the way the game ships its assets. Static, 2026-12-23; per-address detail on the Ghidra plates (`ResourcePackage_PollLoad`, `GameState2_Frontend_Update`, `Frontend_ReloadPackages`, `ResourceRegistry_RegisterFactories`, `ResourcePackages_GetAssetState`, `ResourceBlock_RegisterFiles`, `ModelResource_Load`, `Model_ReadInfoChunk`, `MeshSubmesh_LoadPrmg`, `VertexStream_LoadStrm`, `PgMaterial_Read`, `PgMaterial_UnpackFlags`, `Frontend_Mount*Wad`). Containers: [wad_format.md](wad_format.md), [tdb_format.md](tdb_format.md). Attaching objects: [weapon_attachment.md](weapon_attachment.md). Mod-side use: [../vehicle_first_person.md](../vehicle_first_person.md#wheel).

## Packages

- One package per mounted .wad (`ResourcePackage`, vtable `0x00bea630`, 0x5b4 bytes: path `+4` (0x400), `+0x454` loaded, `+0x455` missing, `+0x456` resident, list slot `+0x5b0`). The list `g_ResourcePackages` (`DAT_01174014` holds a pointer to it; `ResourcePackages_GetAssetState` gets it as `mov edi,[0x01174014]`): 64 slots, count at `+0x100`.
- **The only packages are the seven embedded in `g_GameState2_Frontend`** (`0x0149eda0`), built in place by its static init (vtable; `ResourcePackage_Reset`): main `+0x10`, main patch `+0x5c4`, extra `+0xb78`, language `+0x112c`, language patch `+0x16e0`, loading `+0x1c94`, loading patch `+0x2248`. No heap construction exists.
- **Mount:** the owner writes the path (sprintf into `+4`), then polls vtable `+0x3c` (`ResourcePackage_PollLoad`, async: `File_Exists`, `File_Open`, header, index) until it returns 1. A found package is added with `ResourcePackages_Add` (the **first free slot**); a missing one sets `+0x455` and is never listed.
- **The mount sequence** (`GameState2_Frontend_Update` phase 1, by step): loading (resident; missing is fatal), loading patch (resident), main (`data\<main>.wad`; missing is fatal), main patch, extra (a full path, only if set), language, language patch. Patch wads may be missing. Phase 3 unmounts (`+0x38`, `ResourcePackage_Unmount`) every loaded, non-resident package, newest first.
- **World change:** `Frontend_ReloadPackages` (from `GameShell_FrameTick`) runs phase 3, then phase 1, synchronously; the main name (`+0x27fc`, set by `Frontend_SetWadNames`) switches between `shell` and the world, so main and main patch are swapped, and the loading wads stay. `GameShell_Run`'s `vz.wad` is only an existence check: the world is mounted as the main wad (inferred; not live-confirmed), so `vz-patch.wad` would be its patch.
- `ResourcePackages_GetAssetState` searches slots count−1..0 (vtable `+4` FindAsset: the ASET hash table at `+0x558`; −2 masks an asset): the last mounted is searched first, so a patch wad's asset overrides or adds to its main wad's. This walk assumes no holes below the count; the frontend keeps that by mounting and unmounting in stack order above the resident loading wads.
- **ASET entry** (16 bytes): `{u32 name hash, u16 block for Q0, Q1, Q2, Q3 (FFFF = none), u32 type class}`; type class 19 Model, 27 Texture, 35 Script, 16 Animation, 28 path. Blocks `_P<n>_Q<q>` are quality tiers: Q3 holds the model and base textures, Q2..Q0 texture mips.
- File paths (`File_ResolvePath`): one containing `\`, `/` or `:` is used as is (relative to the current directory), else prefixed with the root `DAT_01175358`. `File_Exists` copies it into a 120-byte stack buffer unbounded: a path of 120+ characters overruns it.

### The mod package

`mc2vr.wad` in the carrier's `data\` folder (`<GAME_DIR>\mc2vr\data\`, `mod_data::wad_path`): the reimplemented `GameState2_Frontend_Update` mounts it as one more step after the language patch, in a package of the carrier's built like the frontend's, with the same calls; missing is tolerated. It's the newest package, so it's searched before every game package, at boot (shell) and in the world, and released first in each phase 3 ([../reimpl.md](../reimpl.md#status)). The path given to the engine is relative to the current directory when possible (the 120-character limit), else absolute, else 8.3. Logs: `mod package: mounted <path> (package slot n)` / `missing` / `not mounted: <reason>` / `released <path>`.

## Resources

- One registry for every type (the old name `g_TextureRegistry` is too narrow), keyed `{name hash, type hash}`; a new key is created by its type's factory (`ResourceRegistry_CreateEntry`; factories registered in `ResourceRegistry_RegisterFactories`). Type hashes: Model `5B724250`, Texture `F011157A`, TDB `5647C35D`, Animation `18166555`, script `42498680`, Effect `5608BD5A`, terrain, sound and others.
- Resource entry (vtable base `0x00baa668`): `+4/+8` key, four u16 ref counts, `+0x14` state; vtable `+0x10` Load, `+0x2c` Unload, `+0x30` AddRef.
- A block's arrival registers its files (`ResourceBlock_RegisterFiles`: the block's `{name, type, 0, size}` table). The Load call itself wasn't found statically (a streamer task or protected code).

## Model

`ModelResource_Load` (thiscall(?, data, size, quality), `ret 0x10`) dispatches the UCFX chunks:

- **INFO** (0x48): bbox, the HIER node count, the material count, the SEGM count, the mesh-slot count, 7 LOD sets, 20.0 / 5.0.
- **HIER**: 0xb0-byte nodes `{hash, i16 flag, first child, parent, next sibling, local 4x4, inverse bind, bbox}`.
- **MTRL**: n serialized PgMaterials (`PgMaterial_Read`): name, four colours, opacity, specular power, reflection weight, IOR, UV transform, u16 flags ([Material flags](#material-flags)), texture name hashes (resolved lazily: stock textures can be named), the pixel shader by name hash (`PgDiffFP 343AF931`, `PgFastFP 7EBC162E`, `PgDiffSpecNormFP CAEFE1FE`, …), a surface type (`None 4FF9F863`, `Generic 959D8470`).
  - **Material constants** (static 2026-12-24, `PgMaterial_Read` + the SubmitToGPU material upload, `build_material_matrix` in `reimpl/render/submit_to_gpu.cpp`): the pixel shaders' `materialData[0..5]` (c93..c98) are the runtime material's first six rows, scaled by the view entry (row 3 also offset; additive materials premultiply rows 0-4 by row 5.w). So the serialized colours in order are **diffuse** (`[0]`, the direct-light factor), **specular** (`[1]`), **ambient** (`[2]`; `.w` = the Fresnel base ((n−1)/(n+1))² from the IOR: `PgMaterial_Read` squares it with `pow` after the divide; IOR 1.5 → 0.04), **emissive** (`[3]`, times the emissive map); `[4]` = the 4 floats after the scalars (subsurface colour, `.w` wrap); `[5]` = the scalars: serialized order +0x5c **opacity** (`[5].w`, times the view entry's), +0x58 specular power (`[5].z`), +0x50 reflection weight (`[5].x`), +0x54 IOR (`[5].y`, refraction offset). Stock default (W8 CFC6F101): diffuse 1, specular 0, ambient 1, emissive 0, scalars 1.
- **SEGM**: 4 bytes per entry `{u16 node, u8 mesh slot, u8 LOD-set mask}`.
- **GEOM**: INFO (mesh count), INDX (a u16 mesh slot per child), then MESH children (rigid `MeshBatch`, vtable `0x00bab1bc`; SKIN / TINY variants): INFO (sub-mesh count), PRMG children (`MeshSubmesh_LoadPrmg`):
  - PRMG INFO (0x3c): draw-range count, merged-range count, blend-shape count, two vertex-shader keys (the 0x100-entry table `0x0197ca40`; stock rigid meshes `b3ccf479`/`117b9535`/`e586d698`, `f74ceaa9`: names unresolved), bounding sphere, bbox.
  - STRM: `{n, stride, vertex count}`, a raw D3DVERTEXELEMENT9 declaration, the data used in place (the block stays resident). Stock rigid layout, stride 28: position FLOAT16_4, uv FLOAT16_2, normal FLOAT16_4, tangent FLOAT16_4.
  - IBUF: u16 indices, apparently strips with degenerates (from the data).
  - PRMT: 0x10-byte ranges `{material, start index, u16 primitive count, min index, max index, vertex count}`, then the merged list. The draw ranges feed the scene and depth-prepass emitters, the merged list only the shadow emitters (stock: equal, except the boat hull caps, merged-only: [water_stencil.md](water_stencil.md)).
  - AREA (per-triangle data for CPU copies), PHY2, STAM, BSHP, MIXR, TINY: apparently optional.

## Material flags

Static, 2026-12-24 (plates: `PgMaterial_UnpackFlags`, `RenderShell_PickPass_*`, `PgMaterial_BindScratchAndViewType`, `PgPrimitiveScratchRecord_Submit`, the `MeshBatch_Emit*` emitters and their `FUN_` siblings; struct `PgMaterial.flagsA0`). Names: `tools/mc2vr_assets/formats.py` `MATERIAL_FLAGS`, by observed role (no anchor strings found).

- `PgMaterial_UnpackFlags` moves the serialized word's bits into the runtime word `PgMaterial +0xa0`; serialized bits 12-15 are dropped (never read; never set in stock data).
- Record types (`0x0116374c`) chosen from the flags: 5 opaque, 6 alpha-tested (bucket 0, depth-sorted), 8 translucent (bucket 2), 9 refraction, 11 → 6; depth prepass 1 / 2 (alpha test) / 10; shadow 0.

| Serialized | Runtime | Name | Evidence |
|---|---|---|---|
| bits 0-2 = 1 / 2 / 3 / 4 | 0x1 / 0x2 / 0x4 / 0x8 | `alpha_blend` / `additive` / `subtractive` / `reverse_subtractive` | `RenderShell_PickPass_Material`: BLENDOP ADD / ADD / SUBTRACT / REVSUBTRACT; alpha: SRCALPHA / INVSRCALPHA, the others: source factor (below) / ONE. Any mode: record type 8, no depth prepass, no z write (`PickPass_1_3_7`); additive and the subtractives get a zero fog colour (`PgPrimitive_SubmitToGPU`). 0 = opaque, 5-7 unpack to 0 |
| 0x8 | 0x40 | `alpha_test` | ALPHATESTENABLE, GREATER 0x4d (all three pickers); type 6, depth type 2 |
| 0x10 | 0x80 | `two_sided` | CULLMODE NONE instead of the pass's (all three pickers) |
| bits 5-6 = 1 / 2 / 3 | 0x10 / 0x20 / 0x30 | `src_alpha` / `src_dest_alpha` / `premultiplied` | source factor of the additive / subtractive modes (tables `0x00ce7d28` / `0x00ce7d38`); 3 overrides any mode with ADD, ONE / INVSRCALPHA |
| 0x80 | 0x100 | `cast_shadow` | the shadow emitters (`MeshBatch_EmitShadow`, `SkinBatch_EmitShadow`, `FUN_0047a940`) draw only these |
| 0x100 | 0x200 | `refraction` | `PgMaterial_Read` replaces texture 0 with a render-shell texture (stock texture 0 is 0); type 9 (the mid-scene ColorBufferCopy, [../msaa.md](../msaa.md)); no depth prepass |
| 0x200 | 0x400 | `hidden` | skipped by the scene emitters (`MeshBatch_EmitScene`, `FUN_00478b80`, `SkinBatch_EmitScene`, `FUN_0047a7a0`) and the depth prepass; the shadow emitters still draw it |
| 0x400 | 0x800 | `no_fade_blend` | type 11 (chosen before the material-opacity < 1 check, `0x00854749`), stored as 6 by `PgPrimitiveScratchRecord_Submit` before the instance-fade check (view entry opacity < 1 → 8): a fading material stays in the opaque / alpha-test pass instead of drawing blended. Not the alpha test itself: 81 of its 82 stock uses also set `alpha_test` (PgFastFP vegetation) |
| 0x800 | 0x4000 | `stencil_mask` | the depth prepass draws it as type 10 = stencil mode 1 (write 1: ALWAYS, REPLACE). Nothing tests the stencil, and the stock users (boat hull caps) are never drawn on PC: [water_stencil.md](water_stencil.md) |

Runtime-only bits: 0x1000 (`FUN_00472690` calls `FUN_0084eb50` on such materials), 0x2000 (ZENABLE off; set by `FUN_00476ad0` on an internal material).

**Census** (every Model in vz.wad + shell.wad, 16,161 materials): `0x80` (`cast_shadow`: opaque, culled, casts) is 64 % (10,408, every lit shader); `0x88` (+ `alpha_test`) 2,787 (PgDiffFP, PgFastFP); `0x98` 602; `0x90` (`two_sided`, `cast_shadow`) 272; `0x00` (no shadow) 1,115, mostly PgDiffEmisFP. Blended: `alpha_blend` 503 with or without `cast_shadow`/`two_sided` (glass: PgDiffSpecReflNormFP …), `additive` 72, nearly all PgDiffEmisFP (lights). `refraction`: 5, all PgDiffRefractNormFP. `hidden`: 42, mostly with `cast_shadow` (shadow proxies). `no_fade_blend`: 82, 81 of them PgFastFP (vegetation, mostly with `alpha_test`). `stencil_mask`: 15, the boats' hull caps (PgDiffFP, mostly `42EC054A`; [water_stencil.md](water_stencil.md)). Never used: modes 3-7, the source factors.

## Objects

Static, 2026-12-24 (plates: `World_SpawnObject`, `LuaJunk_SpawnWithModel`, `LuaObject_SetModelName`, `LuaObject_Attach`, `LuaObject_Detach`, `PhysicalLink_DetachChild`, `Object_DestroyPickup`, `FUN_0050c106`). Declarations: `src/game/objects.hpp`.

- **Spawn:** `World_SpawnObject` (thunk `0x006745b0` → relocated native `0x024ff780`; thiscall ECX = `*g_World` `0x01175108`, stack (template id `0x8000xxxx`, pose, flags), `ret 0xc` → handle). Handles come from the world's `+0x10` counter (not reused within a world). `Object_SpawnFromTemplate` is the fuller variant (network/template flags, and it runs the handle-tree walk itself).
- **Model:** relation `g_Rel_ObjectModel` `0x00df5c08`, record = the model's name hash, `Relation_Set(rel, handle, 0, 0, &hash)`; `Relation_GetRecordOrDefault` reads it (0 = none). `LuaObject_SetModelName` is exactly that call. The relation has **no listeners** (its head `+0x74` is only zeroed by the static init), so a model set later doesn't rebuild a live instance.
- **The model request is the engine's:** the handle-tree walk (`FUN_0050c0f0` / body `FUN_0050c106`; from the handle event dispatch each frame and from `Object_SpawnFromTemplate`) reads the model record and requests `{hash, Model}` with a 12-byte resource handle at a quality (`FUN_00874540/90`, `FUN_008744b0`). So `Junk.SpawnWithModel` = `World_SpawnObject`, SceneObject `+0x1a |= 2` (dynamic, as every runtime spawner), the model `Relation_Set`, a re-pose; no resource call of its own. A spawner that sets the model in the same call, before the walk, needs no AddRef. (Inferred from the walk's body and from `SpawnWithModel` working with any template; the walk's trigger isn't traced.)
- **Attach:** `LuaObject_Attach` = (a template is spawned with `Object_SpawnFromTemplate`) `Relation_Set(RuntimePhysicalLink, parent, child, key = child, {hardpoint, child, local pose})`. Re-setting the record is the update path (relation vtable `+0x5c` → listener `+8` = `AttachSys_OnLinkChanged`, which queues the root), so a per-frame `Relation_Set` before `AttachSys_DispatchTasks` moves the child that frame; writing the record's pose in place would not queue it.
- **Detach / remove:** `PhysicalLink_DetachChild` (thunk `0x00675ce0` → `0x006c6d60`, cdecl(child)) removes the child's link record (`LuaObject_Detach`). `Object_DestroyPickup` (EAX = handle) is the generic remove behind `Object.Remove` (network checks, then `Object_QueueDestroy`).
- **Template for a plain prop:** `800075E3` "Action Hijack Prop (Pistol)" (and the grenade / rifle ones): only `ModelName` + `Name` in the world TDB, no physics component; made to be attached to a hand. Other two-component templates: `_asset_none` `800071A0`, `Verification Camera`.
- Used by the visible steering wheel ([../vehicle_first_person.md](../vehicle_first_person.md#wheel)).

## Adding a mesh

Done for the steering wheel: [../mod_assets.md](../mod_assets.md) (`tools/mc2vr_assets/`). Our own wad (INDX, DATA, CSUM, ASET, PTHS) with one Q3 block holding the UCFX Models (`{name hash, 5B724250, 0, size}`) and an ASET entry each `{hash, FFFF, FFFF, FFFF, block, 19}`; at runtime a static template spawned, its model relation set to our hash, attached to the vehicle with a per-frame local pose. The Model mirrors the stock one-node props without collision (`c30001`): INFO, HIER (one node), MTRL (a stock material), SEGM (node 0, slot 0, LOD mask 1), GEOM {INFO, INDX, MESH {INFO, PRMG {INFO, STRM, AREA, IBUF, PRMT}}}, the CSUM trailer. Read side, from the stock data: PRMT ranges are triangle strips (prim count = indices − 2), AREA is a half-float area per strip triangle, a PRMG's vertex layout and first VS key go together (stride 28 `79F4CCB3`, stride 20 `35957B11`, the second key mostly `A9EA4CF7`).

## OPEN

- Live: the main wad name in gameplay (`vz` inferred; `Frontend_SetWadNames` is reached only from protected code); the mod package's mount and release lines at boot and across world changes.
- `ResourcePackage_Unmount`'s slot check is signed: phase 3 calls it on missing patch wads (slot −1), so it reads and may clear `list[-1]` (registry `+0x4c3e0`) and decrement the count. Harmless only if that word is 0; unchecked.
- Whether the CSUM chunk and the 0x90-byte blob are validated; whether empty Q0–Q2 slots are accepted.
- Where the requested model becomes the scene instance (`FUN_0049e710` builds per-model data from SEGM and the slot array), and what triggers the handle-tree walk for a new object; live: a model set right after `World_SpawnObject` shows (the steering wheel).
- Teardown: whether the removal of a parent removes its link children (`FUN_00674810` walks them; unconfirmed), whether the template's `PhysicalLink` component (unparsed by `tdb_dump`) is empty for the hijack props.
- The vertex-shader keys' names; the Load call site.
- Material flags: the render-shell texture `refraction` puts in slot 0 (hash at shell B `+0x2cf0`); runtime 0x1000 (`FUN_0084eb50`); live confirmation of any bit.
