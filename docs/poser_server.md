# Poser server

`mc2vr_poser.exe` is a 64-bit Windows process that runs EgoPoser ([egoposer.md](egoposer.md)) on the CPU and serves body poses to the carrier over shared memory. It is the "EgoPoser" stage of [full_body.md](full_body.md#pipeline-planned). Retargeting onto the game skeleton is the next stage and isn't here.

- **Why a separate 64-bit process:** SIMD. x86-64 has 16 vector registers, and the forward pass is built for AVX2 + FMA. RAM isn't the reason (the model is about 20 MB).
- **Why not the GPU:** it would compete with the VR rendering. The game leaves many CPU threads idle.
- **CPU requirement:** AVX2 + FMA (Intel Haswell / AMD Excavator, or newer). Only the forward pass (`net.cpp`) is built with them. Without them the server exits at startup (`fatal: … AVX2/FMA`), which aborts the launch.

## Lifecycle

1. The launcher starts `mc2vr_poser.exe --game-pid <pid>` from the deploy dir, after the game is created suspended and before injection ([launcher.md](launcher.md#launch-sequence)). Both run in the same Wine prefix (the launcher's `CreateProcessW`), so their named objects are shared. A missing exe is fatal for the launch.
2. The server opens or creates the mapping and the event, loads `data\egoposer.weights` and `data\rest_joints.bin` (next to the exe), runs a timed self-test pass, publishes the rest skeleton, sets `ready` and signals the ready event (`common/poser_names.h`). The launcher resumes the game only after that.
3. It waits on the game's process handle and the samples event (100 ms timeout, heartbeat). When the game exits, the server exits.
4. On a missing or bad file (or a failed self-test) it sets `failed` plus an error code and exits nonzero, before the ready event: the launcher reports it and terminates the game. Later, the carrier treats a server that leaves `ready` or stops its heartbeat as fatal (`poser_link`, log.hpp's `fatal`).

The server creates the mapping; the carrier opens it after the launcher saw `ready`, and treats a missing mapping or a `size` other than its own as fatal.

## Shared memory (`src/common/poser_shm.hpp`)

One header is compiled by both builds. It holds fixed-width POD only, with `static_assert`ed offsets, so i386 and x86_64 agree (25344 bytes). The protocol version (4) is part of every object name (`common/poser_names.h`: `mc2vr_poser_v4_shm`, `_samples`, `_ready`). Bump it when the layout changes.

- **carrier → server:** `player_eye_height` (conf, below) and a ring of 128 `Sample`s. `Sample` is `tracking::Sample` as POD: STAGE poses for head (VIEW), grip L/R, aim L/R, with the XR location flags, the grid index, the XrTime and `kSampleGap`.
  - The carrier writes slot `n % 128`, then publishes `samples_written = n + 1` (release). Per frame batch it sets the auto-reset samples event once. It never waits.
  - The server copies each new sample and re-reads the counter. A copy is good if `written − i < 128`. Lapped samples are counted and skipped; the grid jump becomes a gap.
- **server → carrier:**
  - state, error, heartbeat, and counters: inferences, summed and last inference µs, samples consumed and lapped;
  - the `RestSkeleton` (parents, rest joints, eye and head-joint heights, and the grip → wrist rotation per hand as a quaternion with its wrist offset: [egoposer.md](egoposer.md#grip--wrist-ours-derived-2026-12-20)), valid once `ready`. The carrier's arm targets and wrist rotations use this mapping, so they are the ones EgoPoser was fed;
  - the `Body`, behind a seqlock (`body_seq` is odd while the server writes it). The reader copies, then rechecks the sequence.
- **`Body`:**
  - the sample it belongs to (`grid`, `time`: the grid time, which is the display time the sample's poses are predicted to), its `seq`, flags (`kBody*`: held or rest inputs, padded window), the scale used, and the number of real window frames (1..`kWindowFrames`);
  - the pelvis's global rotation before the temporal filter (`raw_pelvis_rot`), for the filter's diagnostics;
  - 22 joints, each with a global rotation, a local rotation (xyzw) and a position.
  - Global rotations and positions are in STAGE, unscaled. A joint's frame axes are SMPL's canonical ones: `R_stage = Wᵀ R_amass`, where +x = body left, +y = up and +z = forward at rest.
  - Local rotations are parent-relative. Joint 0's local rotation is its global one in the AMASS world.

Carrier API (`vr/poser_link`): `publish(sample)` and `flush()` (the producer: `tracking.cpp` on the frame thread; the no-HMD synthesis will call the same pair), `latest(Body&)` and `rest(RestSkeleton&)` (any thread, non-blocking).

## Feature builder (`src/poser/features.cpp`)

The contract is [egoposer.md](egoposer.md#per-frame-raw-features-54-built-by-prepare_datapy). Decisions taken here:

- **Inputs:** head = VIEW (the eyes), hands = the grip poses. Aim poses are ignored. A pose counts when both its valid bits are set (tracked or inferred).
- **Dropouts** (VR practice: no hand frozen in mid-air, no snapping):
  - **Head:** an invalid head holds its last valid pose (`kBodyHeadHeld`); head-tracking loss is the runtime's and compositor's to handle.
  - **Hands:** a grip that's invalid or inactive (lost, switched off, no input focus) relaxes from its last valid pose toward the rest pose beside the hip over 0.3 s (`kHandRelaxS`): (∓0.2, −0.6, −0.1) m from the head in its yaw frame, axes along that yaw; the model then predicts a hanging arm. A returning grip blends back over 0.2 s (`kHandReturnS`). A grip never tracked starts relaxed. Flags: `kBody*Held` while invalid, `kBody*Rest` when fully relaxed; `Body::hand_tracked[2]` (1 tracked, 0 relaxed) goes to the carrier.
  - Short occlusions need nothing: the runtime keeps an inferred pose valid.
- **Gaps:** a gap starts a new run. A gap is `kSampleGap`, the first sample, or a grid index that isn't the previous one + 1. The window's frames before the newest run's start are copies of its first frame. Those copies and the first frame itself get zero velocity and an identity rotation increment (`kBodyWindowPadded` while fewer than 80 real frames exist). So the server infers from the first sample on.
- **Conversion:** `p_A = s·W·p_X`, `R_head = W·R_view·diag(−1,1,−1)`, `R_wrist = W·R_grip·C`. Then come the joint offsets, in template metres:
  - head joint 15 = eyes + `R_head·o_head`, where `o_head` = J15 − eye midpoint, baked: (−0.002, −0.091, −0.065);
  - wrist = grip + `R_wrist·O`.
  - `C` and `O` per hand are derived from the template's hand and baked into `rest_joints.bin` ([egoposer.md](egoposer.md#grip--wrist-ours-derived-2026-12-20)).
- **Scale:** `s` = template eye height (1.683 m) / `poser_eye_height`. 0 means no scaling. Seated play comes later ([full_body.md](full_body.md#pipeline-planned)).
- After conversion: 6D rotations, `R_{t−1}ᵀR_t`, positions and their frame differences, then the spatial and temporal preprocessing, giving 80 × 60 floats. The window is rebuilt from the raw STAGE history (81 frames) on every inference, so a changed eye height applies at once. The math is in double.

## Inference (`src/poser/net.cpp`)

Our own fp32 forward pass; no ONNX Runtime.

- The weights are packed at load into 16-column panels. GEMM register tiles are 5 tokens × 16 outputs (10 accumulators); single-token rows use a 4-way split over K.
- Attention is per head over 40 keys. LayerNorm statistics are in double.
- The last layer computes keys and values for all tokens but only the newest token's query, attention, FFN and norms.
- **Measured:** 3.5 ms per pass on one thread (Ryzen 9 7950X3D under Wine; test mean 3542 µs, p99 3719 µs; the server's self-test logs its own number). That is about 64 GFLOP/s. It is within target, so the server doesn't multithread (`threads = 1` in the header).
- **Rate:** one inference per batch of new samples, on the newest. That's at most 60/s, about 21 % of one core.

## Temporal filter (`src/poser/filter.cpp`)

A one-euro filter (Casiez, Roussel & Vogel, CHI 2012) on the network's output, once per inference, before the body is solved: the form the EgoPoser repo uses ([egoposer.md](egoposer.md#temporal-smoothing-and-ik-the-authors-guidance)).

- **What.** Each joint's 6D rotation (the root orientation and the 21 local rotations, 22 × 6 values) is filtered as one signal: its speed is the norm of the smoothed 6D derivative, so the six components share one cutoff (the repo filters each component with its own). The filtered 6D is decoded with Gram-Schmidt like the raw one. 6D has no double cover, so no hemisphere handling is needed. The positions come from FK of the filtered rotations, hung from the tracked head joint as before, so nothing is filtered twice and the body stays rigid.
- **Per run.** The filter restarts when the window's real frames don't reach back to the previous inference (a gap, a grid jump, the first sample). Its step is the grid distance to the previous inference (the server infers once per batch, so an inference can skip a sample).
- **Why in the server, not the carrier.** The one-euro filter is defined on a uniformly sampled signal; the bodies are the 60 Hz stream it was derived on, and the repo filters per output frame the same way. The carrier's per-frame resample ([full_body.md](full_body.md#temporal-handling)) interpolates filtered bodies; filtering there would act on the 90 Hz mix of interpolation and extrapolation and make the lag depend on the frame rate.
- **Parameters** (`kFilterMinCutoff` 2.58 Hz, `kFilterBeta` 3.01 per (1/s) of 6D speed, `kFilterDCutoff` 1 Hz, Casiez's default), derived by `tools/egoposer_filter_fit.py`. It runs three synthetic 60 Hz streams through the Python feature builder and network twice, clean and with the published Lighthouse noise (white, per axis, sample-to-sample RMS 0.2 mm and 0.02°: Niehorster, Li & Lappe 2017, i-Perception 8(3)); the clean output is the reference:
  - quiet standing (head sway 0.3–0.8 cm at 0.2–0.7 Hz, postural sway being below 1 Hz), walking a 1.5 m circle at 1.1 m/s with arm swing, and reaching (arms raised overhead at 0.4 Hz, head turns ±45°, a 0.3 m crouch), 10 s each;
  - **min_cutoff** is where the standing output becomes noise-dominated: the lowest frequency at which the power spectrum of the noise-driven output (noisy − clean) reaches the clean output's (Welch, 256 samples). This is the cutoff criterion of residual analysis (Winter, *Biomechanics and Motor Control of Human Movement*, ch. 2). The crossover moves only to 1.9 Hz and 1.2 Hz at 3× and 10× the noise;
  - **beta** puts the cutoff at 6 Hz, Winter's cutoff for gait kinematics, at the walking stream's median joint speed (the filter's own speed estimate, 1.14 /s, a fixed point because that estimate depends on the filter's output). Walking motion is passed, not smoothed;
  - not a least-squares fit against the clean output: any causal filter's lag in motion costs more RMS error than the published noise does, so that optimum is no filtering at all. The lag reaches only the inner body, because the head, the hands and the planted feet are pinned to this frame's data in the carrier.
- **Effect** (fit, reproduced by `mc2vr_poser_test` through the C++ path). The noise jitter is the mean frame-to-frame change of the rotation from the clean output to the noisy one, over the 22 joints, in degrees per inference:

| stream | noise jitter raw → filtered | pelvis | lag on the clean output |
|---|---|---|---|
| standing | 0.0388 → 0.0070 (×5.5) | 0.0376 → 0.0067 (×5.6) | 51 ms (sway at 0.2–0.7 Hz) |
| walking | 0.0538 → 0.0173 (×3.1) | 0.0502 → 0.0212 | 18 ms |
| reaching | 0.0381 → 0.0121 (×3.1) | 0.0470 → 0.0162 | 17 ms |

- At this noise level the raw jitter is already small (EgoPoser amplifies input noise through its velocity features: [egoposer.md](egoposer.md#temporal-smoothing-and-ik-the-authors-guidance)). How large the live input noise is, controllers in the hand included, shows in the `filter:` log lines (raw against filtered pelvis rotation change).

## Body (`src/poser/body.cpp`)

1. 6D is decoded with Gram-Schmidt (the filtered 6D).
2. FK runs over the baked rest joints, with the pelvis at the origin.
3. The body is translated so joint 15 lands on the tracked head joint.
4. Positions are mapped back with `Wᵀ` and the scale undone.

## Files

`tools/egoposer_export.py` reads `data/egoposer/egoposer.pth` and `data/smplh/male/model.npz` (README "Full-body pose models"). It writes to `data/egoposer/` (formats are in its docstring):

- `egoposer.weights`: 48 named fp32 tensors, 16.5 MB.
- `rest_joints.bin` (v2): the 22 rest joints from `J_regressor · v_template` (betas 0), the parents, the eye midpoint (SMPL-H vertices 2800/6260), the sole height, and the grip → wrist `C` and `O` per hand. The server refuses any other version.
- `reference.bin` (v2): test vectors, each stream case also after the temporal filter (run over every sample's inference).
- `filter_streams.bin`: written by `tools/egoposer_filter_fit.py`, the filter's derivation streams (noisy and clean samples) and the fit's numbers, for `mc2vr_poser_test`.

These files derive from licensed models: they stay under `data/` and the deploy dir and are never committed. `launch.sh` runs the export if the outputs are missing, and deploys the two runtime files to `<deploy>/data/`.

`tools/egoposer_grip_check.py` validates the grip → wrist mapping through the Python feature builder and the network ([egoposer.md](egoposer.md#grip--wrist-ours-derived-2026-12-20)).

The checkpoint's keys are in the module's order with identical names, so the repo's positional load is the same as a load by name; the tool checks this. The reference forward pass is the repo's `AvatarNet`, vendored in `tools/egoposer_net.py` (MIT). The Python feature builder and FK are `tools/egoposer_features.py`, twins of the C++ ones. The export asserts that its preprocessing matches `AvatarNet.forward` (6.6e-7).

## Build

`cmake -B build/win64 -DCMAKE_TOOLCHAIN_FILE=cmake/x86_64-w64-mingw32.cmake && cmake --build build/win64` → `build/win64/bin/mc2vr_poser.exe` ([build.md](build.md)). The sources are `src/poser/` (the `mc2vr_poser_core` library plus `main.cpp`) and `src/common/`.

## Tests

- `mc2vr_poser_test` (x86_64, `wine build/win64/bin/mc2vr_poser_test.exe data/egoposer`): replays the reference stream (standing, walking a circle, a grid jump, a stall gap, a controller that is off at first, a left-hand dropout). It checks against Python and PyTorch:
  - features: max abs 3.0e-7;
  - network: max rel 9.9e-7 (abs 1.1e-6);
  - FK: rotation entries 1.5e-6, positions 5.8e-7 m;
  - flags and frame counts exact;
  - the temporal filter over every sample's inference against its Python twin (`OneEuro6D` in `tools/egoposer_features.py`): max rel 7.1e-7, the filtered body 9.9e-7 / 5.1e-7 m;
  - the filter on `filter_streams.bin` through the C++ path: the standing noise jitter reduced at least 5× (5.5×, pelvis 5.6×), the lag on the walking and reaching streams at most 20 ms (18, 17 ms), and the fit's numbers reproduced;
  - it also times the pass.
- `mc2vr_poser_link_test` (i386; `wine build/win32/bin/mc2vr_poser_link_test.exe build/win64/bin/mc2vr_poser.exe data/egoposer`): the real `poser_link.cpp` against the real server, across the architectures under Wine. It starts a stand-in game and publishes the stream one sample at a time, each waiting for its body, so the server infers every sample as the reference's filter run does. The published grip → wrist mapping equals `rest_joints.bin`'s (9.9e-8), the last body matches the filtered reference (3.4e-7 rotation entries, 2.4e-7 m) and its unfiltered pelvis the unfiltered one (8.5e-8), and the server exits with the "game".

## Logs

- `mc2vr_launcher.log`: `poser server started (pid=…)`, or the reason it wasn't started.
- `mc2vr_poser.log`:
  - shared memory opened/created, the files loaded (with the grip → wrist offsets), `self-test: forward pass N us … pelvis y …, feet y …`, `ready`, `player eye height … -> scale …`;
  - every 10 s, `window: samples (/s), lapped, inferences (/s), infer avg/max us`, `last body: grid, frames, flags, scale | pelvis, head joint, feet y` , `wrists vs fed (tracked hands): L avg … max … cm (n) R …` and `filter: pelvis rotation change per sample raw avg … filtered avg … deg (n steps)` (consecutive inferences of a run, per 60 Hz step: motion plus jitter, before and after the filter). That last one is the distance between EgoPoser's predicted wrists and the wrists it was fed (STAGE, player metric), over inferences whose hand is fully tracked. On exact inputs EgoPoser misses by 2–6 cm, up to 9 cm looking down; much more means wrist rotations it doesn't believe (a runtime grip pose off the spec's, for example).
  - `game exited; server exits`.
- `mc2vr_carrier.log`:
  - `poser: shared memory opened|created …; server <state>` at init, and state changes (`failed: <reason>`);
  - every 10 s, `poser: connected | published N (/s) | inferences N (/s), infer avg/last us | lag N grid samples | lapped | body seq flags frames`, then `poser: body (STAGE) pelvis … head joint … wrists … feet y …, scale`.
- **Expected in a live run:**
  - `connected`, published ≈ 60/s, inferences ≈ 60/s, infer ≈ 3–4 ms, lag 0–1 (the result belongs to the newest sample at publish time), lapped 0;
  - the body's head joint about 10 cm below and behind the HMD, wrists near the grips (the wrist joint sits 5.6–5.7 cm from the grip origin toward the forearm and 2.3–2.5 cm toward the back of the hand), feet y ≈ 0.05–0.14 while standing (EgoPoser's bias);
  - flags 0 once both controllers are tracked.

## OPEN

- The grip → wrist `C` and `O` are derived, not calibrated. Whether live runtimes put the grip pose where the spec says shows in the wrists-vs-fed line.
- The temporal filter's parameters rest on the published Lighthouse noise (an HMD on a tripod). The live input noise (controllers in the hand, the runtime's prediction about 33 ms ahead) is unmeasured: the `filter:` lines give raw against filtered on the pelvis; a standing-still window from a live run would let `tools/egoposer_filter_fit.py` take a measured noise level instead.
- `poser_eye_height` is a conf value. A calibration step (standing height from the HMD) and seated play come later.
- `latest()` is consumed by the pose writer ([full_body.md](full_body.md#retargeting-built)). When a grip drops out, the carrier weights its hand IK and wrist rotation by `hand_tracked` (aiming at the last valid grip), so the pin fades out to the served, relaxing arm and back in.
