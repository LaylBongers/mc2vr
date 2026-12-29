# Grab indicator rings

Rings at the grab points within reach of the hands, and the aim dots of a held throwable, on top of the scene and world-sized: `vr/grab_rings.{hpp,cpp}` draws them, the interaction core decides which ([interaction.md](interaction.md)).

## The set (core, update thread)

- At the end of every `step` the core builds an `Indicators` set from the result and publishes it under a seqlock (`interaction::indicators`, single writer, any reader). Inactive frames publish an empty set; a suspended hand, or both while the game disables grab, neither highlights nor counts for the range (both blocked: empty).
- **One ring per `Result::in_range` item** (the provider's `indicator` flag + a point + within `kIndicatorFadeRange` = 3 m of an unsuspended tracked palm, fading in to full at `kIndicatorRange` = 2 m), at `point`. The slot guns publish no point and no indicator, so the shoulders get no rings. `Interactable::indicator_when_active` shows a ring only while a hand's grab would activate it (the two-hand support point).
- **Not for held items:** an item equal to a hand's hold (provider, kind, id) gets none (the support point while the support hand grips it).
- **The highlight:** `active[h]` (the hand's candidate) moves the ring to where that hand would grab (`hand[h].point`, else `point`), bit *h* in `hands`. Both hands on one item: one ring (`hands = 3`) if their grab points are within 1 cm, else one per hand. So the support ring slides along the barrel segment to the off hand's grab spot once that hand is in reach; out of reach it sits at the segment's middle.
- **Aim dots** (`IndicatorKind::kAimDot`): for each hand with a published `Aim` (not suspended), `kAimDots` (8) points 0.3 m apart from the release point along the release direction (`aim_points` in the core: the one function a trajectory preview replaces), fading from 1 to 0.4 along the line ([body_slots.md](body_slots.md#the-by-hand-throw-body_slotthrower)).
- Each set carries its step's frame number and a `steady_clock` stamp (the snapshot age).

## Where in the frame

- `grab_rings::draw(pass)` in `submit_pass` (`reimpl/render/submit_to_gpu.cpp`), after `LtiRenderer_EndSubmit` / `end_view_type()` and right before `hud::composite(pass)`, in both passes: on top of the world, the post chain, the tone map and the world markers, under the HUD panel, before the capture ([stereo.md](stereo.md)).
- **Gating:** a headset frame (`view_rewrite::current_pose_id()`), a non-empty set no older than 100 ms (a pause or a load that stops the step leaves no rings hanging), and an eye camera for the pass.
- **One set per frame:** pass 1 reads it, pass 2 reuses it, so both eyes show the same rings even if the update thread publishes in between.

## Each eye's camera

- `view_rewrite::pass_eye_camera`: the `vp_camera::Camera` the pass's latest VS upload of an eye record was rebuilt with (kept with `g_active` in `on_view_upload`). Only main-pass HMD-stamped records are eye records ([view_rewrite.md](view_rewrite.md)), and both HMD views are built on the same camera with the same eye FOV, so whichever came last is the eye's main camera. The HUD records (1920×1080 target) never are. Reset per pass with the rest of the per-pass state.
- **Camera-relative projection:** each ring's offset from the eye `p − C` (in double, then float), and clip rows without translation: `aR + cF`, `bU + dF`, `F/2`, `F`. World coordinates around 1e3 m keep their precision. Clip z = w/2: depth is unused, so the view's depth terms don't matter, and anything in front of the eye is inside the volume. Rings behind the eye are skipped.
- **Billboards:** each ring is a quad of `2·1.2·r` metres, centred on its point, spanned by the eye camera's R and U: round, camera-facing, and world-sized, so it shrinks with distance. The 1.2 leaves room for the halo.

## Look

- `kRingRadius` = 3.5 cm (outer edge).
- **In range only:** white, 50 % opaque, a thin ring (inner edge at 0.86 r).
- **Highlighted:** opaque, thick (inner edge at 0.6 r), a 25–30 % filled disc, 15 % larger. White for either hand; always full opacity.
- A faint dark halo around each ring for contrast on bright scenes.
- **Aim dots:** solid warm discs (1, 0.85, 0.35), 90 % opaque, 0.3 of the ring radius (about 1 cm), with the halo.
- Colours are display-encoded: the front holds LDR display values ([post_modern.md](post_modern.md)).

## Shader (`vr/GrabRing.hlsl`)

- `GrabRingVP` (vs_3_0): the clip rows in c0–c3, uploaded with `device::set_vs_constant_direct` (past the view rewrite's tap).
- `GrabRingFP` (ps_3_0): an annulus distance field with alpha from `fwidth`, so the curve is anti-aliased in the 4× MSAA front, where geometry AA alone would leave it jagged ([msaa.md](msaa.md)). Output is premultiplied: ring over halo.
- Vertex: FVF `XYZ | DIFFUSE | TEX2` (position relative to the eye, colour, uv, shape: inner edge, fill, halo; inner 0 = a solid disc). One `DrawPrimitiveUP` triangle list, 6 vertices per indicator, at most `kMaxIndicators` (66: 50 rings + 16 aim dots).
- Created on first use through `device::create_vs_direct` / `create_ps_direct`, bound with `set_ps_direct`: no shader substitution, no scene twin. A refusal is fatal. D3D9 shaders aren't pool resources, so they survive Reset; they're released when a new device is hooked (`grab_rings::on_device`). No buffers.

## Render state

`hud::composite`'s pattern ([hooks.md](hooks.md)):
1. `CreateStateBlock(D3DSBT_ALL)`.
2. Remember the engine's RT0 and depth (`g_CurRenderTarget[0]`, `g_DepthStencilCache`).
3. Bind the front as RT0 with no depth surface: on top, and reversed-Z's translation isn't involved. Set a full-front viewport.
4. Set every used state explicitly: the shaders, FVF, Z off, premultiplied blend (ONE / INVSRCALPHA), no alpha test, cull none, no stencil or scissor, colour writes RGB only (the front's alpha stays the engine's), no fog, sRGB write, or clip planes, clipping on, solid fill, multisample AA on with a full mask.
5. Draw, in its own `BeginScene` only if none is open.
6. Rebind the engine's RT0 and depth through the device hooks, so scene MSAA maps them again.
7. `Apply` and `Release` the state block, then `reversed_z::reassert()`.

The device ends up matching the engine's `Dx9_*` caches, and nothing changes engine state inside the walk.

## Hand-off and lag

The set is built on the update thread. The render thread draws it with the eye camera of the frame it renders, usually one update frame later ([pacing.md](pacing.md): the update runs about a frame ahead). So a ring can be off a moving gun by up to one frame of its motion. Ground guns don't move; the support ring follows the held gun, which moves with the hand. If it shows: key snapshots by the frame the render draws, or move the support ring with the gun's render-time pose.

## Log

Every 10 s, while any ring frame happened:
`grab_rings: frames= drawn L/R= rings per eye avg L/R= max= highlighted= aim dots= per frame | snapshot age avg= max= ms | skipped: noCamera= stale= noSnapshot= noPose= | failures=`.
- `frames`: pass-1 frames with a fresh, non-empty set.
- `drawn L/R`: the eye passes that drew. Expected equal to `frames`.
- `noCamera`: an eye pass without an eye record. Expected 0 in gameplay.
- `noSnapshot`: a seqlock read that never got a consistent copy (4 tries). Expected 0.
- `failures`: a missing front, state block or draw. Expected 0.

## OPEN

- Live check: rings on nearby ground guns, visible through walls and objects; world-sized with distance; both eyes aligned (no doubled or swimming ring); the highlight follows the hand that would grab; the support ring when one hand holds a two-handed gun and the other is free, sliding to the grab spot in reach; no ring where the support hand grips; no rings at the shoulders; none over the pause menu or loads; no flicker or state glitches in the HUD or the world.
- Ring size, opacity and colours are first guesses.
- A dimmer pass for the occluded part of a ring (bind `render_outputs::depth()`, write the reversed clip z, set the logical ZFUNC; the hook flips it).
