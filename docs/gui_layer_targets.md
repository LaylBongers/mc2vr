# Widget layer targets

The render side of the widget layers ([gui_layers.md](gui_layers.md)): one texture per layer (`gun_left`, `gun_right`), registered under an engine texture name so a model material can sample it, and the layer's published records drawn into it. Code: `vr/gui_layer_targets.{hpp,cpp}`; the contract is `vr/gui_layers.hpp`.

## Registration (at every render-target setup, render thread)

The engine's own pattern for runtime-made textures (ColorBufferCopy, DepthBufferCopy, ColorBuffer in `PgLtiRendererPc_SetupRenderTargets`; water, bloom). Plates: `ResourceRegistry_FindOrCreateResident`, `DynamicTextureTable_Add`, `TextureRegistry_FindOrCreateAddRef`, the setup tail at `0x0074a76e`.

- Key `{Lti_LazyNameHash(name), 0xf011157a}` (`game::texture_key`), name `gui_layers::texture_name`: `mc2vr_gun_left` / `mc2vr_gun_right`.
- `ResourceRegistry_FindOrCreateResident` (EAX = `g_TextureRegistry`): state 4, resident, never streamed. An entry a material created earlier as missing (state 3) is converted.
- `+0x18 = 1`, `DynamicTextureTable_Add` → `+0x50`, `samplerFlags |= 6` (clamp U/V).
- A shell-class (3) reference through `TextureRegistry_FindOrCreateAddRef` under the registry lock, so the entry is never unloaded. Anything other than the same entry in state 2/4 is fatal.
- **Where:** only at the end of `PgLtiRendererPc_SetupRenderTargets` (`render_outputs::on_setup_done` → `gui_layer_targets::on_setup_done`), as the engine registers its own targets there. That setup's `DynamicTextureTable_Init` (also the render shell's init `FUN_0085ab50`) initializes the table's lock `0x01173fd0` and empties the table: before the first setup the lock is uninitialized, and entering it hangs (live 2026-12-24: registering from the first Present gave a white screen at boot and a Wine assertion 15 s later). So the table entry (`DynamicTextureTable_Add`, index at +0x50) is added on every setup; the registry entry and the shell reference once.

## Lifecycle

- `ensure` from the same points as the HUD target (`render_outputs`: SetupRenderTargets exit, device restore, present; it never registers): A8R8G8B8 render-target textures `kTargetW x kTargetH` (512×256), D3DPOOL_DEFAULT. Each goes into its entry's view the way the setup tail writes its own: `view.texture` (`+0x2c`), dims 0xffff, type 4. Then it's cleared.
- `on_reset_before` (render_outputs' Reset hook, before Reset): `view.texture` nulled (the way `LtiRenderer_ReleaseRenderTargets` does it), the textures released. The entry holds the creation reference; the module keeps only a borrowed pointer and its level-0 surface.
- Materials resolve the entry once per activation and re-read `+0x2c` on every draw (`RenderShell_PickPass_Material`), so a recreation is picked up without re-resolving.

## Drawing (our `PgPrimitive_SubmitToGPU`)

- `begin_frame` right after `hud::begin_frame`: a snapshot of `gui_layers::published()`. A range is used only while the HUD layer draws (`hud::active()`: a headset frame whose ranges match the drawn list), and only if both of its ends lie inside the HUD's ranges. Anything else counts as `stale` and stays in the HUD path.
- Both passes skip the layer records in the walk, ahead of the HUD check, so they leave the HUD panel as well as the eyes.
- **Pass 1, before the walk** (the panels drawn in the walk sample this frame's texture), after the frame-start state reset. Each layer's records are collected in sorted-list order, then:
  - Scratch target bound (`kScratchScale`=2 × the HUD layout, 3840×2160, own D24S8), the HUD target's premultiplied separate-alpha blend set, view type 8 entered without its half-res pass (`enter_layer_view_type`).
  - Op 8 (`RenderCmd_SetScreenConstants`) runs with the scaled viewport `(0, 0, 1920·s, 1080·s)`, then the pixel-to-clip constants are rewritten for the layout size. Layout pixels land at `s×`, `s = min(512/rw, 256/rh, 2)` for the root rect `rw×rh`.
  - Why a scratch target: the constants have no offset term (pixel 0 → the viewport origin, inferred from op 8's constants) and the viewport X/Y are unsigned, so the root can't be shifted onto a small target's origin.
  - The root's scaled rect is cleared, the records are drawn, the target is ColorFilled transparent, and the rect is StretchRected into it (aspect kept and centered: letterbox; POINT when 1:1, else LINEAR).
  - Afterwards the engine's RT/DS (through its wrappers), viewport and constants are restored and the technique/pass caches dropped. The caller leaves the view type and repeats the frame-start reset, so the walk starts stock.
- A layer target that shows something is cleared as soon as its layer has nothing this frame (empty range, inactive, monitor mode), so nothing stale shows.
- The scratch depth is standard depth (`reversed_z::is_reversed_surface` exempts it, like the HUD's).

## Logs

- Per setup: `gui_layer_targets: registered '<name>' (hash …) entry … state … dyn index …`; and `created 2 layer targets 512x256 (scratch 3840x2160)` on every (re)creation.
- 10 s: `gui_layer_targets: frames=… | gun_left drawn=… records=… | gun_right drawn=… records=… | clears=… stale=… overflow=… failures=…`. Failures count degenerate root rects, roots outside the layout, and failed copies or fills. Overflow counts records past 512 per layer.

## OPEN

- Live 2026-12-24: registration at setup (the panel material binds our entry) and the scaled-constant mapping: the counter fills the panel, sharp and correctly placed.
- Records outside the root rect (overflowing text) are clipped by the copy.
- A record of a layer with a view type other than 8 would switch the view type mid-layer (`1` binds DepthBufferCopy). GUI records are type 8 ([reverse_engineering/gui_renderer.md](reverse_engineering/gui_renderer.md)); engine widget records are unchecked.
- State the layer records leave behind carries into the walk's first records, as the HUD's did at the stock frame end. The draw-state caches are consistent, so no stale-cache issue is expected.
- The scratch costs ~66 MB of VRAM (color + D24S8). A root that needs more than 2× is upscaled by the copy instead.
- The view rewrite's main-pass gate is by RT size: a render size of exactly 3840×2160 would rewrite the layer draws (the same caveat as the HUD target's 1920×1080).
