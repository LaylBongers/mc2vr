# Boat hull stencil (material flag `stencil_mask`)

Static, 2026-12-24 (plates: `MeshBatch_EmitDepthPrepass`, `MeshBatch_EmitShadow`, `MeshSubmesh_LoadPrmg`, `PgPrimitiveScratchRecord_Submit`, `ViewObject_DrawSubmeshes`, `PgPrimitive_SubmitToGPU`, `SkinBatch_*`). Flag table: [asset_pipeline.md](asset_pipeline.md#material-flags).

**Verdict:** a boat-hull stencil cut-out that the PC build never draws and nothing reads. It can't cause the water problems, and the mod can't break it.

## The data

- 15 stock models, all boats (INFO flags 0xb0): `civ_veh_boat_barco`, `civ_veh_boat_cigarette`, `civ_veh_boat_smallfishing`, `al_veh_boat_markv`, `global_veh_rib36`, the three `*_turbosquid` variants and 7 placed in cells (`c30237` … `c33248`; block names, vz.wad).
- One material per model with serialized 0x800 alone: PgDiffFP, texture `A3CD72A7`, surface Generic, no `cast_shadow` (12 are `42EC054A`; the others are `3B987BB9` and `C39DCEFF`).
- It belongs to a sub-mesh of its own, a **hull cap**: 4–46 vertices with position and normal only, flat and facing up (normal y = 1; 0.5 on two sloped caps). It spans the open hull at gunwale or deck height (barco: x ±1.86, z −8.0…5.2, y 1.03–1.24, inside a hull at y −0.64…4.62).
- **Merged list only:** each cap PRMG has 0 draw ranges and 1 merged range. No other material in vz.wad is merged-only, so the exporter put these there on purpose.

## The writer: unreachable

- `MeshBatch_EmitDepthPrepass` / `SkinBatch_EmitDepthPrepass` give a 0x4000 material record type 10. `PgPrimitiveScratchRecord_Submit` turns that into type 1, bucket 3, stencilMode 1. SubmitToGPU then sets STENCILENABLE, ALWAYS, REPLACE, ZFAIL KEEP, ref 1, write mask 1 (`0x00855ce6`).
- The rigid emitters for the scene, the depth prepass and the TINY variant walk the **draw ranges** (`+0x1b4/+0x1b8`). The shadow emitters walk the **merged list** (`+0x1bc/+0x1c0`), but only for `cast_shadow` materials, and the caps don't have it.
- **So no PC pass ever draws a cap:** no colour, no depth, no stencil. The type-10 path never runs on stock data. Presumably another platform's prepass walked the merged list.

## The readers: none

- The only plaintext scene stencil-state setter is SubmitToGPU (mode 1 as above; any other mode turns the stencil off). Searched: every `PUSH 52–59, 185–189` before a call (Dx9_SetRenderState, device +0xe4, others), every stream store of op 1 with a stencil state, and every static `{1, stencil state, value}` op-1 triple in the image. None test the stencil.
- **The only stencil test is the minimap's** (`GuiRenderer_EndSubmitMask`, op-1 stream; op-15 stencil clear: [gui_renderer.md](gui_renderer.md)).
- The water records (`FUN_00487610` surface, `FUN_00487ea0` depth pass into DepthBufferCopy) set no stencilMode. They inherit the scratch byte `0x01163738`: 0 after `PgPrimitive_Reset` and after `ViewObject_DrawSubmeshes`' reset (`0x00472f08`). Whether the `0x004736ac` path resets it was not checked; a leftover 2 would only drop motion blur. The stencil stays off either way.
- **Clears:** `LtiRenderer_BeginSubmit` clears TARGET|Z|STENCIL at the start of every pass. The shadow atlas clears Z|STENCIL to 0x80. The HUD target has a stencil clear of its own.

## stencilMode 2: no motion blur, not a stencil

`ViewObject_DrawSubmeshes` (`0x00472cdc`, `0x004736ac`) sets the scratch stencilMode to 2 when object byte `+0x14` has 0x10. SubmitToGPU then leaves the stencil off and uploads `blurAndTint.x` = 0 instead of 1 ([post_chain.md](post_chain.md)). So mode 2 is a per-object opt-out from motion blur.

## Mod side

Nothing to break. Checked anyway:
- the scene depth is D32S8, with stencil ([../depth_precision.md](../depth_precision.md));
- BeginSubmit's stencil clear runs every pass (`reimpl/render/begin_submit.cpp:86`);
- the reimplemented SubmitToGPU stencil block matches the original (`submit_to_gpu.cpp:328-344`);
- the reimplemented depth prepass keeps type 10 (`mesh_batch.cpp:121`); its cull can't drop a cap, because there is none to drop;
- the carrier's own draws restore the device state through state blocks.

## OPEN

- **VM code:** VM code (op 23, the water surface creation) can set render states without going through the plaintext setters. A live census of SetRenderState 52–59 (device slot 57) and Clear's stencil flag over a boat scene would settle it.
- **Stock look:** in the stock game (mod off), does water show inside a boat's hull? It should, if the above holds; then that is stock behaviour, not a VR bug.
- **Water leads unrelated to the stencil:**
  - the water reflection camera is mono ([../stereo.md](../stereo.md));
  - the height simulation may step once per pass ([../stereo.md](../stereo.md));
  - the reversed-Z water refraction, PgZPassWaterFP's negated `texkill` and the water depth pass have not been seen live ([../depth_precision.md](../depth_precision.md), [../shaders.md](../shaders.md));
  - the DepthBufferCopy `depthXform` is per eye ([../view_rewrite.md](../view_rewrite.md));
  - the op-13 DepthBufferCopy copy goes through the MSAA path ([../msaa.md](../msaa.md)).
