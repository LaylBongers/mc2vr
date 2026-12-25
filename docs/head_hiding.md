# Hiding the player's head (OPEN)

In first person ([first_person_camera.md](first_person_camera.md)) the eyes sit inside the character's head. Back-face culling and the 5 cm near plane hide most of it, but bits of the head mesh still show. Goal: the head is not drawn in the player's own view, still casts its shadow, and comes back whenever the player is seen from outside (third person, vehicles, cutscenes). This is the common full-body VR setup: a headless body for the owner's view, with the shadow kept (in engine terms, "owner no see" + "cast hidden shadow"). Game side: [reverse_engineering/object_visibility.md](reverse_engineering/object_visibility.md), [reverse_engineering/player_models.md](reverse_engineering/player_models.md).

## Approach (research 2026-12-25)

- **Mechanism: the material `hidden` flag, per instance.** It is the engine's only stock switch below object level that removes the scene and depth-prepass draws but keeps the shadow; stock data uses it for shadow proxies. The player instance gets its own copies of the head materials from the stock copy-on-write getter `RenderObject_GetOwnedMaterial` (as the stock material animation does; owned copies carry runtime flag `0x1000` and die with the instance), and `0x400` is toggled on them for first person / third person: a u16 write, no special safe point ([object_visibility.md](reverse_engineering/object_visibility.md#material-table)). Re-apply when the player's instance or its model changes (a costume change builds a new instance). Since the flag is set per instance at runtime, the shipped assets stay valid for third person.
- **What is hidden:** the head's own materials: face skin, mouth, hair, face detail, eyes, head gear. The head is a separate mesh in every player model, so the body stays whole; the head mesh includes the neck skin, so the cut is at the neck's base (y 1.41–1.65 m, vertices weighted to neck / chest / clavicles), below the collar.
- **Which materials: authored in the assets** (below): a patch_model gives each head material the mod's material flag `first_person_hidden` (serialized `0x1000`, unused by stock data and dropped by the stock unpack; the mod's `PgMaterial_UnpackFlags` carries it to runtime `0x8000`, [asset_pipeline.md](reverse_engineering/asset_pipeline.md#material-flags)). The runtime toggles `hidden` on the owned copies of the materials carrying it. Unmodded, the patched models behave as stock.

## Runtime

Built 2026-12-25, not verified live. Code: `reimpl/render/material_flags.cpp` (the engine change), `vr/head_hide.cpp` (the per-instance hide), `hooks/head_hide.cpp` (its frame hook); sites in [hooks.md](hooks.md).

- **Engine change:** `PgMaterial_UnpackFlags` is reimplemented (entry hook) with one line added: serialized `0x1000` → runtime `0x8000` (`game::kMaterialFirstPersonHidden`).
- **When:** the frame's `CamHuman_Update` ran its first-person view (it reports its target, `head_hide::on_first_person_view`). The camera table runs only the slot's current camera, so this is the on-foot camera actually rendered, in first person: not the `body_preview=orbit` view, a vehicle, a script (cutscene, QTE), ragdoll, binoculars or PDA camera. The test follows where the eyes are, not the HMD (the no-HMD fixed eye point is inside the head too).
- **Where:** a MidHook right after `CameraTable_FillLoop` returns (`0x004c993f`, game thread, once per frame) applies or clears.
- **Apply:** the character's scene instance (`Object_GetSceneInstance`; the vptr must be the RenderObject's `0x00bab0f0`, fatal otherwise; skipped until `+0x288` built). For each table entry whose material has `0x8000`: `RenderObject_GetOwnedMaterial` (a `game::Function` through the thunk, `{STK, EDI}`: the call shim covers the callee pop and EDI, no extra asm) and `|= 0x400` on the copy, recorded unless the asset already had `hidden`. Unflagged materials get no copy.
- **Clear:** leaving first person (or another character) clears only the recorded `0x400` bits; the copies stay until the instance dies.
- **Instance or model change:** each frame the applied instance is checked: the character still alive, `Object_GetSceneInstance` still that pointer, `+0x1e0` the same model, the recorded copies still in the table. If not, it is forgotten without touching it (it may be freed), and applied again to the new one.
- **Switch:** conf `head_hide=on|off` (default on; `conf/mc2vr.conf`). `off` skips the runtime entirely: no owned copies, no hidden flags, the head shows (the patched models and the `PgMaterial_UnpackFlags` change stay; unmodded they behave as stock). Logged as `headhide: head_hide=off …`. For A/B tests of the hide.
- **Log:** `headhide: applied | character … instance … model <hash> | N materials, F first_person_hidden, H hidden`, `headhide: cleared (<why>) | …`, `headhide: forgotten (…)`; once per model with no flagged material, `headhide: WARNING model <hash> has no first_person_hidden materials …`. The 10 s window: `headhide: window frames=… first person …, hidden … | applies … clears … forgotten … | max hidden … | now applied/off`.

## Assets

