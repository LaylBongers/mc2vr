# Bloom: linear in fp16 targets

The optional modern look built on top of it: [post_modern.md](post_modern.md).

A fix, 2026-11-17. A third-party RE note says the PC version "packed the bloom into 16-bit integers and lost most of the glow of fire, explosions and lights". Confirmed statically, and fixed. Code: `hooks/bloom_targets.{hpp,cpp}`, `reimpl/shaders/bloom.hlsli` and the six shaders below. The chain's passes: [reverse_engineering/post_chain.md](reverse_engineering/post_chain.md).

## The original

- **Targets:** `PgLtiBloom_CreateSurfaces` creates the pyramid (`BlurHSurface%i`, `BlurVSurface%i`, /2…/16) and `BloomCombinerSurface` as **A16B16G16R16**: 16-bit unsigned integers, [0, 1]. It ORs sampler flags 6 into them, i.e. LINEAR filtering with clamp ([reverse_engineering/texture_filtering.md](reverse_engineering/texture_filtering.md)). The luminance chain is fp16, flags 7 (POINT). Per-call facts are on the function's plate.
- **The packing:** HDR values y go in as 0.375·y for y ≤ 1, and as 0.375 + (y − 1)^(1/1.85)/255 above, up to y − 1 = 11957. Every reader unpacks: (8/3)·clamp(x, 0, 0.375) + (255·clamp(x − 0.375, 0, 0.625))^1.85, saturating at 11871.73. The constants are exact (8/3, 1/1.85, 1/255), so unpack(pack(y)) = clamp(y, 0, 11871.73).
- **The passes** (`shader3.bin`):
  - `PgDownSampleFP2` `@0x1d50a0`: a 4-tap box of the fp16 scene, then ^2.5 (the bloom curve), packed.
  - `PgDownSampleFP3` `@0x1d53e0`: a 4-tap box per further level.
  - `PgBlurHFP` `@0x7580` / `PgBlurVFP` `@0x80d0`: 9 taps at k·`blurScale`, weights 0.05/0.08/0.1/0.15/0.24/…, rgb only.
  - `PgBloomCombinerFP` `@0x6ee0`: 0.6·L0 + 0.3·L1 + 0.08·L2 + 0.02·L3 (`blurMap`…`blurMap4`), then ^0.4 to undo the curve. Alpha = its Rec. 709 luminance.
  - `PgToneMappingFP` `@0x24e990` (the composite): it unpacks `blurMap` (the combiner: bloom, and in `.a` the neighbourhood luminance its local tone mapping divides by) and `blurMap2` (a pyramid level, ^0.4 back, the DOF image).
- Each shader unpacks per tap, so the shader math loses nothing.

## Why the glow was lost

The GPU filters the packed targets bilinearly, so it blends packed values before any shader unpacks them. That happens:
- at the blur taps' fractional offsets (`blurScale` radius 0.4/0.8/0.45/0.95);
- where the combiner upsamples the /4…/16 levels;
- where the composite upsamples the combiner and `blurMap2`.

Because the unpacking is steep above 0.375, a blend undercounts the bright texel, and the excess above 1 vanishes whenever the blend lands below 0.375.
- **Example:** a fire texel at 100 blended 50/50 with black packs to 0.5·(0.375 + 0.05) ≈ 0.21, which unpacks to **0.57 instead of 50**.
- For a 50% blend, every value up to ~4600 loses all of its excess. The loss compounds over each pass.
- A dark texel blended with an ordinary one (≤ 1) is exact, so only the HDR part (fire, explosions, lights, sun glints) was lost.

## The fix

