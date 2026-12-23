# VR interactions (OPEN — core and indicators built, live checks pending)

One system for everything the tracked hands grab, hold, use and let go of: weapons today; steering wheels, grenades, the in-world PDA and emplaced guns later. The first provider is the weapons ([weapons.md](weapons.md)). Body and hands: [full_body.md](full_body.md); controllers: [xr_session.md](xr_session.md#tracking).

## Files

- `vr/interaction.{hpp,cpp}`: the core. Engine-agnostic: no game types or calls.
- `vr/interaction_game.{hpp,cpp}`: the game side. It runs the step as a stage of the player update ([The player-level stage](#the-player-level-stage)), builds the frame's input with the engine's situation and gating, holds the provider list, and hands the prompt to the game (`on_player_controls`, `on_after_player_update`, `on_context_action`).
- `hooks/interaction.cpp`: the stage's two MidHooks.
- `vr/body_zones.{hpp,cpp}`: where a hand is relative to the head ([Body zones](#body-zones)). Shared by the providers that live on the body.
- `vr/weapons_provider.cpp`: the weapons provider. Its engine calls are in `vr/weapons.cpp`, through the internal `vr/weapons_engine.hpp` ([weapons.md](weapons.md)).
- `vr/grab_rings.{hpp,cpp}`: the indicator rings ([Indicators](#indicators-built-2026-12-22-live-check-pending)).

## Split

- **Providers own the things.** Each frame a provider's one state pass publishes three things: its interactables, what each hand holds of its own (with the release preview), and the hands it suspends. It also makes the engine calls behind every decision.
- **The core owns the hands.**
  - The input edges: grab with hysteresis (closes above 0.6, opens below 0.35), and fire edges from the game side's boolean ([Input edges](#input-edges)).
  - The hold state machine.
  - Each empty hand's candidate: the highest priority, then the nearest grab point, ties going to publish order.
  - The prompt across both hands: the one that appeared last.
  - One per-frame `Result`, which the prompt, the logs, the indicators and the pad bindings all read. The indicator set is published from it for the render thread.
- **Layering.** The core uses no game types or calls. The game side builds the frame's input:
  - the tracked character (player 0's human while `full_body::tracked_character()` is it);
  - its palm hardpoints in the world (`game::human_hardpoint`);
  - the STAGE head and grip poses the body was posed from (`full_body::stage_frame`);
  - the action values, and fire held as a boolean: the pad layer's threshold, byte > 0x80, lives here;
  - the engine's say over the hands: the situation and the per-action enables ([Situation and gating](#situation-and-gating)). The core sees them as an opaque situation id and enable bits.

  It also hands the prompt to the game. Providers live wherever their engine knowledge is.

## Provider contract (`interaction::Provider`)

Seven virtuals plus a name (a constructor argument, used by the overflow logs). Update thread, inside `step`:

| Call | When | Does |
|---|---|---|
| `serves(situation)` | Every step. | Whether the provider takes part in the frame's situation. Weapons: on foot only. A provider takes part only while the hands follow the controllers and it serves the situation; otherwise it sees `frame.active` false. |
| `update(frame, Publisher&)` | Every frame. Again after a hand changed something. | The provider's one state pass. It publishes `add(Interactable)`, `hold(hand, kind, id, prompt_kind, prompt_target)` (prompt_kind 0 = the release would show no prompt) and `suspend(hand mask, Suspension, text)`. When it doesn't take part (`frame.active` false) the pass still runs, for the provider's own upkeep, and the core takes nothing from it. |
| `activate(frame, hand, item)` | Grab press of an empty, unsuspended hand. | Take the hand's candidate. |
| `release(frame, hand, hold)` | Grab release of a holding hand, suspended or not. | Let go. This ends everything the hold was doing, a held trigger included. |
| `hold_update(frame, hand, hold, HandInput)` | Every active frame, per holding hand. Once when its provider stops taking part, for a fire that was down. | The hand's input for what it holds: guns fire; later a grenade is thrown through the game's own throw (decided 2026-12-22: no velocity throw). Returns true if it changed what a hand holds. |
| `end_frame(frame)` | After the hands, every frame. | Once-per-frame upkeep (stats, logs). |
| `describe(Text, kind, id, buf, n)` | On demand. | Text: `kKind` (kind name for logs), `kPrompt` (a prompt's display text; id = target), `kHand` (a note on hand id for the grip log, e.g. its zone). Returns a static string or `buf`; nullptr = none. |

**Order of one active step:**
1. `update` for every provider (the gather).
2. On the first active frame after inactivity, seed the hands ([Input edges](#input-edges)).
3. **Grips**, right hand then left. Per hand, on a grab edge:
   - release while holding → `release`;
   - press with an empty, unsuspended hand → `activate` for its candidate;
   - press with nothing in reach → a log line naming the nearest miss of each kind;
   - press on a suspended hand → ignored and logged.

   After `activate` or `release`, the core runs the gather again, so the other hand sees the new state in the same frame.
4. **Fire:** `hold_update` per holding hand, right then left. If any returned true, the core gathers again.
5. `end_frame`.
6. Prompts, the window stats, the indicator set.

**Re-gathers only on change.** Nothing else asks a provider for state, so a provider can cache its walks for the pass. The weapons provider keeps the hands' guns and views from its last `update` for `activate`, `release` and `end_frame`.

**Holds are the provider's truth.** The engine can put things into or out of a hand: loads, scenes, scripts. The core reads the holds from each gather and never caches one as truth. It only remembers the hold it last delivered fire to, for the edges. The first provider to publish a hold for a hand wins.

**`Interactable`:**

| Field | Meaning |
|---|---|
| `kind`, `id` | The provider's names for it (kind 0 is reserved). |
| `priority` | The candidate choice. |
| `point` | A world grab point, if any: the indicator ring and the range test. When the grab point varies by hand, this is the representative one. |
| `indicator` | Whether it gets a ring. |
| `indicator_when_active` | The ring only while a hand's grab would activate it. The support point uses this. |
| `prompt` | Whether grabbing it shows a prompt. |
| `reach` | For logs. |
| `hand[h]` | The provider's activation test: `ok`, the distance to the grab point (the tie-break), and where hand *h* would grab. |
| `provider`, `palm_dist`, `active[h]` | Filled by the core: the nearest *unsuspended* tracked palm to `point`, and whether this item is hand *h*'s candidate. |

**Release is the holder's decision.** Interactables are what an empty hand can activate. What a release does is decided by the held object's provider, and the published release preview shows it: drop, stow, ammo add today; later throw, or let go of a wheel. No case so far drops an object into another provider's receptacle; that would be a "socket" kind of interactable tested against the held object (OPEN, only when needed).

**Use = the hand's input on the held object.** Fire isn't a gamepad trigger in this system: it's the hand's input for what it holds (`HandInput`: the fire edges, the analog value; more inputs join it later). Guns fire, and later a grenade would be thrown or a PDA would click. A hand holding nothing uses nothing.

## Per-hand suspension

VR-only policy, where the engine's input gate ([Situation and gating](#situation-and-gating)) has no equivalent. A provider can suspend hands by mask, with a reason (`Suspension`) and a log text. The first provider's reason for a hand wins. While a hand is suspended:
- its presses are ignored and logged;
- it has no candidate and no prompt (its release preview is dropped);
- its palm doesn't count for the indicator range;
- its fire reads as released: a held trigger gets its release edge, and after the suspension it waits for a fresh press;
- a release still goes to the holder.

The other hand carries on. Reasons:
- `kStockItem`: the hand holds an item the game's own controls drive. Weapons: a temporary weapon in inv `+0` (the airstrike designator) suspends the hand it's in (`link_hand`, the right).
- `kOther`: weapons with no inventory, both hands.

Cinematic mode is no longer a suspension: the engine's gate disables grab and fire there (Script claims every id). The hands are still emptied at a scene start (`DisableWeapons`, cinematic entry: [weapons.md](weapons.md#scenes)).

`Result::hand[h].suspended` carries it for readers. The pad binding table keys on it: right `fire` → RT while the right hand is `kStockItem` ([Input](#input)). Later, an open PDA would suspend the hand it's in.

**The designator beside a gun.** The left hand keeps its gun while the right holds the designator. It fires, stows, drops and grabs. inv `+0` stays the designator throughout (`weapons::temporary_active`: the trigger module's `make_active` and the reimplemented equip don't take it; the window counts `kept temporary active`). So the HUD and the stock controller keep the designator. The left gun's pull is refused while the designator is the busy weapon (RT held): the per-hand busy rule only exempts an in-hand VR gun.

## Input edges

- **Grab:** hysteresis on the analog value, in the core.
- **Fire:** the game side passes `fire_down` (the pad layer's held threshold) and the analog value. Per hand, the core keeps whether fire is *armed*:
  - disarmed when the hand's hold changes (a grab, a draw, a support start, the engine's doing), while the hand is suspended, and on reactivation;
  - re-armed once the trigger is open.

  Fire reaches the hold only while armed. So a trigger held through a grab doesn't fire until it's let go and pressed again. The old hold's trigger is released by `release`, not by an edge to the new hold.
- **Disabled by the game** (`Frame::enabled`): fire disabled reads as released, like a suspension: a held trigger gets its release edge, and after the gate opens it waits for a fresh press. Grab disabled: presses are ignored and logged, a release still goes to the holder, and the hand has no candidate, prompt or rings. A grip squeezed through the gate doesn't grab when it opens (no new press edge).
- **Deactivation** (the hands stop following the controllers, or the hold's provider doesn't serve the new situation: a seat, a load): a fire that was down gets its `released` edge, on the hold it was last delivered for, through `hold_update` (log `interaction: <hand> fire released (the hands stopped following the controllers | its provider doesn't serve the situation)`). Then the hand's fire state resets; when no provider takes part, the hands' whole state resets.
- **Reactivation:** on the first active frame the grab state is seeded from the current input. A grip still squeezed (above the open threshold) counts as held, not pressed. Fire starts disarmed.

## Input

- **OpenXR actions are the VR input layer.** The action set is semantic (`tracking::Action`):
  - `grab` (localized "Grab / hold"): Index and Touch squeeze value, Vive squeeze click, none on the simple controller;
  - `fire` ("Fire / use held item"): the trigger value; select click on the simple controller.

  Beside them, hand-agnostic game commands (`tracking::Command`, created without subaction paths, so the runtime may bind them to either hand): `move` and `turn` (two-axis; suggested on the left and right thumbsticks, the trackpads on Vive) `use` ("Use (context action: enter, exit, take)"; the right A, the right menu button on Vive) and `sprint` ("Sprint (click: run until you stop)"; the left stick click, the left trackpad click on Vive) ([input_injection.md](input_injection.md)).

  The grip and aim poses stay as they are. Rebinding lives in the runtime (SteamVR's binding UI), so the mod has no rebinding of its own. Renamed 2026-12-22 from `grip` / `trigger`: any saved SteamVR rebinding of the old names is gone (none existed).
- **VR-native interactions read the actions directly.** Grab, hold, stow, draw, the support grip and per-hand fire belong to this system, and later steering, grenades, the PDA and emplaced guns. They call the engine functions that own each decision; nothing goes through the pad.
- **Game commands** (`move`, `use`, `sprint`, `turn`) answer the engine's queries at the call sites where those already mean the command, gated by the binding mask, not through the pad bytes ([input_injection.md](input_injection.md)).
- **One pad binding** remains, merged in the reimplemented `PadState_UpdateMasks` (`vr/controls.cpp`): right `fire` → RT while the interaction result has the right hand suspended by a stock item (the designator).
  - So the stock controller and the VR trigger never both act on one hand's trigger. The left hand's fire stays VR.
  - The condition reads the latest step's result, at most one frame old.

## Body zones

`vr/body_zones.{hpp,cpp}`: the head-relative test for interactions that live on the body. `read_view(frame, hand)` gives the hand's palm, and its controller relative to the HMD in the head's yaw frame (x right, y up, z back; STAGE, real metres, so the playspace scale doesn't enter). `shoulder(view)` is the shoulder zone (constants `kShoulderBelowEyes` 0.30, `kShoulderBehindEyes` 0, `kShoulderReach` 0.85; the side picks right or left). `describe` is the log text. The weapons provider maps right shoulder → slot 1, left → slot 2. Belt or PDA holsters would add their zones here.

## Per-frame result (`interaction::result()`)

- **Frame:** `active` (the hands follow the controllers and a provider serves the situation), `character`, `situation`, `enabled`.
- **Per hand:**
  - `grab` held, and `fire` as the hold sees it (masked: suspension, armed);
  - `suspended` (`Suspend`: reason and text);
  - `held` (provider, kind, id) and `release` (its preview; none while suspended or grab is disabled);
  - `candidate` (an `items[]` index: what a grab would activate now);
  - `prompt` (the candidate's, or the release preview).
- **Shown prompt:** `prompt` and `prompt_hand`, the newest of the two hands' prompts.
- **Items:** every published `Interactable`, with `palm_dist` and `active[h]`. `Result::in_range(item)` selects the indicator set: a ring with a point within `kIndicatorFadeRange` (3 m) of an unsuspended tracked palm.
- **Timing:** once per frame, in the player-level stage ([The player-level stage](#the-player-level-stage)). The hand positions come from the last attachment pass, the stage poses from the previous body update.

## The player-level stage

The hands are a player-level primitive, not a movement mode's: the same hands on foot, in a seat, with the PDA open (user, 2026-12-23). So the step is one stage of the player update, like the context offer, the aim ray and the mode-change drain, not a per-mode reimplementation.

- **Where:** `Player_FrameUpdate` for player 0, right after its prologue (`0x006a071b`, EDI = player), ahead of its early exits (no character, the camera-slot checks). So the stage runs on every player update: inactive without a character. `PlayerList_FrameUpdate` updates every player slot each pipeline frame, and no pipeline path reaches the weapon system without it, so there is no separate tick. The mode list is final there (mode changes are queued and drained after the aim ray), and it runs before the modes' controls pass, so a grab or draw is in the inventory before the stock controller reads it.
- **Why there, not after the controls pass:** the mode list and its masks are already settled at this point. Changes are queued and drained by `Player_ApplyModeChanges` after the aim ray. So the gate can be computed by the engine's rule before the pass uses it. And the order against the stock controller stays what it was when the step ran before the player update (`0x004c9811`): a grab or draw is in inv `+0` before `ControllerPlayer_UpdateOnFoot` reads it (stance, reload, the designator's RT block). After the pass, the binding would hold the base mode's mask (minus the PMC strip, which the on-foot controls restore), but a grab would reach the controller a frame late.
- **Between the old hook site and this one:** only `PlayerList_FrameUpdate`'s loop head and `Player_FrameUpdate`'s prologue (the camera-slot check, player `+0x18`, the PDA toggle). Nothing there touches the inventory.

## Situation and gating

The stage reads two engine facts from the player's mode list (`interaction_game.cpp` `read_modes`) and passes them in the `Frame`.

- **Situation** (`Frame::situation`, the game side's `Situation`): the base mode, matched by vtable: OnFoot, VehicleEnter, Vehicle. For a seat, `situation_detail()` also has the vehicle (mode `+0x0c`) and the seat controller's vtable (mode `+0x14`: which `VehicleSeatController_Create` variant). None when the list has no base mode. Providers declare which situations they serve (`Provider::serves`). Weapons: on foot only, so behaviour is unchanged.
- **Gating** (`Frame::enabled`): the ids the base mode's controls see this frame, by the engine's own rule, the one `Player_UpdateModeControls` applies. Walk the list in order. Each mode with a nonzero mask (vtable `+0x3c`, low dword) sees mask & ~(the union of the masks above). While `+0x244` (input enabled) is 0, all low ids count as claimed. A mode with mask 0 inherits the binding mask as it stands. On foot, `+0x463` (in the PMC) ANDs in `0xff89fe3f`, as `PlayerModeOnFoot_UpdateControls` does for the controller.
  - **The mapping:** grab, draw, stow and the support grip follow RB (`0x15`), fire follows RT (`0x14`). Later, grenade use will follow LB (`0x12`).
  - So the hands are gated exactly like the gamepad's equivalent buttons. Binoculars disable both (they claim RT/RB). The PDA disables fire while `+0x4a` = 0 (it claims RT then) and never disables grab (it doesn't claim RB). Cinematic mode and the Null mode disable both (they claim 1–0x16). `SetInputEnabled(false)` disables everything. The PMC (HQ) disables both.
- **What stays VR-only policy** (no engine equivalent): the body-tracked check (`Frame::active`: the hands must follow the controllers); the designator hand (a stock-item suspension, its trigger fed to RT, so the engine gates it itself); "no inventory"; emptying the hands at a scene start (`DisableWeapons`, cinematic entry).
- **Not done** (user, 2026-12-23): VR actions as extra logical pad ids ([player_modes.md](reverse_engineering/player_modes.md#extra-logical-ids-for-vr-actions)); VR prompts through the game's context-offer system. The prompts only borrow the context-action UI for display. The game's context action ("use") is a separate mechanism and will get its own VR binding.

## Prompt seam

- `interaction::on_context_action` is called from the reimplemented `Player_SetContextAction` with the game's offer. `weapons::on_context_offer` has already dropped the vanilla weapon pickup (ids 2/3).
- **The hands' prompt takes the slot only when the game offers nothing** (id 0). It goes in under id 18 with the provider's text ([weapons.md](weapons.md#intent-prompt)).
- Any game offer wins: enter vehicle, grapple, exit and so on. Its press works as stock. When the offer goes, the hands' prompt is sent again.
- A changed prompt re-sends even on the same (id, target).
- **Later:** the VR hints move to in-world labels drawn by the ring renderer at the grab point or the hand, so they don't compete with the game's slot (OPEN, planned).

## Logs

- **Each grab edge:**
  - `interaction: <hand> grip press|release (empty | holding <kind> <id>) | <provider notes> | frame N`. The weapons note: `zone slot N (side) | hand from HMD right … up … back … dist … m (shoulder: up > …, back > …, dist < …)`.
  - A press that activates: `-> <kind> <id> (priority P, d m)`.
  - A press that finds nothing: `-> nothing in reach (nearest: <kind> <id> d m (reach r), …)`.
  - `interaction: <hand> grip press ignored: <reason>`.
- `interaction: <hand> grip press ignored: grab disabled by the game (<gate>: <why>)`.
- `interaction: <hand> fire released (the hands stopped following the controllers | its provider doesn't serve the situation)`.
- **Situation:** `interaction: situation <old> -> <new> (base mode <name> <ptr>[, vehicle <h>, seat controller vtable <vt>]; its controls see <mask>)`, on a change (a seat change too).
- **Gates:** `interaction: grab (RB)|fire (RT) enabled` / `disabled: <why>`, on a change of state or reason. Reasons: `no base mode`, `player input disabled`, `claimed by <modes>` (e.g. `binoculars`, `pda`, `cinematic`), `not the base mode's`, `base mode claims nothing (inherited mask)`, `PMC strip`.
- **Overflow** (once per table): `interaction: interactables|providers|prompt kinds overflow (…); the rest is dropped (logged once)`.
- **The provider's own lines follow:** grabbed, drew, stowed, two-hand grip start…
- **Every 10 s:**
  - `interaction: frames= suspended R/L= | disabled by the game: grab= fire= frames | grip presses R/L= releases= activations= ignored (suspended)=R/L (grab disabled)=R/L | nothing in reach= (nearest beyond reach d m <kind>) | fire held awaiting a fresh press R/L= (fire disabled)=R/L | prompt frames: <kind>=…`;
  - `controls: frames=… | move … | use … | snap turns … | right fire -> RT (right hand: stock item) down …` ([input_injection.md](input_injection.md)).
- **Window reports are poller-safe** (`window_report.hpp`). The report poller only asks; the owning thread logs the window at its next frame point: the step for `interaction:`, `on_before_attachments` for `weapons:`, pass 1 for `grab_rings:`. So counters need no atomics, and a window asked for during a pause is logged when the frames resume.

## Indicators (built 2026-12-22, live check pending)

Rings at the grab points within reach of the hands: `vr/grab_rings.{hpp,cpp}` draws them, the core decides which. Wanted (user, 2026-12-22): on top of the scene, world-sized (perspective scaling, not a constant screen size), one per `Result::in_range` item, the item a hand would activate highlighted per hand, none at the shoulder slots.

### The set (core, update thread)

- At the end of every `step` the core builds an `Indicators` set from the result and publishes it under a seqlock (`interaction::indicators`, single writer, any reader). Inactive frames publish an empty set; a suspended hand, or both while the game disables grab, neither highlights nor counts for the range (both blocked: empty).
- **One ring per `Result::in_range` item** (provider's `indicator` flag + a point + within `kIndicatorFadeRange` = 3 m of an unsuspended tracked palm, fading in to full at `kIndicatorRange` = 2 m), at `point`. The provider decides: the slot guns publish no point and no indicator, so no shoulder rings.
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
- **Highlighted:** opaque, thick (inner edge at 0.6 r), a 25–30 % filled disc, 15 % larger. White for either hand (tuning 2026-12-22).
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

- Live check, the list: rings on nearby ground guns, visible through walls and objects; world-sized with distance; both eyes aligned (no doubled or swimming ring); the highlight follows the hand that would grab (white for either hand); the support ring when one hand holds a two-handed gun and the other is free, sliding to the grab spot in reach; no ring where the support hand grips; no rings at the shoulders; none over the pause menu or loads; no flicker or state glitches in the HUD or the world.
- Ring size, opacity and colours are first guesses.
- A dimmer pass for the occluded part of a ring (bind `render_outputs::depth()`, write the reversed clip z, set the logical ZFUNC; the hook flips it).

## OPEN

- **Live, the stage and gating (2026-12-23, not run yet):** on foot everything as before; binoculars up: grab and fire disabled (`disabled: claimed by binoculars`), a held trigger released; the PDA open: fire disabled while it claims RT, grab still works (the engine doesn't take RB from on foot there); HQ (PMC): grab and fire disabled (`PMC strip`); a Lua input-disabled scene: both disabled (`player input disabled`); cinematic mode: both disabled by `claimed by cinematic` with no special rule; vehicle entry: `situation on foot -> vehicle enter`, the hands inactive, a held fire released; the designator still fires through RT (the engine gates it).
- **Live:** the regression run after the move of weapons onto the core and the review refactor below ([weapons.md](weapons.md#open)). Its check list is the weapons behaviour: grab/drop, draw/stow/ammo add per hand, the return rule, two hands, the support grip and its priority, prompts, scenes, saves, the designator. Plus the review's scenarios:
  - entering a seat mid-burst releases the trigger (the `fire released` line);
  - resuming tracking with the grip held grabs nothing;
  - a grab with the trigger held fires nothing until a fresh press (`fire held awaiting a fresh press`);
  - the designator in the right hand doesn't block the left hand's gun, and inv `+0` stays the designator (`kept temporary active`);
  - near a car with a gun over the shoulder, "enter vehicle" shows and works.
- **Indicators:** built, live check pending ([Still open](#still-open)).
- **Reviewer check** (user, 2026-12-22): done. The changes, user-approved:
  - the input-edge fixes ([Input edges](#input-edges));
  - per-hand suspension;
  - the contract collapsed to one state pass and six virtuals;
  - shared body zones, and weapons split into engine glue + provider;
  - the prompt seam (game offers win);
  - overflow logs and poller-safe windows.

  Kept as before: releasing the main hand while the support hand grips drops the gun; the support grip beats a shoulder draw.
- **Tuning (2026-12-22, user):** one highlight colour for either hand (white, opaque, filled, a little larger); rings fade in from 3 m to full opacity at 2 m of the nearest palm (`kIndicatorFadeRange` / `kIndicatorRange`; highlighted rings are always full); an interactable can show its ring only while a hand's grab would activate it (`Interactable::indicator_when_active`) — the two-hand support point uses it, so it appears only once the free hand is in reach.
- **Grenades (decided 2026-12-22):** thrown with the trigger (a held grenade's "use", through the game's own throw), not with hand velocity.