Built 2026-12-25: `assets/models/pmc_hum_*.toml`, `kind = "patch_model"`, one per player model ([mod_assets.md](mod_assets.md#model-patches); opt-in, needs the game data at build). Lists proposed by `mc2vr_assets suggest-head`; a material that head and body ranges both draw is left out (a flag would cut the body) and named in a comment of the model's file.

| model | flagged | left out (shared head/body) |
|---|---|---|
| mattias | 7: `head_mattias`, `teeth`, `hair`, `head_mattias_low` (LOD2/3 head, a mouth piece at LOD0), `hair_low`, `eyes`, `eyes_reflection` | `B97F113E` (LOD0 collar + LOD1 head) |
| mattias_v2 | 8 (incl. `B97F113E`: no collar) | — |
| mattias_v3 | 11 (incl. hat) | `0B451385` (hair + hood to the chest) |
| mattias_v4 | 9 (incl. glasses) | `B97F113E` |
| mattias_chickensuit | 10 (incl. the LOD2 chicken head) | `2BE6E4C6` (LOD0/1 chicken head + suit) |
| chris | 5 | `F4823640` (LOD1 head + LOD0 body) |
| chris_v2 | 7 | `98473D15` (glasses + a neck piece) |
| chris_v3 | 8 | `383E2319` (LOD2/3 head piece + LOD2 body) |
| chris_v4 | 9 | `98473D15` |
| chris_chickensuit | 12 | `BEF5DB3E`, `E0F84F5B` (eyes, also a rigid LOD1 mesh off the head), `57B72146` (chicken head + suit) |
| jen | 9 | `E4173F4B` (45 vertices at y 1.56–1.60: neck-weighted in LOD0, head-weighted in LOD1) |
| jen_v2 | 8 | `9475E9C0` (LOD2/3 head + a neck piece) |
| jen_v3, jen_v4, jen_v5 | 9 each | — |
| jen_chickensuit | 10 | `2BE6E4C6` |

- Every LOD0 face, mouth and eyes is flagged; the gaps are LOD1–3 heads, neck pieces and the chicken heads. Fix: split the draws in the patch_model (the head ranges onto a copy of the material), OPEN.
- The 51 head-weighted vertices of a body mesh are mattias_v2's coat collar (`C0EFBC10`, body: stays visible); chris_v4's face skin `47884297` is head-only once the clavicles count as seam.

## Rejected

- **Bone scale** in a bone controller: dropped at publish and in the node-matrix rebuild ([object_visibility.md](reverse_engineering/object_visibility.md#skinning-palette)); live-confirmed no effect.
- **Collapsing the head in the skinning palette** on the scene and prepass passes (redirect the op-2 palette pointer): works for any mesh, but 100–435 vertices per head range blend neck and head weights and would stretch into a stump. Also two emitter hooks and a palette kept alive until submit.
- **Node visibility, LOD masks, `Object.SetVisible`:** they remove the shadow too. **Instance alpha 0:** keeps the shadow, but for the whole body.

## OPEN

- Live: the runtime ([Runtime](#runtime)): the `applied` line on entering gameplay, `cleared` in a vehicle or cutscene and `applied` again after; `RenderObject_GetOwnedMaterial` called from the mod (contract verified statically: `[esp+4]` instance, EDI index, `ret 4`, preserves EBX/EBP/ESI/EDI/ECX).
- Binoculars and PDA keep the head (their cameras aren't first person): whether either view shows it.
- The player's model hash in a live run; the LOD the camera actually renders at eye distance (the collar material is the LOD1 head).
- Live: nothing of the head's inside shows once hidden; the shadow still has the head.
- **Arm distortion seen with it** (live 2026-12-25, HQ interior: arm and other bones over-extended, the undistorted mesh also showing as a cutout, snapping in and out). Live A/B: absent at HEAD and with `head_hide=off`, so the runtime hide triggers it. **Cause found statically (2026-12-25): a stock bug, the command-stream dedupe in SubmitToGPU** ([reverse_engineering/submit_to_gpu.md](reverse_engineering/submit_to_gpu.md#stream-dedupe)). In `pmc_hum_mattias`, body slot 3 is one skinned sub-batch with two draw ranges (materials 3 and 4) sharing one palette stream. Scene records sort by object depth key, then material index; material 3 gets its index in the depth prepass (the merged range), material 4 later in the scene. Between them in index order come the materials the prepass registered after material 3: stock, the head's merged `head_mattias` (slot 4, a skinned record with its own stream), then the rigid gear on the hip helpers (slots 18/19, material 12, stream-less). Stock order: body range 1, head (its stream runs), gear (rigid constants into c0–c95), body range 2 (stream ≠ last, so the palette uploads again): correct. Hidden head: body range 1, gear, body range 2, whose stream equals the last one run, so it is skipped and the range draws with the gear's constants as bone rows. That happens in the scene pass only; the depth prepass draws the body as one merged record with the right palette, hence the cutout. It snaps with the gear's frustum cull (looking down). **Fix:** our SubmitToGPU runs an upload-only stream again after a technique or pass change. Built, not live-verified: the distortion gone with `head_hide=on` in the same spot; `submit: stream reruns=` > 0 per window. If it persists, the next suspects: the shadow emitters' real-material branch for hidden materials (now taken by `head_mattias`/`teeth`/`head_mattias_low`), then the pose tear (`debug_pose_tear`, now counting only bones changed during the rebuild). OPEN until live.
- **Not this track, found with it:** the body solve accepted only the 116-bone `pmc_hum_mattias` skeleton. Closed: it now finds its bones by hash on any player skeleton ([skeleton.md](reverse_engineering/skeleton.md#bone-resolution)).