- **fp16 targets:** the device's CreateTexture (slot 23, `hooks/device.cpp`) turns an A16B16G16R16 render target created from inside `PgLtiBloom_CreateSurfaces` (by return address, `game::kBloomCreateSurfacesBegin/End`) into **A16B16G16R16F**. That's the same 64 bits per texel, and bilinear filtering is now linear.
- **Linear passes:** the six shaders above are reimplemented to read and store the values themselves (`bloom.hlsli`: `bloom_read` / `bloom_store` = clamp(…, 0, 11871.73), the packing's exact range). Everything else is the originals': the curve, the weights, the composite's tone mapping, grain and grade.
- **Together or not at all:** a linear pass into an integer target would clamp the bloom at 1. `bloom_targets::on_device` checks filtered fp16 render-target support at device creation. Without it, neither change is made: the formats stay, and the six registry entries (`kBloomChain`) keep the originals. If the device refuses one of our six, the log has an ERROR saying the chain is mixed.
- **Checks:**
  - `shader_iface.py`: the interfaces match.
  - `shader_equiv.py` (`BLOOM_CHAIN`, "[bloom linear]"): the original reads its packed inputs through its own packing and has its packed output unpacked; ours reads and writes the values. HDR mocks scaled ×1, ×30, ×3000 and ×20000 (the clamp). All six agree to < 1e-6, and `--perturb def` is caught on each.
  - **Pitfall found on the way:** the disassembler prints def constants to six digits. The composite's dither constant is (3 − √5)/2 to the last float bit, and `0.381966` moved the dither by a whole step at large `vPos.y`. Copy constants at full precision (`shader_equiv.f32` on the def tokens).
- **Log:** `bloom: linear, in fp16 targets` at device creation, and `bloom: target WxH created as A16B16G16R16F` per target (9 at start and after each Reset).

## The authored parameters

Static, 2026-11-17 (subagent, from disassembly). Each environment record carries the bloom settings, parsed by `FUN_00663800` from `BloomBlurRadius` … `BloomGrainyOpacity`. They go:
- into a store keyed by name, at `0x00df7e10`;
- then into the current environment A (`0x00dcc420`) and the target B (`0x00dccfb0`) when the environment switches (`FUN_004ec120`); record + X lands at environment + 0x10 + X;
- then A is blended towards B (`FUN_004edcc0`);
- then the result goes into the bloom object every update (`FUN_004eb450`, at A + (B − A)·t).

| Parameter | Bloom object field | Used as |
|---|---|---|
| BlurRadius | `+0x04` | the blur radius |
| Amount | `+0x08` | composite `imageParams.x`, the lerp towards 1.2 × bloom |
| TargetLuminance | `+0x0c` | `imageParams.y`, the exposure |
| AdaptiveLuminancePercent, Scale | `+0x10`, `+0x14` | adaptation |
| AdaptiveLuminanceMin, Max, MinKeyScale, MaxKeyScale | `+0x18`…`+0x24` | adaptation |
| ContastLimit, ContastMultiplier | `+0x28`, `+0x2c` | `filterParams.xy` |
| **Threshold, Multiplier** | none | **never applied** (~90%) |
| GrainyOpacity | none | blended but not applied; `+0x30` comes from elsewhere |

- **The evidence for Threshold and Multiplier:** the A↔B blend skips their slots (environment `+0x130`/`+0x134`), and the apply step goes straight from the radius to the amount. A byte scan of every code section finds no reference to their four addresses. The remaining doubt is a reader through a computed or VM-protected pointer.
- **Reading:** the data authors a thresholded, multiplied bright-pass, and the PC passes have no such input; their bright-pass is the fixed ^2.5 curve. What the console does with the two values is unknown.
- The `bloom: params` log line (`reimpl::bloom_report_window`) prints the bloom object's values and the current environment's unapplied threshold, multiplier and grain whenever they change.

- **Live values** (2026-11-28, desktop, classic, `bloom: params`, 6 changes in ~1 min): radius 0.5–0.56, Amount (mix) 0.2–0.25, exposure 0.35–0.5, adaptation min/max 0.01 / 1.4 then 0.8, contrast 0.14–0.215 / 1.9–2.45. Threshold and Multiplier were 0 / 0, then 1 / 1 (grain 0, then 0.5).

## Against the Xbox 360

The Mercenaries2Remastered project (`/home/laylb/Desktop/Mercenaries2Remastered`, `dll/src/bloom.c`, `bloom_shaders.h`; GPL, read for reference only, no code taken) compared the PC shaders with the Xbox 360's instruction by instruction.
- **Its bloom fix is ours:** the same three targets go to A16B16G16R16F (by patching the pushes) and the same six shaders lose the packing. Its passes keep the ^2.5 curve, the ^0.4 undo, the combiner weights, and the composite's lerp by `imageParams.x` towards 1.2 × bloom. They add no threshold and no clamp (ours keeps the packing's range, 11871.73).
- **So the Xbox bloom is this design too:** a lerp at Amount 0.2–0.25, not an additive glow. A subtle result is the intended look, and Threshold/Multiplier are unused on the Xbox as well. Not applying them is faithful.
- **Two further PC-only differences it lists** ([reverse_engineering/direct_light_clamp.md](reverse_engineering/direct_light_clamp.md) covers the third, the direct-light clamp):
  - **Eye adaptation:** `PgAdaptiveLuminanceFP` (`shader3.bin@0x2ae0`) ends in `mov_sat oC0` (checked), so the adapted luminance is clamped to 1. The Xbox doesn't clamp it, and the authored maximum is 1.4 in some environments. Fixed 2026-11-28: reimplemented without the clamp (`PgAdaptiveLuminanceFP.hlsl`; the 1×1 targets are fp16). Live 2026-11-28 (desktop, classic): substituted, no visual issues.
  - **The receivers' final colour:** the Xbox clamps at 32, the PC at 30000. Fixed 2026-11-28: ours clamp at 32 ([shaders.md](shaders.md#output-clamp)). Live 2026-11-28: no visual issues.

## OPEN
- **Live:** the look, especially fires, explosions, lights at night and sun glints. 2026-11-17, classic shading, desktop: "overall stronger lighting, but not anything standout". That fits the design: the composite lerps towards the blurred image by Amount rather than adding a glow, and the same blurred luminance divides the local tone mapping. The bloom's alpha also drives the local tone mapping, so bright neighbourhoods may now compress differently. Not compared against the console versions.
- **Low quality:** `shader3Low.bin` (`g_ScreenEffectsEnabled == 0`) isn't covered. Its packing passes would write into the fp16 targets, which stays consistent but has less precision than 16-bit integers. Whether that path runs the bloom at all is unknown.
- The half-size pass is the combiner by inference ([reverse_engineering/post_chain.md](reverse_engineering/post_chain.md)); the sampler bindings aren't checked.
