# VR interactions (OPEN — core and indicators built, live checks pending)

One system for everything the tracked hands grab, hold, use and let go of: weapons today; steering wheels, grenades, the in-world PDA and emplaced guns later. Code: `src/carrier/vr/interaction.{hpp,cpp}` (the core), `vr/interaction_game.cpp` (its game side and the provider list). The first provider is the weapons ([weapons.md](weapons.md)). Body and hands: [full_body.md](full_body.md); controllers: [xr_session.md](xr_session.md#tracking).

## Split

- **Providers own the things.** Each frame a provider publishes its interactables and says what each hand holds of its own. It also makes the engine calls behind every decision: grab, draw, stow, drop and fire stay in `vr/weapons.cpp` and the reimplementations.
- **The core owns the hands.**
  - The input edges: grab with hysteresis (closes above 0.6, opens below 0.35) and fire (above the pad layer's 0x80).
  - The hold state machine.
  - Each empty hand's candidate: the highest priority, then the nearest grab point, ties going to publish order.
  - The prompt across both hands: the one that appeared last.
  - One per-frame `Result`, which the prompt, the logs and the indicators all read; the indicator set is published from it for the render thread.
- **Layering.** The core (`interaction.cpp`) uses no game types or calls. The game side builds the frame's input (`interaction_game.cpp`): the tracked character (player 0's human while `full_body::tracked_character()` is it), its palm hardpoints in the world (`game::human_hardpoint`), the STAGE head and grip poses the body was posed from (`full_body::stage_frame`), and the action values. It also hands the prompt to the game. Providers live wherever their engine knowledge is (`vr/weapons.cpp`).

## Provider contract (`interaction::Provider`)

Update thread, inside `step`, in this order each active frame:

1. `begin_frame(frame)`. This also runs on inactive frames (`frame.active` false); there, nothing else runs.
2. `suspended(frame)`: a reason, or none. Any provider's reason suspends every hand. While suspended:
   - presses are ignored and logged;
   - nothing is published, so there are no candidates and no prompts;
   - fire reads as released, so a held trigger gets its release edge;
   - releases still happen.
3. **Grips**, right hand then left. Per hand, on a grab edge:
   - release while holding → `release(hand, hold)`;
   - press with an empty hand → `activate(hand, item)` for its candidate;
   - press with nothing in reach → a log line naming the nearest miss of each kind.

   After a hand changes anything, the core re-gathers (`publish` and `held` again), so the other hand sees the new state in the same frame.
4. **Fire:** per hand, `use(hand, hold, fire)` with the core's edges (`down`, `pressed`, `released`) for what the hand holds.
5. `end_frame(frame)`.
6. **The result:** publish and held once more, then the candidates, then `release_prompt` for holding hands.

Other callbacks:
- `held(hand)` is the truth for a hand's hold. It is the provider's state, because the engine can put things into or out of a hand: loads, scenes, scripts. The core never caches a hold across frames.
- `prompt_text(kind, target)`, `kind_name(kind)`, `hand_note(hand)`: extra context for the grip log line.

**`Interactable`:**

| Field | Meaning |
|---|---|
| `kind`, `id` | The provider's names for it. |
| `priority` | The candidate choice. |
| `point` | A world grab point, if any: the indicator ring and the 2 m range. When the grab point varies by hand, this is the representative one. |
| `indicator` | Whether it gets a ring. |
| `prompt` | Whether grabbing it shows a prompt. |
| `reach` | For logs. |
| `hand[h]` | The provider's activation test: `ok`, the distance to the grab point (the tie-break), and where hand *h* would grab. |
| `provider`, `palm_dist`, `active[h]` | Filled by the core: the nearest tracked palm to `point`, and whether this item is hand *h*'s candidate. |

**Release is the holder's decision.** Interactables are what an empty hand can activate. What a release does (drop, stow, ammo add; later throw, let go of a wheel) is decided by the held object's provider, and `release_prompt` previews it. No case so far drops an object into another provider's receptacle; that would be a "socket" kind of interactable tested against the held object (OPEN, only when needed).

**Use = the fire action on the held object.** Fire isn't a gamepad trigger in this system: it's the hand's "use" of what it holds. Guns fire, and later a grenade would arm or a PDA would click. A hand holding nothing doesn't use anything.

## Input

- **OpenXR actions are the VR input layer.** The action set is semantic (`tracking::Action`):
  - `grab` (localized "Grab / hold"): Index and Touch squeeze value, Vive squeeze click, none on the simple controller;
  - `fire` ("Fire / use held item"): the trigger value; select click on the simple controller.
  
  The grip and aim poses stay as they are. Rebinding lives in the runtime (SteamVR's binding UI), so the mod has no rebinding of its own. Renamed 2026-12-22 from `grip` / `trigger`: any saved SteamVR rebinding of the old names is gone (none existed).
- **VR-native interactions read the actions directly.** Grab, hold, stow, draw, the support grip and per-hand fire (later steering, grenades, the PDA, emplaced guns) belong to this system. They call the engine functions that own each decision; nothing goes through the pad.
- **Game commands with no VR form** (jump, crouch, menu, vehicle controls…) stay on the game's logical pad layer, through one table: semantic action → logical pad id (`kBindings` in `vr/controls.cpp`). The table is merged in the reimplemented `PadState_UpdateMasks` ([input_injection.md](input_injection.md)). Today it has one entry: right `fire` → RT while a temporary weapon (the airstrike designator) is in hand. The weapons provider suspends the hands for exactly that condition, so the two never both act on the trigger. New buttons (jump, use) join the action set and this table.

## Per-frame result (`interaction::result()`)

- **Frame:** `active`, `character`, `suspended`.
- **Per hand:**
  - `grab` / `fire` held;
  - `held` (provider, kind, id);
  - `candidate` (an `items[]` index: what a grab would activate now);
  - `prompt` (the candidate's, or the held object's release preview).
- **Shown prompt:** `prompt` and `prompt_hand`, the newest of the two hands' prompts.
- **Items:** every published `Interactable`, with `palm_dist` and `active[h]`. `Result::in_range(item)` selects the indicator set: a ring with a point within `kIndicatorRange` (2 m) of a tracked palm.
- **Prompt out:** `interaction::on_context_action`, called from the reimplemented `Player_SetContextAction`. For the tracked character, the shown prompt replaces the offer under id 18 with the provider's text. A changed prompt re-sends even on the same (id, target) ([weapons.md](weapons.md#intent-prompt)). The weapons provider separately drops the vanilla pickup offer (`weapons::on_context_offer`).
- **Timing:** once per frame, before `Player_FrameUpdate` (the `0x004c9811` MidHook, `hooks/weapons.cpp`). The hand positions come from the last attachment pass, the stage poses from the previous body update.

## Logs

- **Each grab edge:**
  - `interaction: <hand> grip press|release (empty | holding <kind> <id>) | <provider notes> | frame N`. The weapons note is the slot zone and the hand's position from the HMD.
  - A press that activates: `-> <kind> <id> (priority P, d m)`.
  - A press that finds nothing: `-> nothing in reach (nearest: <kind> <id> d m (reach r), …)`.
  - `interaction: <hand> grip press ignored: <reason>`.
- **The provider's own lines follow:** grabbed, drew, stowed, two-hand grip start…
- **Every 10 s:**
  - `interaction: frames= suspended= | grip presses R/L= releases= activations= ignored (suspended)= | nothing in reach= (nearest beyond reach d m <kind>) | prompt frames: <kind>=…`;
  - `controls: player pad frames= merged= | right fire -> RT (temporary weapon) down frames=`.

## Indicators (built 2026-12-22, live check pending)

Rings at the grab points within reach of the hands: `vr/grab_rings.{hpp,cpp}` draws them, the core decides which. Wanted (user, 2026-12-22): on top of the scene, world-sized (perspective scaling, not a constant screen size), one per `Result::in_range` item, the item a hand would activate highlighted per hand, none at the shoulder slots.

### The set (core, update thread)

- At the end of every `step` the core builds an `Indicators` set from the result and publishes it under a seqlock (`interaction::indicators`, single writer, any reader). Inactive and suspended frames publish an empty set.
- **One ring per `Result::in_range` item** (provider's `indicator` flag + a point + within `kIndicatorRange` = 2 m of a tracked palm), at `point`. The provider decides: the slot guns publish no point and no indicator, so no shoulder rings.
- **Not for held items:** an item equal to a hand's hold (provider, kind, id) gets none. Today that is the support point while the support hand grips it.
- **The highlight:** `active[h]` (the hand's candidate) moves the ring to where that hand would grab (`hand[h].point`, else `point`), bit *h* in `hands`. Both hands on one item: one ring (`hands = 3`) if their grab points are within 1 cm, else one per hand. So the support ring slides along the barrel segment to the off hand's grab spot once that hand is in reach; out of reach it sits at the segment's middle.
- Each set carries its step's frame number and a `steady_clock` stamp (the snapshot age).

### Where in the frame

- `grab_rings::draw(pass)` in `submit_pass` (`reimpl/render/submit_to_gpu.cpp`), after `LtiRenderer_EndSubmit` / `end_view_type()` and right before `hud::composite(pass)`, in both passes: on top of the world, the post chain, the tone map and the world markers, under the HUD panel, before the capture ([stereo.md](stereo.md)).
- **Gating:** a headset frame (`view_rewrite::current_pose_id()`), a non-empty set no older than 100 ms (a pause or a load that stops the step leaves no rings hanging), and an eye camera for the pass.
- **One set per frame:** pass 1 reads it, pass 2 reuses it, so both eyes show the same rings even if the update thread publishes in between.

### Each eye's camera

- `view_rewrite::pass_eye_camera`: the `vp_camera::Camera` the pass's latest VS upload of an eye record was rebuilt with (kept with `g_active` in `on_view_upload`). Only main-pass HMD-stamped records are eye records ([view_rewrite.md](view_rewrite.md)), and both HMD views are built on the same camera with the same eye FOV, so whichever came last is the eye's main camera. The HUD records (1920×1080 target) never are. Reset per pass with the rest of the per-pass state.
- **Camera-relative projection:** each ring's offset from the eye `p − C` (in double, then float), and clip rows without translation: `aR + cF`, `bU + dF`, `F/2`, `F`. World coordinates around 1e3 m keep their precision. Clip z = w/2: depth is unused, so the view's depth terms don't matter, and anything in front of the eye is inside the volume. Rings behind the eye are skipped.
- **Billboards:** each ring is a quad of `2·1.2·r` metres, centred on its point, spanned by the eye camera's R and U: round, camera-facing, and world-sized, so it shrinks with distance. The 1.2 leaves room for the halo.

### Look

- `kRingRadius` = 3.5 cm (outer edge).
- **In range only:** white, 50 % opaque, a thin ring (inner edge at 0.86 r).
- **Highlighted:** opaque, thick (inner edge at 0.6 r), a 25–30 % filled disc, 15 % larger. Tinted per hand: left light blue, right light orange, both hands white.
- A faint dark halo around each ring for contrast on bright scenes.
- Colours are display-encoded: the front holds LDR display values ([post_modern.md](post_modern.md)).

### Shader (`vr/GrabRing.hlsl`)

- `GrabRingVP` (vs_3_0): the clip rows in c0–c3, uploaded with `device::set_vs_constant_direct` (past the view rewrite's tap).
- `GrabRingFP` (ps_3_0): an annulus distance field with alpha from `fwidth`, so the curve is anti-aliased in the 4× MSAA front, where geometry AA alone would leave it jagged ([msaa.md](msaa.md)). Output is premultiplied: ring over halo.
- Vertex: FVF `XYZ | DIFFUSE | TEX2` (position relative to the eye, colour, uv, shape: inner edge, fill, halo). One `DrawPrimitiveUP` triangle list, 6 vertices per ring, at most `kMaxIndicators` (50) rings.
- Created on first use through `device::create_vs_direct` / `create_ps_direct`, bound with `set_ps_direct`: no shader substitution, no scene twin. A refusal is fatal. D3D9 shaders aren't pool resources, so they survive Reset; they're released when a new device is hooked (`grab_rings::on_device`). No buffers.

### Render state

`hud::composite`'s pattern ([hooks.md](hooks.md)):
1. `CreateStateBlock(D3DSBT_ALL)`.
2. Remember the engine's RT0 and depth (`g_CurRenderTarget[0]`, `g_DepthStencilCache`).
3. Bind the front as RT0 with no depth surface: on top, and reversed-Z's translation isn't involved. Set a full-front viewport.
4. Set every used state explicitly: the shaders, FVF, Z off, premultiplied blend (ONE / INVSRCALPHA), no alpha test, cull none, no stencil or scissor, colour writes RGB only (the front's alpha stays the engine's), no fog, sRGB write, or clip planes, clipping on, solid fill, multisample AA on with a full mask.
5. Draw, in its own `BeginScene` only if none is open.
6. Rebind the engine's RT0 and depth through the device hooks, so scene MSAA maps them again.
7. `Apply` and `Release` the state block, then `reversed_z::reassert()`.

The device ends up matching the engine's `Dx9_*` caches, and nothing changes engine state inside the walk.

### Hand-off and lag

The set is built on the update thread. The render thread draws it with the eye camera of the frame it renders, usually one update frame later ([pacing.md](pacing.md): the update runs about a frame ahead). So a ring can be off a moving gun by up to one frame of its motion. Ground guns don't move. The support ring follows the held gun, which moves with the hand. Fix if it shows: key snapshots by the frame the render draws, or move the support ring with the gun's render-time pose.

### Log

Every 10 s, while any ring frame happened:
`grab_rings: frames= drawn L/R= rings per eye avg L/R= max= highlighted= per frame | snapshot age avg= max= ms | skipped: noCamera= stale= noSnapshot= noPose= | failures=`.
- `frames`: pass-1 frames with a fresh, non-empty set.
- `drawn L/R`: the eye passes that drew. Expected equal to `frames`.
- `noCamera`: an eye pass without an eye record. Expected 0 in gameplay.
- `noSnapshot`: a seqlock read that never got a consistent copy (4 tries). Expected 0.
- `failures`: a missing front, state block or draw. Expected 0.

### Still open

- Live check, the list: rings on nearby ground guns, visible through walls and objects; world-sized with distance; both eyes aligned (no doubled or swimming ring); the highlight follows the hand that would grab (tint per hand); the support ring when one hand holds a two-handed gun and the other is free, sliding to the grab spot in reach; no ring where the support hand grips; no rings at the shoulders; none over the pause menu or loads; no flicker or state glitches in the HUD or the world.
- Ring size, opacity and colours are first guesses.
- A dimmer pass for the occluded part of a ring (bind `render_outputs::depth()`, write the reversed clip z, set the logical ZFUNC; the hook flips it).

## OPEN

- **Live:** the regression run below, after the move of weapons onto the core ([weapons.md](weapons.md)). Its check list is the weapons behaviour: grab/drop, draw/stow/ammo add per hand, the return rule, two hands, the support grip and its priority, prompts, scenes, saves, the designator.
- **Indicators:** built, live check pending ([Still open](#still-open)).
- **Reviewer check** (user, 2026-12-22): whether this design fits what got built, or shows pain points that point at a better one.
- **Tuning (2026-12-22, user):** one highlight colour for either hand (white, opaque, filled, a little larger); rings fade in from 3 m to full opacity at 2 m of the nearest palm (`kIndicatorFadeRange` / `kIndicatorRange`; highlighted rings are always full); an interactable can show its ring only while a hand's grab would activate it (`Interactable::indicator_when_active`) — the two-hand support point uses it, so it appears only once the free hand is in reach.
