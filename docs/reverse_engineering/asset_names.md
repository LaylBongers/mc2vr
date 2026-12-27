# Asset names

What the game's asset names looked like before hashing, and the evidence. Every hash here is the case-folding FNV-1a ([skeleton.md](skeleton.md#skeleton-havok-45), "Name hash"; `hash_of` in `src/assets/common.hpp`). Case is lost, so the casing below is the likely convention, for readability only. Static, 2026-12-25; scripts were throwaway.

## Materials: XSI library paths

A Model's MTRL stores only the name hash ([asset_pipeline.md](asset_pipeline.md#model)). The plaintext was the **Softimage XSI material path `<library>.<material>`**, e.g. `DefaultLib.Material1`, `DefaultLib.emissive_headlight`.

- **Ground truth for the function:** material animations live in Animation files (type `18166555`): 29 of them have a `MANM` chunk, then per material a `MINF` `{u32 material name hash, u16 track count}` and its `TRCK`s `{u32 channel hash, …}`. 38 of the 39 `MINF` hashes are MTRL names. The channel hashes are `DiffuseColor`, `SpecularColor`, `AmbientColor` and `EmissiveColor`, each with `.Red`, `.Green` and `.Blue` (12 of the 21 cases in the track apply `FUN_0068ec00`; their targets match the colour rows in [asset_pipeline.md](asset_pipeline.md#model)). So the toolchain hashed with this function. Still unresolved: `63AE7E10` (+0x50 ×0.01), `430556D7` (+0x5c ×0.01), `A7B8281C` (+0x54 ×0.001), `ADBF6004` (+0x58), `099A56FA`, `62F3FCEB`, `D5D0A7E8`, `7F8B8755` (+0x68..+0x74), `E7810CC5` (+0x78, degrees).
- `Object.PlayMaterialAnimation(obj, name, loop)` hashes `name` as an **Animation** resource (`global_env_treepalm_anim`, `jungle_env_largecanopy01_material_anim`), not a material. No plaintext material name appears anywhere: the 6.1 M printable strings of vz/shell/Loading.wad, all Lua constants, the PTHS paths and the exe give only the ~9 random hits expected.
- **Recovered:** 1,228 names ([data/material_names.csv](data/material_names.csv)): 20 % of the 6,174 distinct hashes, 39 % of the 16,161 MTRL entries, every name in 502 of 3,007 models. About 3.5 M candidates were tested, so about 5 random hits are expected (four obvious ones were dropped). The hits fit their materials: `emissive_headlight` (118 models) and `emissive_lights` (112) are always PgDiffEmisFP, `glass` uses the reflective shaders, `wheels` the Rubber surface, `teeth`/`eyes`/`eyelash` appear on humans, the vehicles have `tread_left`/`tread_right`. Also `42EC054A` = `DefaultLib.Material` (the XSI default), `E2975802` = `DefaultLib.lod`, and the W8's `CFC6F101` = `DefaultLib.interior` (texture `global_veh_civilian_interior`).
- **Player models** ([player_models.md](player_models.md)): 19 of the 35 hashes left in `assets/models/pmc_hum_*.toml` were recovered by role (draw range, LOD, shader) with a character vocabulary, the character names and the modifiers `_low`/digits/`_N`, singly and as two- or three-token compounds (word sets of 0.2–18 M candidates, at most 0.15 chance hits expected each; then 1.5 G brute-force candidates checked only against the targets of the matching role; about 2 chance hits expected in all, 2 seen and dropped: `gloved.eyes_reflection`, `bird_cap_wings`; a hit was accepted only if it fit its material's role). The artists name per character: `head_mattias` / `mattias_head`, `chris_head`, `jennifer_head`, each with `_low` (the LOD2/3 head); `mattias_hat`, `chris_bandana(_low)`, `chicken_head(_low)`, `chicken_beak`, `chicken_feather`, `chicken_feathers_low`, `glasses_frame_low`. Medium confidence, by role alone: `head_new_low` (chris_v4's LOD2/3 head, a new head texture) and `head_pocket` (chris's LOD1 head, which also draws chest pieces). The generic bodies of the same models are `upperbody`/`lowerbody`, `upper_body`/`lower_body`, `high_upperbody`, `low_lowerbody`, `upperbody_low` (not added).

### Shape

- **Library:** `DefaultLib` (1,191). `DefaultLib1` (14) and `DefaultLib2` (5) are XSI's renames of a clashing library on import. `MatLib` (3).
- **Material part:** `[a-z0-9_]`, starting with a letter. No space, dash, dot or `#` (XSI name rules; no tested form with those hit). Length 1–23, mostly 4–13. The likely casing is XSI's own (`DefaultLib`, `Material12`) and lower case for the artists' names.
- **Forms, by frequency:**
  1. XSI default `Material` / `Material<N>` (197 names, 1,880 entries). N is a counter across the scene, so a model's set has gaps (`material5, 8, 322, 324`); N goes up to 468.
  2. A single token: `lod`, `glass`, `roof`, `interior`, `wheels`, `teeth`.
  3. A token plus XSI's duplicate digit, with no separator: `wall1`, `hull2`. Suffix `1` (131) ≫ `2` (37) > `3`; `01`/`02` are rarer, and `_1`/`_01` are rare (27).
  4. Two tokens joined by `_` (445 have one), less often run together: `pristine_lod`, `ruin_wheel`, `head_low`, `window_yellow`, `woodfence`. Both orders occur (`lod_ruin` / `ruin_lod`).
- **Token vocabulary:**
  - parts: wall, roof, floor, window, door, frame, trim, details, interior, base, top, body, hull, wheel, tread, rotor, head, hair, eyes, teeth, mouth;
  - materials: wood, metal, concrete, brick, glass, chrome;
  - damage states: pristine, ruin, damage(d), destroyed, broken;
  - LOD: lod, lod1-3, low, high;
  - render role: alpha, emissive, transparent, reflection, lit, additive, blur, shadow;
  - colours: red, white, yellow, blue, green;
  - faction codes: an, ch, gr, oc, pr, vz;
  - model-name tokens: `corner8x16a`, `firehydrantred`, `wz10`, `md500`, `universitylibrary`.
- **Never repeated within a model** (0 of 3,007 models). The position in the MTRL list doesn't follow from the name.
- **Ruled out** (0 hits on the material's own model): unqualified names (41 k words and numbered words, 0 hits), the model or texture name plus a suffix, extension or path, Max defaults (`Material #N`, `NN - Default`), Maya defaults (`lambertN`, `blinnNSG` …).

## Other families (plaintext found)

- **Models:** lower case, `_`-separated, as `<area|global|faction>_[<bld|env|att|veh|hum|debris>_]<item>[NN|a-d][_vN]`: `caracas_bld_historical04`, `global_env_rockjungle06`, `oc_veh_semi_fueltrailer`, `pmc_hum_mattias_v2`. Source: world instance strings `_<template> 0x<id>` (in type `E6B81A54` files) resolve 1,101 of the 3,007 Models.
- **Textures:** the model name, or the model name plus `_nm` (normal map), `_lod`, `_roof` or `_01`. The UI textures are mixed case: `HUD_HQ_GR`, `MiniMap_Icon_Faction_AN`.
- **Bones:** `Bone_Head` (XSI-style CamelCase), FaceFX `bone_eyeball_left` ([skeleton.md](skeleton.md)). **Shaders:** `PgDiffSpecNormFP`. **Surfaces:** `Generic`, `Terrain_asphalt` (17 of 31 resolved). **Animations:** `global_env_treepalm_anim`, `All_Mi35_driverdoor_actionhijack_getin_section01failure_fb`.

## Name table

Names recovered so far, kept in the repo for the tools (the editor's name dictionary: [../editor.md](../editor.md#names)): `data/names.txt`, one name per line as written (the hash folds case), `#` comments; a leading `!` marks a **confirmed** name (seen as plaintext in the game's data or exe, or otherwise certain), an unmarked one is **derived** (a hash-breaking guess that matches: a dictionary / pattern hit, which can be a chance collision). The loader reads both alike; the editor makes no distinction; `data/material_names.csv` (its `name` column) for the materials. Add a recovered name there. Seeded 2026-12-26 with 164 stock model names from the template Names' tokens as `<prefix>_<type>_<token>` (prefixes from the named models, types `veh hum weapon att bld env prop debris`; 168 hits among the 1,922 unnamed hashes, ~5 expected by chance, 4 odd-looking ones dropped): `global_veh_hondacrx`, `vz_hum_solano`, `global_weapon_rpg`, … (not the sportbike `CAC9D01F`). 84 of them are confirmed: the exact name occurs as a token in the exe or a decompressed block of vz / shell / Loading / English.wad (texture paths, scripts); 80 stay derived. Added 2026-12-27: 78 names recorded in these notes (bones, FaceFX bones, weapon hardpoints, animation events and action states, node-state-machine commands and states, a TDB field, a GUI script, a texture), each checked against the note's hash or, where the note gives none, against the stock data; 24 confirmed, 54 derived. Names the exe holds as a whole string are left out, since the exe's strings resolve them anyway (`Bone_Head`, `OpenDoor`, `show`, …).

## Guessing grammar (next pass)

Test each candidate once, in lower case (the hash folds case), as `L.T` with L ∈ {`defaultlib`, `defaultlib1`, `defaultlib2`, `matlib`}. T is a token, `tok[_]tok`, or either followed by `1`-`9`, `01`-`05` or `_1`-`_5`. Tokens: the vocabulary above, plus the model's own name tokens and its textures' tokens. Count a hit only on a material of the model that inspired the candidate, and check it against the shader, surface and flags. Unresolved high-use hashes: `C6A252FB` (112 vehicle models, surface `0B55EAD7`, normal-mapped), `F7710FF0`, `E50E6EAF`, `C8E44E44` (city buildings, Metal or Concrete).

## OPEN

- 4,946 material names unresolved (presumably the same grammar with tokens not tried yet). The remaining channel names (above).
- 16 player-model hashes in our asset files: the LOD1 heads (`6BB3B010`, generic in 28 human models next to `head` and `head_low`; `B97F113E`, `0E8BB9FE`, `29203C90`, `35977A2C`), mattias_v2's LOD2/3 head `2B0DC273`, jen_v5's head piece `BEEB2F09`, the eye and teeth copies (`BEF5DB3E`, `E0F84F5B`, `B6BACC6D`; chris_chickensuit's upper and lower teeth `87490378`, `CA923C87`) and chris_chickensuit's chicken pieces (`D9BEA9B1`, `571E94E5`, `57B72146`). Ruled out for them: `head`/the names/the chicken tokens followed or preceded by any word of 1–5 letters, the dictionary, other libraries, `materialN` up to 3000.
