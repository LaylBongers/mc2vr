# Hiding the player's head

In first person ([first_person_camera.md](first_person_camera.md)) the eyes sit inside the character's head. Back-face culling and the 5 cm near plane hide most of it, but bits of the head mesh still show. Goal: the head is not drawn in the player's own view, still casts its shadow, and comes back whenever the player is seen from outside (third person, vehicles, cutscenes). This is the common full-body VR setup: a headless body for the owner's view, with the shadow kept (in engine terms, "owner no see" + "cast hidden shadow"). Game side: [reverse_engineering/object_visibility.md](reverse_engineering/object_visibility.md), [reverse_engineering/player_models.md](reverse_engineering/player_models.md).

## Approach (research 2026-12-25)

- **Mechanism: the material `hidden` flag, per instance.** It is the engine's only stock switch below object level that removes the scene and depth-prepass draws but keeps the shadow; stock data uses it for shadow proxies. The player instance gets its own copies of the head materials from the stock copy-on-write getter `RenderObject_GetOwnedMaterial` (as the stock material animation does; owned copies carry runtime flag `0x1000` and die with the instance), and `0x400` is toggled on them for first person / third person: a u16 write, no special safe point ([object_visibility.md](reverse_engineering/object_visibility.md#material-table)). Re-apply when the player's instance or its model changes (a costume change builds a new instance). Since the flag is set per instance at runtime, the shipped assets stay valid for third person.
- **What is hidden:** the head's own materials: face skin, mouth, hair, face detail, eyes, head gear. The head is a separate mesh in every player model, so the body stays whole; the head mesh includes the neck skin, so the cut is at the neck's base (y 1.41–1.65 m, vertices weighted to neck / chest / clavicles), below the collar.
- **Which materials: authored in the assets** (below): a model override gives each head material the mod's material flag `first_person_hidden` (serialized `0x1000`, unused by stock data and dropped by the stock unpack; the mod's `PgMaterial_UnpackFlags` carries it to runtime `0x8000`, [asset_pipeline.md](reverse_engineering/asset_pipeline.md#material-flags)). The runtime toggles `hidden` on the owned copies of the materials carrying it. Unmodded, the overridden models behave as stock.

## Runtime

Built and verified live 2026-12-25 ([Verdict](#verdict)). Code: `reimpl/render/material_flags.cpp` (the engine change), `vr/head_hide.cpp` (the per-instance hide), `hooks/head_hide.cpp` (its frame hook); sites in [hooks.md](hooks.md).

- **Engine change:** `PgMaterial_UnpackFlags` is reimplemented (entry hook) with one line added: serialized `0x1000` → runtime `0x8000` (`game::kMaterialFirstPersonHidden`).
- **When:** the frame's `CamHuman_Update` ran its first-person view (it reports its target, `head_hide::on_first_person_view`). The camera table runs only the slot's current camera, so this is the on-foot camera actually rendered, in first person: not the `body_preview=orbit` view, a vehicle, a script (cutscene, QTE), ragdoll, binoculars or PDA camera. The test follows where the eyes are, not the HMD (the no-HMD fixed eye point is inside the head too).
- **Where:** a MidHook right after `CameraTable_FillLoop` returns (`0x004c993f`, game thread, once per frame) applies or clears.
- **Apply:** the character's scene instance (`Object_GetSceneInstance`; the vptr must be the RenderObject's `0x00bab0f0`, fatal otherwise; skipped until `+0x288` built). For each table entry whose material has `0x8000`: `RenderObject_GetOwnedMaterial` (a `game::Function` through the thunk, `{STK, EDI}`: the call shim covers the callee pop and EDI, no extra asm) and `|= 0x400` on the copy, recorded unless the asset already had `hidden`. Unflagged materials get no copy.
- **Clear:** leaving first person (or another character) clears only the recorded `0x400` bits; the copies stay until the instance dies.
- **Instance or model change:** each frame the applied instance is checked: the character still alive, `Object_GetSceneInstance` still that pointer, `+0x1e0` the same model, the recorded copies still in the table. If not, it is forgotten without touching it (it may be freed), and applied again to the new one.
- Always on in first person (no conf switch).
- **Log:** `headhide: applied | character … instance … model <hash> | N materials, F first_person_hidden, H hidden`, `headhide: cleared (<why>) | …`, `headhide: forgotten (…)`; once per model with no flagged material, `headhide: WARNING model <hash> has no first_person_hidden materials …`. The 10 s window: `headhide: window frames=… first person …, hidden … | applies … clears … forgotten … | max hidden … | now applied/off`.

## Assets

Built 2026-12-25: `assets/models/pmc_hum_*.toml`, `kind = "model"` (each head material's `flags` = stock + `first_person_hidden`), one per player model ([mod_assets.md](mod_assets.md#model-overrides); opt-in, needs the game data at build). Lists proposed by `mc2vr_packager suggest-head`; a material that head and body ranges both draw is left out (a flag would cut the body): listed here, not in the asset files (which carry no comments, [asset_library.md](asset_library.md#toml)); `suggest-head` names them.

| model | flagged | left out (shared head/body) |
|---|---|---|
| mattias | 7: `head_mattias`, `teeth`, `hair`, `head_mattias_low` (LOD2/3 head, a mouth piece at LOD0), `hair_low`, `eyes`, `eyes_reflection` | `B97F113E` (name unrecovered; LOD0 collar + LOD1 head) |
| mattias_v2 | 8 (incl. `B97F113E`: no collar) | — |
| mattias_v3 | 11 (incl. hat) | `DefaultLib.hair` `0B451385` (hair + hood to the chest) |
| mattias_v4 | 9 (incl. glasses) | `B97F113E` |
| mattias_chickensuit | 10 (incl. the LOD2 chicken head) | `DefaultLib.chicken_feather` `2BE6E4C6` (LOD0/1 chicken head + suit) |
| chris | 5 | `DefaultLib.head_pocket` `F4823640` (LOD1 head + LOD0 body) |
| chris_v2 | 7 | `DefaultLib.glasses_frame` `98473D15` (glasses + a neck piece) |
| chris_v3 | 8 | `DefaultLib.chris_bandana_low` `383E2319` (LOD2/3 head piece + LOD2 body) |
| chris_v4 | 9 | `DefaultLib.glasses_frame` `98473D15` |
| chris_chickensuit | 12 | `BEF5DB3E`, `E0F84F5B` (names unrecovered; eyes, also a rigid LOD1 mesh off the head), `57B72146` (chicken head + suit) |
| jen | 9 | `DefaultLib.choker` `E4173F4B` (45 vertices at y 1.56–1.60: neck-weighted in LOD0, head-weighted in LOD1) |
| jen_v2 | 8 | `DefaultLib.jennifer_head_low` `9475E9C0` (LOD2/3 head + a neck piece) |
| jen_v3, jen_v4, jen_v5 | 9 each | — |
| jen_chickensuit | 10 | `DefaultLib.chicken_feather` `2BE6E4C6` |

- Every LOD0 face, mouth and eyes is flagged; the gaps are LOD1–3 heads, neck pieces and the chicken heads. Fix: split the draws in the model override (the head ranges onto a copy of the material), [OPEN](#open).
- The 51 head-weighted vertices of a body mesh are mattias_v2's coat collar (`C0EFBC10`, body: stays visible); chris_v4's face skin `47884297` is head-only once the clavicles count as seam.

## Rejected

- **Bone scale** in a bone controller: dropped at publish and in the node-matrix rebuild ([object_visibility.md](reverse_engineering/object_visibility.md#skinning-palette)); live-confirmed no effect.
- **Collapsing the head in the skinning palette** on the scene and prepass passes (redirect the op-2 palette pointer): works for any mesh, but 100–435 vertices per head range blend neck and head weights and would stretch into a stump. Also two emitter hooks and a palette kept alive until submit.
- **Node visibility, LOD masks, `Object.SetVisible`:** they remove the shadow too. **Instance alpha 0:** keeps the shadow, but for the whole body.

## Verdict (live 2026-12-25)

- The patched model loads over the stock one; the player model in the run was `pmc_hum_mattias` (`0BBA3066`): 7 of 7 flagged materials hidden in first person, the shadow keeps the head, third person shows it.
- **Arm distortion seen with it** (arm and other bones over-extended, a cutout of the undistorted mesh): a stock bug the hidden head exposed, the command-stream dedupe in SubmitToGPU (a skinned body range drawn with the hip gear's rigid constants once the head's stream no longer ran between its two ranges; [submit_to_gpu.md](reverse_engineering/submit_to_gpu.md#stream-dedupe)). Fixed in our SubmitToGPU (an upload-only stream reruns after a technique or pass change; `submit: stream reruns=`); verified live: gone with the hide on.
- The body solve, found with it, finds its bones by hash on any player skeleton ([skeleton.md](reverse_engineering/skeleton.md#bone-resolution)).

## OPEN

- The shared head/body materials left unflagged per outfit ([Assets](#assets)): split the draws in the model override.
- The LOD1–3 head materials among them (e.g. mattias's `B97F113E`, the LOD1 head): which LOD the camera renders at eye distance.
- Binoculars and PDA keep the head (their cameras aren't first person): whether either view shows it.
