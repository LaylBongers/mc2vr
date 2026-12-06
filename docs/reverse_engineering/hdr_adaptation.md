# HDR eye adaptation

The engine's auto-exposure state lives in GPU surfaces of the bloom object. It is not mirrored on the CPU.

- **Surfaces.** `PgLtiBloom_CreateSurfaces` (`0x0074dea0`, called by the bloom constructor `PgLtiBloom_Create`, object 0x22f0 bytes, vtable `0x00bd4a14`) creates:
  - `_AdaptiveLuminanceSurface` (bloom `+0x22e4`) and `_pPrevAdaptiveLuminanceSurface` (`+0x22c4`): 1×1 fp16 RT textures;
  - `g_pAdaptiveDest` (`0x0117529c`): a 1×1 RT.

  At the creation log pushes the holder addresses sit in registers: `0x0074e83d` (ESI = `&adaptive`), `0x0074e9c3` (EDI = `&prev`).
- **Texture names** (base ctor `FUN_0046b610`, plate): `+0x22c4` is texture `PrevAdaptiveLumTex`, `+0x22e4` is view `AdaptiveLuminance`, `+0x22e0` is `Luminance` (the 1×1 measure).
- **Per frame** (commands built by `PgLtiBloom_EmitPasses`):
  1. render-command op `0x16` (= StretchRect, `0x00856c77`) copies prev (`+0x22c4`) → current (`+0x22e4`);
  2. the adaptation draw reads current (its `previousLuminanceMap`) and the measure, and writes the new value into prev, so **prev is the persistent value**;
  3. the composite's `luminanceMap` is current (material slot 1, inferred from the binding calls): the value *before* this frame's step, a one-frame lag;
  4. the timestep is `g_Dt` clamped to `[DAT_00beb198, DAT_00b92b58]`.
- **Initial value:** after each creation the bloom's slot 2 (`FUN_0074ed70`) emits one record that clears the measure and both adaptive textures (op 21).

## Stereo: one adaptation per frame

The chain is emitted once per frame and replayed per pass ([../stereo.md](../stereo.md)). Stock, the measure and the adaptation record ran in both passes (static, 2026-11-30): the adaptation stepped twice per frame (double speed, each step with the full clamped `g_Dt`), pass 2 measured the RIGHT image, and because pass 2's op 22 copied pass 1's new value, the RIGHT composite read one step ahead of the LEFT. The eyes differed whenever exposure was moving.

The fix (`vr/adaptation.cpp`, called from the replay walk in `reimpl/render/submit_to_gpu.cpp`):
- The emitter hands over this frame's targets (`adaptation::on_emit`): the four measure targets, op 22's pair.
- **Pass 1** runs everything: it measures the LEFT image and steps once, with the game's timestep.
- **Pass 2** skips the adaptation record whole (its op 22 must not run again), and runs the measure records without their draws (the 64×64 record's stream holds the op 12 that refreshes ColorBufferCopy after the flares).
- Records are recognised by their stream's head: op 22 with that pair; op 6 into a measure target, after an optional op 12.
- Nothing writes either adaptive surface between pass 1's adaptation record and pass 2's composite, so both composites read the same `luminanceMap`. Holds in both shading modes: the skip is per record, whatever the shaders.
- The Reset restore (`on_frame_begin`, [../render_resolution.md](../render_resolution.md)) writes the saved values before pass 1, unchanged. The creation-frame clear record still runs in both passes; it only exists on the hidden transition frame.
- **Frame flag:** `adaptation::post_chain_this_frame()`: whether this frame's build emitted the post chain (the build precedes its submit on the render thread; latched at `on_frame_begin`). False in menus and loading screens; the linear pipeline's present-path encode counts by it ([../post_modern.md](../post_modern.md)).
- **The adapted value on the CPU** (`adapted_luminance`): `+0x22c4` copied each frame start into one of three SYSTEMMEM 1×1 surfaces (`GetRenderTargetData`), locked with `D3DLOCK_DONOTWAIT` when its slot comes round again (three frames later; a copy not yet done is retried next frame). Its first channel feeds the modern first bloom downsample ([../post_modern.md](../post_modern.md)).
- **Log** (10 s): `adapt: stereo window frames=F emits=E | pass 1 ran: steps=S measures=M | pass 2 skipped: steps=K measures=N | exposure x y z w (reads=1) | per-frame adapted v (reads=R)`; R ≈ F when the per-frame read keeps up. Working: in gameplay E = S = K = F and M = N = 4F; the exposure (`+0x22c4` read back at a frame start, locked 8 frames later) moves within the environment's adaptation range. In menus without the post chain all but F and R are 0.

OPEN:
- The measure is the LEFT eye's alone. A combined measure of both eyes would be centred; not worth a second measure chain unless an asymmetric scene (one eye at a bright edge) shows it.
- Live check of the log line and of adaptation speed against stock (should now be half the stereo build's former speed, i.e. the game's own).
- **On device Reset** the surfaces are re-created at their initial value. The first frame after a Reset then measures about zero luminance from the fresh chain and, with a reset-sized timestep, drives the adapted value to about 0 (observed 0.257 → 0.000), followed by a slow climb: a full-white frame, then a bright image adapting down. The mod's fix is in [../render_resolution.md](../render_resolution.md).
- `adaptiveParams` / `minmaxAdaptiveParams` are shader constants (`AdaptiveLumShader_ResolveConstants`); scripting exposes `SetAdaptiveLuminanceScale/Percent` and `SetTargetLuminance`.
- **The adaptation pass** (`PgAdaptiveLuminanceFP`, `shader3.bin@0x2ae0`) saturates its result, so the adapted value can't pass 1, although environments author a range up to 1.4; the Xbox 360 doesn't clamp it. The mod's version doesn't: [../bloom.md](../bloom.md).
