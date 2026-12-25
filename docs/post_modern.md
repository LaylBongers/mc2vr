# The modern post chain and linear pipeline (`shading=modern`)

A deliberate look change, 2026-11-28. Since 2026-11-28 it has been part of `shading=modern`: one switch for the materials and the post chain (the separate `post` key was merged into it). It's the post chain's counterpart of `shading=modern` ([shaders.md](shaders.md#modern-shading-optional)). Classic is the game's chain as on the Xbox 360, with the PC fixes ([bloom.md](bloom.md)). Modern keeps the game's exposure, adaptation, local tone mapping, contrast levels, grain and grade, and changes three things:

- **Bloom: linear and energy-conserving.** `PgDownSampleFP2_modern` drops the `^2.5` curve and `PgBloomCombinerFP_modern` drops the `^0.4` undo, so the pyramid is a plain blur of the scene.
  - The combiner weights the levels towards the wide ones (0.35/0.3/0.2/0.15 instead of 0.6/0.3/0.08/0.02) for a broad, soft glow.
  - The composite lerps towards it at `imageParams.x` × `kBloomScale` (0.2), i.e. 4–5% at the authored Amount of 0.2–0.25. Classic lerps 20–25% of the way towards 1.2 × a power-mean blur.
  - The bloom's alpha, the neighbourhood luminance the local tone mapping divides by, is now a linear mean. Small bright sources raise it less, so they're compressed less and stand out.
- **A filmic highlight roll-off** (`PgToneMappingFP_modern`, `shoulder()`), in display space where the game clips: after its local tone mapping and contrast levels, unchanged below display 0.75 (`kShoulderStart`). Above that, the peak channel runs exponentially to 1 (slope 1 at the start, 95% of the way three widths above it). The other channels scale with it (hue-preserving), then desaturate towards white by how much was compressed (`kShoulderDesat`, PBR Neutral's 0.15). Values the game clipped now reach white with gradation, and a fire's core goes white instead of clipping per channel. At contrast levels 0.2 / 2.45, for a uniform area at a = luminance × exposure / adapted:

  | a | 0.5 | 0.8 | 1 | 1.5 | 2 | 4 |
  |---|---|---|---|---|---|---|
  | classic | 0.53 | 0.76 | 0.86 | 1 | 1 | 1 |
  | modern | 0.53 | 0.76 | 0.84 | 0.95 | 0.98 | 1.00 |

  - **Rejected versions:**
    - PBR Neutral on the exposed colour with a mid-tone match crushed the shadows: its toe offset is amplified ×2–2.5 by the game's contrast stretch (0.05 against 0.15 at a = 0.2).
    - A PBR Neutral shoulder before the contrast stage, asymptotic to the stage's white point, kept the shadows. But it pulled everything above display ≈ 0.69 down and left former whites at 0.9–0.95: "previous bright highlights appear strongly crushed down" (live, 2026-11-28, modern shading and post).
  - The game's measure is already a log-average: `PgLogLuminanceFP` writes ln(L) and L^2.5, and `PgExpAvgLuminanceFP` gives back their geometric and 2.5-power means, which the adaptation blends 0.9 / 0.1. So the auto-exposure needs no replacement.
- **The sRGB matrix:** the original's XYZ→RGB green row has 0.0722 for Z (the Rec. 709 luminance weight, a slip), where the sRGB inverse has 0.0415. That greens blue-heavy colours. Modern uses 0.0415; classic keeps the slip.

## Mechanism

- The three entries carry `kPostChain` in `hooks/shader_reimpl.cpp`. Their `modern` build follows `shading=`, and the three switch together, because the modern composite reads the modern pyramid and the linear scene. They are also bloom-chain passes, in the required fp16 bloom targets ([bloom.md](bloom.md)).
- **Device refusals** of any of our builds are fatal ([shaders.md](shaders.md)).
- The other bloom passes (FP3, the blurs) and the adaptation are shared by both modes.
- **Knobs:** `kBloomScale`, `kShoulderStart` and `kShoulderDesat` (`PgToneMappingFP.hlsl`), and the combiner's level weights. They are compile-time for now.
- **Checks:** classic is unchanged (`shader_equiv.py`, 0 of 351). `shader_iface.py --modern` keeps the modern builds within the originals' interfaces; its registry parser now allows trailing flags. `shader_equiv.py --modern-finite` finds no non-finite output where the original is finite.

## Not done

- **Linear lighting:** decoding textures as sRGB and encoding the output. It's wanted eventually; the shoulder works in the game's gamma-space values for now ([shaders.md](shaders.md#modern-shading-optional), "Shading stays in the game's gamma space").
- **Grain:** unchanged, so it's independent per eye. VR effects (vignette, chromatic aberration, DOF) are deliberately not added.

## The plan: a linear pipeline (decided 2026-11-28)

**Live, 2026-11-28:** the display-space roll-off is an improvement, but specular highlights still look "clamped to the sun colour instead of blowing out". The cause is in the design, not the calibration:
- The game's tone mapping compresses luminance only (xyY), so a highlight keeps the light's chromaticity at any brightness. The roll-off is hue-preserving too.
- The scene is lit in gamma space: textures and authored light colours aren't decoded. That flattens the range: the sun against the ambient is ~2.4 : 1 in gamma values, ~7 : 1 in linear.

More roll-off tweaks would be hacks. The fix is the pipeline. The modern look is one linear pipeline under `shading=modern`; `shading=classic` stays the faithful one. The steps:
1. **Census:** every shader drawing into the HDR scene buffer, ours or the game's, by pixel share and blend state (`debug_ps_census=all` → `ps_census_targets.csv`, category `scene`). It decides whether the buffer can hold linear light, or the game's own passes (additive particles, sky, clouds) force keeping it gamma-encoded with linear maths inside ours.
2. **Linear lighting in modern shading:**
   - decode the colour textures from sRGB;
   - linearise the authored colours (sun, ambient cube, local lights, material colours, vertex colours, fog);
   - write the buffer's encoding from step 1;
   - recalibrate the modern material constants analytically against classic mid-tones.
3. **A scene-linear display transform** in the modern composite: exposure from the game's adaptation, converted to linear; an AgX-type curve with a path to white; the game's grade in display space. Each environment's contrast levels are translated into the transform's parameters by `PgLtiBloom_EmitPasses`, derived to match classic's mid-tones, with no manual tuning. This replaces the display-space roll-off.
4. The bloom is already linear.

## The census (2026-11-28)

Desktop, modern shading, ~6 min, 2433 sampled frames; `ps_census_targets.csv`. Pixels drawn into the scene buffer per frame, with overdraw, 45 Mpix in total:

| Source | Share | Blend |
|---|---|---|
| Our receivers (PgDiff, terrain, vegetation, billboard trees, water) | 54.1% opaque, 1.5% alpha | — |
| `PgFXFP` (`shader3.bin@0x1dd0d0`), the effects: fire, explosions, smoke | 21.6% | premultiplied (one / inv-src-alpha) |
| `PgSkyFP` | 6.0% | opaque |
| `PgCloudRenderFP2` | 5.1% | alpha |
| `PgBlobShadowFP` | 4.6% | multiply (dest-colour / zero) |
| Scaleform shaders (solid colour, the colour-write-masked half included; cxform multiply) | ~5.3% | opaque, multiply |
| `PgDiffuseFP` | 1.3% | opaque |
| `PgHDRFlareFP` | 0.3% | additive |

**Verdict:** the scene buffer can hold linear light. The game's own contributors are a handful of small shaders. Each would get a linear counterpart (decode its authored colours and textures, write linear), as ours do. The blob shadows' multiply factor needs decoding too. OPEN: what the Scaleform draws into the scene buffer are (the in-world markers?).

**The effects' colour** (`PgFXVP`, `shader3.bin@0x1dd640`, read 2026-11-28):
- particle colour = vertex colour × |per-particle value|;
- the pixel shader then multiplies it by fog transmittance × **the sun colour** (`globalLightData[1]`) × `atmosphereData[6].x`, and adds inscatter × the sun colour × `atmosphereData[6].y`;
- a negative per-particle value drops the inscatter and zeroes the alpha, which under the premultiplied blend makes the particle **additive**: the flames.

So every effect, the flames included, takes the environment's sun colour. The Xbox does this too: the Remastered soft-particle work keeps this VS. It's right for smoke, but backwards for emissive fire, which goes dim and cool at night ("explosions and fire effects are affected by the different environment tones", live 2026-11-28). With the environment's grade and contrast applied to the whole frame on top, that is the "strong filter".

## Step 2: the linear pipeline (implemented 2026-11-28; not yet seen live)

`shading=modern` with the fp16 bloom targets (`shader_reimpl::linear_pipeline()`) makes the scene buffer hold linear light. 
- **Our receivers:** every modern family's `_modern` build (`MC2VR_SHADING_MODERN=1`, `reimpl/shaders/linear.hlsli`; [shaders.md](shaders.md#modern-shading-optional): one registry row per shader, classic and modern builds).
  - Colour textures and authored colours are decoded (^2.2, extended above 1): albedo, specular and emissive maps, the reflection cube, ambient, material colours and vertex AO. The vertex AO darkens only the ambient side, not direct light: a deliberate difference from classic ([shaders.md](shaders.md)).
  - **Diffuse:** each direct light's diffuse intensity is calibrated per pixel against the authored ambient a and the material's diffuse scale m0 (`materialData[0]`; 1 for terrain and decals): (c·m0 + a)^2.2 − a^2.2 (`linear_diffuse`). Classic is albedo·(c·m0 + a), so full light and full shadow reproduce the gamma-space sums for any m0; N·L and overlapping lights add linearly. Emulated (`PgFastFP_modern`, `PgDiffFP_modern`; sun 1.2 along N, a 0.35, albedo 0.5): the direct diffuse is 0.980 × the authored share at m0 = 0.8, 1 and 2.5 (the 0.98 is the energy split's 1 − F0); before the fold it was 0.884 / 0.980 / 1.308.
  - **Specular:** no authored sum to reproduce, so each light in its own form. A local light's is its decoded radiance, c^2.2 (`specular_light`). The sun's is its calibrated light (m0-free) times sun^2.2 / ((sun + a)^2.2 − a^2.2) (`sun_specular_light`): the decoded sun in full light, 0 in full shadow, the calibrated edge between. Emulated, a fire (1, 0.5, 0.15) at the lobe's peak (`PgDiffSpecFP_pl_modern`): the local specular equals the same light as the sun's exactly, by day, at night and without a sun. Before, the sun's ratio scaled every light's specular: ×(1.09, 1.63, 4.55) by day, ×(0.51, 0.59, 1.0) at night, 0 without a sun.
  - The atmosphere: in linear light since step 3's live run ([below](#the-atmosphere-in-linear-light)).
- **Water and refraction:** the `_modern` builds re-encode their scene reads (`scene_read`) and blend them as authored; refraction is `lin(tint) × scene`.
- **The game's effects** (`PgFXFP_modern`): linear output, premultiplied after decoding, clamped at 32.
  - The flames (flag 0) are emissive: the VS's transmittance × sun × scale term is divided by the sun colour (`globalLightData[1]`, declared at c9 where every receiver has it: uploaded by name, or still holding the receivers' value of the same view). Smoke keeps the sun's light.
  - The game's `PgFXVP` stays.
- **The game's other scene shaders:** a scene twin (`hooks/linear_scene`, `hooks/ps_output_decode`), the bytecode with its output decoded. It's bound under the game's state cache via the new core SetPixelShader hook (slot 107), while RT0 is the scene buffer. The twins are dropped at Reset and rebuilt on demand.
  - Per bind: one lookup of the object's creation record (`shader_reimpl::info_of`, a hash map) and one in the twin cache, keyed by object and creation serial; a shader created at a reused address gets a new twin.
- **Frames without the post chain** (menus, loading screens): the scene buffer holds linear light in every frame, since the receivers' builds are fixed at creation and the twins stay on wherever RT0 is the scene buffer. Without a composite, `LtiRenderer_EndSubmit` copies the scene buffer into the front (StretchRect, when RT0 isn't the front). That copy is replaced (`linear_scene::on_stretch_rect`, in the StretchRect hook): the scene buffer is copied into a carrier texture and drawn into the front through `LinearEncodeFP` (rgb^(1/2.2), saturated as the raw copy clamps). So menus look as authored, and a 3D scene drawn without the post chain is encoded too.
  - The same path runs on desktop and on the HMD, per pass. On the HMD the HUD layer is composited after `EndSubmit` and isn't affected.
  - **Difference:** menu Scaleform drawn into the scene buffer is twinned, so its alpha blending happens in linear light (exact for opaque pixels; translucent edges and panels blend slightly differently from the authored gamma blend). The alternative, twins off in frames without the post chain, would leave any receiver drawn in such a frame linear and unencoded.
  - Rejected: a per-frame receiver switch (impossible: one object per shader, chosen at creation).
- **The measure** (`PgLogLuminanceFP_modern`) re-encodes the texel, so the adaptation's authored ranges keep their units.
- **The step-2 composite** re-encodes the scene, the bloom and the DOF level before the game's curve (with the display-space roll-off). Step 3 replaces this with a scene-linear transform.
- **Checks:**
  - classic is unchanged: `shader_equiv.py --shadow lit` 0 of 351, `shader_iface.py` 0 of 351;
  - `shader_iface.py --modern`: 0 of 351 outside the originals' interfaces (cameraPos per `kAddsCameraPos`; `MODERN_ADDITIONS`: the effects' `globalLightData`);
  - `shader_equiv.py --modern-finite`: no non-finite output on plausible lights;
  - the twin patch (`tools/test/test_ps_output_decode.cpp` + `check_ps_output_decode.py`): all 405 ps_3_0 shaders of `shader3.bin` patched, each emulated exactly rgb^2.2 with alpha unchanged;
  - re-encoded linear against modern output, all-positive inputs, lit or shadowed: median luminance ratio 1.000 in every family, p10–p90 ≈ 0.85–1.09 (terrain up to 1.3), where light now adds linearly.
- **Live, 2026-11-28 (first run):** "a lot of areas very washed out, with sharp blotchy artifacts on extreme-angle terrain or buildings".
  - The log was clean: 346 linear builds substituted, the post chain modern, 15 scene twins, no refusals. (`hlslc` printed the compiler's messages only on failure then; it prints its warnings on success now, and a full rebuild has none.)
  - **Diagnosis** (static, unconfirmed live): grazing-angle GGX specular spikes. The output clamp caps them at 32^2.2 ≈ 2048 in linear light, which displays the same per pixel as the gamma pipeline's 32. But the bloom averages linear light, so a spike gives up to 512 at the /2 level: blocky blotches at bloom resolution. Many spikes over sunlit glossy surfaces lift the whole bloom into a haze, which reads as washed out. In the gamma pipeline they carried ~64× less.
  - **Fix:** the modern first downsample takes the luminance-weighted ("Karis") average (Jimenez, CoD: AW, 2014). Live (second run): the blotches are gone.
  - **Now exposure-relative:** each tap weighted 1/(1 + L/W), W the linear luminance of the display's white: 3 of the original's stops above the adapted level, W = 2^(3·2.2) × adapted^2.2 (where the modern composite's sigmoid reaches ~0.98). The first version used 1/(1 + L) in absolute scene units, which takes most of the glow from small lamps (by day, a lamp at 1–5 is 10–50× the adapted level).
    - The adapted value: `vr/adaptation` reads the persistent adapted luminance back each frame (a ring of three 1×1 SYSTEMMEM copies, locked without waiting three frames later), and the emitter uploads it into c1 of the first downsample's record (`adaptedLuminance`, `MODERN_ADDITIONS`). Before the first read: 0.25. Both eyes get the same value.
    - Emulated (`PgDownSampleFP2_modern`, one bright tap among three at the adapted mid grey adapted^2.2):

      | bright tap, adapted 0.3 | box | before | after |
      |---|---|---|---|
      | lamp 10× mid | 0.230 | 0.181 (79%) | 0.220 (96%) |
      | lamp 50× mid | 0.937 | 0.324 (35%) | 0.701 (75%) |
      | 100 | 25.05 | 0.423 (1.7%) | 2.19 (8.7%) |
      | spike 2048 (the clamp) | 512.05 | 0.427 (0.1%) | 2.37 (0.5%) |

      At adapted 0.1 (night) the lamps keep 96% / 75% and the spike 0.04%. A single tap's contribution is now bounded at about W/3 (2.4 at adapted 0.3) instead of about 0.43 in scene units.
    - OPEN, live: whether dense specular sparkle now lifts the bloom into a haze again (the specular anti-aliasing removes most of it at the source). The knob: `kKarisWhiteStops` (`PgDownSample.hlsl`).
- **Live, 2026-11-28 (second run):** still "significantly washed out". The screenshots show sunlit foliage and sand gone grey-white (desaturated), with deep shadows.
  - **Cause:** in an emulated full-sun `PgFastFP` (warm sun, bluish ambient, no fog), the linear build matched modern except in the darkest channel (0.441 against 0.378). The calibration (c + a)^2.2 − a^2.2 was also applied to the **specular**, which has no authored gamma-space sum: it roughly doubled the sun's specular (2.99 against its decoded 1.49). Over the decoded, darker albedos (0.48 → 0.2), that uncoloured veil lifts the dark channels: desaturation.
  - **Fix:** the sun's specular is scaled by its ratio sun^2.2 / ((sun + a)^2.2 − a^2.2). The dark channel is now 0.405 against modern's 0.378; the rest is the linear sum of the uncoloured specular and environment terms. Each local light now has its own form (decoded radiance, above). The first fix applied the sun's ratio to the summed specular, local lights included.
  - **The temp limit:** `tools/hlslc` retries a compile that fails only on X4505 with other schedulings (O3 + prefer flow control, O1, …) and reports the one used. Which variants compile at O1: [below](#geometric-specular-anti-aliasing-implemented-2026-11-30-not-yet-seen-live).
  - Live (third run, 2026-11-28): looking towards the sun is still "extremely desaturated, trees end up grey"; looking away is better. The view dependence points at the terms that grow towards the light: the Fresnel-weighted specular and environment reflection (the ambient cube as environment), and the atmosphere's inscatter, which is still applied in the authored gamma space. All of them then go through the game's contrast stretch (×2–2.5 around ~0.2), which amplifies any lift in the dark channels.
  - **Verdict:** further look tuning is deferred until the pipeline is complete. What remains are seams between the linear parts and the game's gamma-authored stages (the stretch, the atmosphere, the calibration, the ambient-cube environment), and constants tuned at those seams would need redoing once they're gone.
- **Log:** `shaders: the linear pipeline (shading=modern): N modern builds`, `… -> reimplementation, modern` per shader, and the `linear:` window line: scene binds, twinned binds, twins, ours, reused addresses, and `present copies (scene -> front) re-encoded R (N in frames without the post chain)`. Working: in menus and loading screens R > 0 and N = R (two per frame on the HMD, one per pass); in gameplay R = 0. A shader the twin patch can't take, a refused twin and a failed encode are fatal.

## Step 3: the scene-linear display transform (implemented 2026-11-29; not yet seen live)

`PgToneMappingFP_modern` now works on linear light end to end. The step-2 re-encoding, the game's local operator, its contrast stretch and the display-space roll-off are gone from it.
1. **Bloom:** the DOF level, the scene, and the Karis-weighted pyramid mixed in at `imageParams.x` × 0.2, all linear.
2. **Each channel through AgX's sigmoid:** the log2 encoding over [−12.47, 4.03] EV and the analytic polynomial in common use (`agx_curve`). It's applied per channel, without AgX's inset and outset matrices, as the original's stretch and clip act per channel:
   - bright colours keep their hue;
   - fire runs through yellow to white as its channels saturate one by one;
   - anything far above the adapted level goes white.
3. **Calibrated from the game's values**, no hand-set constants. The calibration depends only on `imageParams` and `filterParams`, so the CPU computes it once a frame (`reimpl/render/display_calibration.cpp`) and the emitter uploads it with the composite's other constants, as `displayTransform` in c8 (x_mid, positions per stop, saturation gain; `MODERN_ADDITIONS`). The adapted luminance stays a texture read. The sigmoid is one source for both sides (`agx_curve.hlsli`).
   - **Mid point:** a uniform area at the adapted level, a = `imageParams.y` × (1 + 0.2 × `imageParams.x`). The second factor is the original's bloom lerp on a uniform area.
   - **Exposure:** AgX's position x_mid gives the original chain's display value there (local operator → `imageParams.z` → contrast stretch, `classic_display`), via the curve's inverse (Newton; the curve is monotonic on [0, 1], slope ≥ 0.106).
   - **Contrast:** AgX's log-domain contrast k is scaled to the original's slope per stop there (central difference). The authored levels give k ≈ 2–2.6.
   - **Units:** offsets from the adapted level are counted in the original's stops, log2(channel)/2.2 − log2(adapted), since its exposure variable scales with the authored gamma-space value. The first build counted linear stops, which made the curve 2.2× too steep.
4. **The original's saturation gain:** its per-channel stretch also multiplies the colour around grey. The gain at the mid point (stretch × pre-stretch level / display level, ≈ 1.35) is applied around the luma.
5. **Then the game's grain and grade,** as in classic.

- **Rejected on the way** (emulated):
  - luminance-only mapping with a constant-luminance path to white turned a moderately over-bright red pink-white (1, 0.74, 0.74);
  - with PBR Neutral's whitening, fire went salmon (1, 0.64, 0.55);
  - AgX with its matrices kept the red pink (1, 0.53, 0.48), its channel crosstalk amplified by k ≈ 2.
- **End to end (emulated):** the original composite on a gamma scene against ours on the same scene decoded; adapted 0.3, `imageParams` (0.25, 0.4, 1), `filterParams` (0.15, 2):

  | input | classic | modern |
  |---|---|---|
  | grey −2 / −1 / 0 / +1 / +2 / +3 stops | 0.06 / 0.22 / 0.46 / 0.75 / 1 / 1 | 0.08 / 0.22 / 0.45 / 0.71 / 0.90 / 0.98 |
  | foliage (0.18, 0.30, 0.10) | 0.23, 0.50, 0.06 | 0.22, 0.45, 0.03 |
  | sand (0.62, 0.52, 0.38) | 0.84, 0.70, 0.45 | 0.72, 0.64, 0.48 |
  | bright red (1.6, 0.25, 0.15) | 1, 0.26, 0.09 | 1, 0.33, 0.11 |
  | fire (6, 3, 0.8) | 1, 1, 0.34 | 1, 1, 0.72 |

  Classic's greys are slightly green: its XYZ→RGB slip; modern's are neutral.
- The combiner still writes the bloom's luminance into alpha; the modern composite no longer reads it.
- **Why c8:** the first register after the composite's c0–c7. The only pixel shader in `shader3.bin` that declares it is the lens flare (`scaleset`, `@0x1ddf10`), whose block c0–c8 the composite already overwrites up to c7. The free lanes (`imageParams.w`, `projectParams.zw`) would have split one value over two of the original's constants.
- **Checks of the CPU calibration:**
  - `mc2vr_display_calibration_test` ([reimpl.md](reimpl.md#tests)): the sigmoid meets the original chain's level and slope over the authored ranges, and no input (NaN and infinities included) gives an out-of-range constant.
  - Emulated against the per-pixel calibration it replaced (200k trials per set, dark to HDR, adapted 0.01–1.4; script not kept): at most 5e-6 of display over the authored ranges, 1.3e-4 over far wider ones. The shader went from 229 to 68 arithmetic and control instructions.
- **Dead work left in:** the emitter always turns depth of field and motion blur off (`filterParams.w` = 1, zero velocity), so 5 of the composite's 8 texture reads (three scene taps, `depthMap`, `blurMap2`) don't affect the image. Dropping them would change the result by float rounding only.

- **Live, 2026-11-29 (step 3, first run):** looking towards the sun, geometry (camera-facing terrain too, not just grazing angles) looks much more desaturated than classic; the haze also needs its fix.
  - **Not the composite:** dim colours one and two stops down, and a hazy mix, come out within ~0.01–0.03 of classic in the end-to-end emulation.
  - **The receivers' environment reflection:** `PgFastFP` emulated with the sun behind the surface (ambient-lit only; bluish sky ambient 0.35/0.42/0.55, albedo 0.35/0.45/0.15):
    - classic 0.122/0.189/0.082 (saturation 0.56);
    - modern gamma 0.128/0.194/0.093 (0.52);
    - linear 0.133/0.198/0.124 (0.38).

    Lit from the camera side the three are close (0.64/0.63/0.57). Without the environment term the linear result is exactly classic's (0.122/0.189/0.081 by hand), so that term is the whole difference.
  - **Why:** the modern families reflect the ambient cube along R at the split-sum weight (F0 ≥ 0.04) with no specular occlusion. In linear light, a few percent of the sky over a dark albedo channel (blue 0.15 → 0.015 linear) outweighs the diffuse, and a sky-coloured veil covers everything lit mostly by ambient. In gamma space the same term was small next to the undecoded albedo.
  - **Corrected on checking:** specular occlusion would barely help. The AO families already scale the reflection by AO, which the rough-surface Lagarde formula approximates; and the vegetation has no occlusion data (the scrub VS computes its ambient straight from the cube; `PgMeshVP` passes only the vertex colour). For a rough dielectric under a uniform sky, the 2–2.5% reflection is physically right; over decoded albedos with tiny dark channels it desaturates. "Full shadow reproduces the authored look" was only the step-2 light calibration's reference point, not a requirement.
  - **Decided (2026-11-29):** departing from the authored look is fine if it looks good. The sky reflection keeps its physics, and the views towards the sun get two real fixes:
    - **Linear-light fog** (`output_colour`, every linear receiver): colour × extinction^2.2 + inscatter^2.2, which matches no fog and full fog. Authored-space fog added the haze before decoding and lifted the dark channels under strong inscatter: on the backlit case at extinction 0.6, 0.33/0.35/0.26 against 0.26/0.25/0.20 now. The haze's own colour is unchanged. Water, effects, sky and clouds followed: [The atmosphere in linear light](#the-atmosphere-in-linear-light).
    - **Foliage translucency:** tried (thin-leaf transmission on brush and billboard trees) and taken out again (2026-11-29). It only addressed leaves; revisit later, together with which `PgFastFP` draws are foliage.
- **Live, 2026-11-29:** terrain is "completely washed out" looking towards the sun, against the same spot looking away (screenshot pair).
  - **Cause:** that terrain is sunlit, not backlit, so the difference is view-dependent: the sun's specular lobe. Emulated `PgFastFP` (ground facing up, camera 15° above the horizon, sun 30° up): sun behind the camera 0.54/0.53/0.32 (saturation 0.41), towards the sun 0.68/0.66/0.52 (0.24). Classic is view-independent (0.40/0.40/0.24). Looking low towards the sun over flat ground, the facets that mirror the sun into the camera are the most common ones (n·h ≈ 0.99): the camera sits on the GGX lobe's peak (π·D 2.6 at α 0.6). Fresnel is evaluated per facet at l·h (0.38 here), so it was only 0.126, not near 1, but 13% of the peak is 0.33 of the incoming light, 2–8× the decoded albedo in the dark channels. With the sun behind, the camera sees the lobe's tail (0.017). Granular, porous ground (dirt, sand, soil) scatters mostly diffusely and backwards; a microfacet specular at F0 0.04 over-predicts its forward peak.
  - **Trial (2026-11-29): diffuse only for surfaces without specular data** (`diffuse_surface`, `PbrMaterial.specular` = 0): the terrain, `PgFastFP`, brush, billboard trees, decals, and the PgDiff families without Spec. Their specular (reflectance 0.04, roughness 0.6–0.8) was an invention of the modern shading; the game gives them none. They keep Burley diffuse (roughness-dependent retro-reflection) and the linear lighting, but lose the sun and lamp specular, the Fresnel split and the sky reflection. The PgDiff Spec families keep full PBR specular.
  - **Emulated after:** sun behind 0.54/0.52/0.29 (0.46), towards the sun 0.47/0.46/0.26 (0.45). Facing the sun is now slightly darker (Burley's retro-reflection), as rough ground is.
  - **Live (2026-11-29):** strong vibrancy on terrain and foliage, and distant mountains much darker and sharper; but perhaps too extreme next to objects that do have specular (roads).
  - **Second trial (2026-11-29): a low-reflectance natural material** (`natural_surface`, modern.hlsli; the PgDiff families without Spec inline). It uses Unreal's convention: F0 0.02 (as measured soil and vegetation) and the grazing reflectance tied to it, F90 = saturate(50 × 0.33 × F0) = 0.33, on the light's specular and on the environment fit's grazing term (`fresnel_schlick_f90`, `env_brdf_approx(…, f90)`). The F90 tie lowers every facet's reflectance off-angle too (at l·h 0.38: 0.126 → 0.048), which is what lowering F0 alone doesn't do. If dirt still looks too sheeny, the physical next step is a backscattering diffuse model for granular materials (Oren-Nayar or Hapke style), not more specular tuning.
  - **Pure emitters (2026-12-25):** an Emis variant whose authored diffuse is black (`materialData[0]` = 0: lamps, signs, glows, 118 stock materials in vz.wad; the gun panels, [gun_panels.md](gun_panels.md)) gets no specular (`m.specular = 0`, PgDiff.hlsl): in the originals such a material has no light response at all, and the natural surface had given it a sun / local-light sheen. Stock non-Spec materials' specular colour can't serve as the switch: it's arbitrary (0 in 410, white in 306 of 716 sampled PgDiffFP), classic never reads it.
  - **Glass (static 2026-12-25, OPEN, left as is):** vehicle glass is SpecMetalNorm (W8 windshield: IOR 1.5, texture alpha ~0.70) or SpecReflNorm (most car/van glass, alpha ~0.55); both shadings pass only 30–45 % of the background (authored). Emulated against classic: same alpha and luminance (±0.1) away from the sun glint, but near it modern is 2–3× brighter 20–30° off the mirror direction and raises the alpha over about twice the width. Causes: F0 = 0.04 + 0.25·tint saturates on glass (bright spec maps, specular colour 1–4: F0 0.29 W8, 0.17 van; real glass 0.04); and the alpha-raise rule counts the reflection coat (classic: the direct highlight only; ~+0.07 alpha). Proposed if wanted: Metal's F0 from the authored IOR (`materialData[2].w`, 0.04 for the W8; stock range 0–0.29), and the alpha rule from `direct.specular` only. Spec/Refl glass has no IOR (needs a glass marker). Verify with shader_equiv and a live classic/modern comparison of a W8 windshield in sun and shade.
  - **Facing the sun, saturation of the test ground** (numpy model of the BRDF; α 0.6 / 0.8):

    | Specular | α 0.6 | α 0.8 |
    |---|---|---|
    | full | 0.24 | 0.29 |
    | F0 0.04 with F90 = saturate(50·F0) | 0.24 | 0.29 |
    | F0 0.02, F90 0.33 | 0.31 | 0.37 |
    | F0 0.016, F90 0.26 | 0.33 | 0.38 |
    | diffuse only | 0.45 | 0.45 |

    With the sun behind, all of them stay 0.43–0.46. Emulated `PgFastFP_modern` with the natural material: 0.43 behind, 0.32 towards. OPEN: live verdict.

- **Builds:** classic and `_modern` only, one define (`MC2VR_SHADING_MODERN`; [shaders.md](shaders.md#modern-shading-optional)): 702 shaders. Without filtered fp16 targets classic covers `shading=modern`. `launch.sh` builds in parallel (`--parallel $(nproc)`): a full shader rebuild takes ~100 s on 32 threads.

## The atmosphere in linear light

Every atmosphere in the scene buffer now follows the receivers' rule (`atmosphere()`, `linear.hlsli`): colour × extinction^2.2 + inscatter^2.2. Authored-space haze then decoded lifted the dark channels under strong inscatter (towards the sun). Implemented 2026-11-29, not yet seen live.
- **Effects** (`PgFXFP_modern`): `TEXCOORD5` is transmittance × sun × scale, and a product decodes factor by factor, so the smoke is lin(texel × colour × `TEXCOORD5`) + lin(`TEXCOORD6`), with no need to separate T from the sun. The flames have no inscatter (the VS zeroes it), so they keep lin(colour × T × scale); the sun division and the premultiply are unchanged. Dark smoke (0.12/0.11/0.09) under sun 1.2/1.1/0.9 and haze 1/0.85/0.6: at T 0.6 the old build gave 0.205/0.143/0.065, now 0.138/0.096/0.045. T 1 and 0 are unchanged.
- **Water** (the three `PgWaterFP` builds, `PgWaterFPDWE`, `PgUnderwaterFP`): only the fog step moved. The surface (refraction, reflection, foam: authored, the scene reads re-encoded) is decoded, then fogged and clamped by `output_colour`. The shoreline fade is a coverage fade, so it now lerps linear light towards the scene as stored (`sceneBehind`), not towards the re-encoded read.
- **Sky dome** (`PgSkyFP_modern`, new). The original lerps `colorMap` (the scene copy) towards the sky colour by depth, from 0.8 to 0.99 × far. The sky colour is `PgSkyVP`'s inscatter along the dome ray, the atmosphere over nothing.
  - **The twin was wrong:** it read the copy, which holds linear light, as authored and decoded the lerp, so the scene behind came out decoded twice. At t = 0 that's scene^2.2: terrain at authored 0.30 showed as 0.07. The haze band hid it near 0.99 × far but not near 0.8 × far. That's a likely part of "distant mountains much darker" (live, 2026-11-29).
  - **Now:** the blend is an atmosphere, extinction 1 − t and inscatter t × sky: scene × (1 − t)^2.2 + (t × sky)^2.2. At t = 1 it's the sky decoded, as the twin gave it.
- **Clouds** (`PgCloudRenderFP1_modern`, new). Cloud render 1 lights the layer, then fogs it with `PgCloudRenderVP1`'s atmosphere (`TEXCOORD3` = T × sun × scale, `TEXCOORD4` = inscatter, the effects' form) into `mCloudOutRT`. Cloud render 2 (`PgCloudRenderFP2`) only copies that texture into the scene, alpha-blended.
  - The new build hazes by the rule, lin(colour × `TEXCOORD3`) + lin(`TEXCOORD4`), and **re-encodes** it, so `mCloudOutRT` keeps the authored encoding. FP2 stays a twin: decoding the colour and letting the hardware blend linear light is the right equivalent for a straight-alpha copy. The march, shading and alpha are the original's. `PgCloudGenFP1` writes density, not colour: untouched.
  - FP1 never draws into the scene buffer (census: `other` only), so its entry being "linear" never affects the twins.
- **Checks** (emulated against the originals, `shader_equiv.py`'s machine; script not kept):
  - receivers: `PgFastFP_modern` with (T, I) = its no-fog output × T^2.2 + I^2.2, to 1e-7;
  - effects, water (5 builds, shoreline at s 0 and 0.53), sky and cloud FP1: no fog and full fog equal the decoded original, and in between the rule holds (all to ≤ 1e-6 relative; the sky's t = 0 to 5e-5, as emulated at t = 1e-6);
  - cloud FP1 with zero inscatter at any T equals the original to 5e-7, alpha exactly, which checks the whole transcription;
  - flames: the rule without inscatter, alpha 0;
  - classic unchanged (0 of 351, both tools); `shader_iface.py --modern` 0 of 351 outside the interfaces; `--modern-finite` clean.
- **OPEN, the rule's energy:** it reproduces both endpoints exactly (no fog: the surface; over black: the authored haze). As a result, its weights in linear light, T^2.2 and (1 − T)^2.2, sum to less than 1. A surface the colour of the haze darkens in mid fog: at T 0.5 to 0.435 in linear light, 0.685 displayed.
  - The sky crossfade does the same over terrain that's already hazed towards the sky colour: a darker band before the horizon.
  - An energy-conserving form (s × T' + (1 − T') × F, with F = inscatter / (1 − T)) can't keep both endpoints exact. It's a decision for every user of `atmosphere()` at once. Look for the band live first.
- **OPEN:** `PgSkyFP_modern` replaces the shader in every target. The census saw it only in the scene buffer, but a water-reflection view drawing it would now get linear light. The receivers' modern builds have the same exposure.

## Geometric specular anti-aliasing (implemented 2026-11-30; not yet seen live)

Glossy GGX lobes (α down to 0.03) on normal-mapped, curved or distant surfaces alias: the normal varies faster than a pixel resolves, so highlights shimmer and leave single-pixel fireflies (the source of the bloom blotches the Karis average masks, worst under head motion in VR).
- **What:** every modern family with a GGX lobe (all PgDiff modern builds, terrain, PgFastFP, PgScrubLightFP, billboard trees, decals) widens its lobe's α by the screen-space variance of the final shading normal (`specular_aa_alpha`, `modern.hlsli`):
  - kernel² = min(2σ² (|ddx N|² + |ddy N|²), κ), α' = √saturate(α² + kernel²).
  - σ² = 0.25, κ = 0.18: the published constants (Tokuyoshi & Kaplanyan 2019, "Improved Geometric Specular Antialiasing", JCGT 8(3); after Kaplanyan et al. 2016, "Stable Specular Highlights"). No look knobs.
- **Where α' goes:** the lobe only. `PbrMaterial.alpha` is α' (direct specular from the sun and every local light), the environment fit takes √α', the Metal/Refl reflection mip α' × 6 (still capped at 1). `PbrMaterial.roughness` stays the material's √α, Burley's (diffuse filtering isn't the aliasing source).
- **Derivatives:** taken in the material setup (`dielectric()`, PgDiff's main), before `sun_visibility`'s `[branch]`. In the assembly: `PgDiffSpecSSSNormAmbOccRimFP_pl_sl_li_modern` has `dsx/dsy` of the mapped normal before the first branch; in `PgTerrainMeshFP_pl_sl_li_modern` fxc schedules them after the shadow band's `endif`, still at nesting depth 0 (defined).
- **Cost:** two gradients, two dot products, a sqrt. All 702 builds compile. At O1 (temp limit at O3), since the per-light specular form: `PgDiffSpecSSSNormAmbOcc(Rim)FP` in `_pl`, `_pl_sl`, and `PgDiffSpecSSSNormAmbOccFP_sl_li`, `PgDiffSpecSSSNormAmbOccRimFP_sl`. The `_pl_sl_li` variants schedule at O3.
- **Checks:**
  - classic: all 351 headers byte-identical to the pre-change build; `shader_equiv.py --shadow lit` 0 of 351, `shader_iface.py --shadow-band` 0 of 351;
  - modern with derivatives 0 (`shader_equiv`'s machine, `DERIVS_ZERO`), against the pre-change builds: 351 of 351 equal (worst 1.1e-9 relative); with the affine mock, the 337 GGX builds differ (the 14 others are byte-identical);
  - `shader_iface.py --modern` 0 of 351 outside the interfaces; `--modern-finite` (with and without `--derivs zero`): 0 on plausible lights, 773 on random light constants as before; family luminance ratios within 0.3%.
- **Numbers** (the BRDF in numpy, view and sun 30° either side of N, |ddx N| = |ddy N| = θ):

  | θ / px | α' (α 0.03) | peak | half-width | lobe albedo | α' (α 0.8) |
  |---|---|---|---|---|---|
  | 0 | 0.030 | 12.8 | 2.2° | 0.040 | 0.800 |
  | 0.03 | 0.042 | 6.4 | 3.1° | 0.040 | 0.801 |
  | 0.1 | 0.104 | 1.06 | 7.8° | 0.040 | 0.806 |
  | 0.3 | 0.301 | 0.125 | 23° | 0.035 | 0.854 |
  | ≥ 0.42 (κ) | 0.425 | 0.062 | 33° | 0.031 | 0.906 |

  The glossy peak falls and the lobe widens at near-constant energy (the drop at large α' is single-scatter GGX's own loss). A box-pixel average of the unfiltered lobe gives a higher peak than α' at θ 0.03–0.3 (9.7, 2.8, 0.39): the published σ² is conservative, trading some sharpness for stability.
- **OPEN, live:** shimmer and fireflies on glossy normal-mapped PgDiff (vehicles, panels) under head motion; whether close-up glossy highlights look softer; terrain/vegetation should look unchanged.

## OPEN

- **Sun flares aren't visible:** a PC side effect of the packed bloom, but the authored sun flare is very faint anyway. Evidence and numbers: [reverse_engineering/post_chain.md](reverse_engineering/post_chain.md#the-sun-flare). In modern, the scene twin's decode (^2.2) dims it further. If it's wanted there, give `PgHDRFlareFP` a modern build without the decode. The twin dims the lamps' flares (`FlareObject`) too; not compared live.

- **Live:** the look, and calibrating `kBloomScale` and the level weights. Then decide the default.
