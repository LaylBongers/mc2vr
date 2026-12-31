# Widget layer targets

The render side of the widget layers ([gui_layers.md](gui_layers.md)): one texture per layer (sized per `gui_layers::LayerSpec`), optionally registered under an engine texture name so an in-world model material can sample it (or read directly via `texture()` / `drawn()` by `vr/ui_compositor` for overlay-only layers), and the layer's published records drawn directly into it. Code: `vr/gui_layer_targets.{hpp,cpp}`; the contract is `vr/gui_layers.hpp`.

## Registration (at every render-target setup, render thread)

The engine's own pattern for runtime-made textures (ColorBufferCopy, DepthBufferCopy, ColorBuffer in `PgLtiRendererPc_SetupRenderTargets`; water, bloom). Plates: `ResourceRegistry_FindOrCreateResident`, `DynamicTextureTable_Add`, `TextureRegistry_FindOrCreateAddRef`, the setup tail at `0x0074a76e`.

- Only layers with a non-null `LayerSpec::texture_name` are registered — currently `pda` (`mc2vr_pda`, `1280×720+D24S8`, shared between `GameFlowPda` [menus.md](menus.md#handheld-pda) and `PlayerModePda` [satellite_designator.md](satellite_designator.md)). Compositor-sampled layers (`gun_left` `512×256`, `gun_right` `512×256`, `secondary` `512×256`, `support` `1024×512`; `texture_name = nullptr`) skip engine texture registration and are read directly by `vr/ui_stage` via `texture()` / `drawn()`.
- Key `{Lti_LazyNameHash(name), 0xf011157a}` (`game::texture_key`).
- `ResourceRegistry_FindOrCreateResident` (EAX = `g_TextureRegistry`): state 4, resident, never streamed. An entry a material created earlier as missing (state 3) is converted.
- `+0x18 = 1`, `DynamicTextureTable_Add` → `+0x50`, `samplerFlags |= 6` (clamp U/V).
- A shell-class (3) reference through `TextureRegistry_FindOrCreateAddRef` under the registry lock, so the entry is never unloaded. Anything other than the same entry in state 2/4 is fatal.
- **Where:** only at the end of `PgLtiRendererPc_SetupRenderTargets` (`render_outputs::on_setup_done` → `gui_layer_targets::on_setup_done`), as the engine registers its own targets there. That setup's `DynamicTextureTable_Init` initializes the table's lock `0x01173fd0` and empties the table (before the first setup the lock is uninitialized and hangs: live 2026-12-24). So the table entry (`DynamicTextureTable_Add`, index at +0x50) is added on every setup; the registry entry and the shell reference once.

## Lifecycle

- `ensure` from the same points as the HUD target (`render_outputs`: SetupRenderTargets exit, device restore, present; it never registers): per-layer A8R8G8B8 render-target texture (`spec.width × spec.height`, `D3DPOOL_DEFAULT`) plus a `D24S8` depth-stencil surface only when `spec.needs_stencil` is true (exempted from reversed-Z via `is_depth_surface`). Texture-backed layers attach to their registry entry's view (`view.texture` at `+0x2c`, dims `0xffff`, type 4). Cleared on creation.
- `on_reset_before` (render_outputs' Reset hook, before Reset): `view.texture` nulled, textures and depth surfaces released.
- Materials resolve the entry once per activation and re-read `+0x2c` on every draw (`RenderShell_PickPass_Material`), so a recreation is picked up without re-resolving.

## Drawing (our `PgPrimitive_SubmitToGPU`)

- `begin_frame` right after `hud::begin_frame`: a snapshot of `gui_layers::published()`. A range is used only while the HUD layer draws (`hud::active()`: a headset frame whose ranges match the drawn list), and only if both of its ends lie inside the HUD's ranges. Anything else counts as `stale` and stays in the HUD path.
- Both passes skip the layer records in the walk, ahead of the HUD check, so they leave the HUD panel as well as the eyes.
- **Pass 1, before the walk** (the panels drawn in the walk sample this frame's texture), after the frame-start state reset. Each layer's records are collected in sorted-list order (`kMaxLayerRecords = 1024`), then drawn **directly** into the layer's own target (no scratch RT or `StretchRect`):
  - Premultiplied separate-alpha blend enabled, `g_HalfResPassAllowed` temporarily zeroed (so Scaleform view-type 5 → 8 transitions never bind the half-res RT), view type 8 entered without its half-res pass (`enter_layer_view_type`).
  - Per layer: bind `t.surface` and `t.depth` (`nullptr` when `!spec.needs_stencil`), clear the full target transparent (and Z/stencil if bound) before shrinking the viewport so letterbox margins are always clean. Exception: when `l == kPda` and `satellite_feed::drew_to_pda()` is true, `D3DCLEAR_TARGET` is omitted (only Z/stencil is cleared) so `"Satellite overlay"` composites directly over `vr/satellite_feed`'s live overhead video ([satellite_designator.md](satellite_designator.md)); if `kPda` has no widget records on such a frame, its color buffer is preserved and marked `dirty`/`drawn_this_frame` rather than cleared.
  - Source rect is `root` when `spec.crop_to_root` is true, else full `1920×1080`. Compute the aspect-preserved centered letterbox viewport `(vp_x, vp_y, vp_w, vp_h)` inside `(spec.width, spec.height)`: hardware viewport clipping trims anything overflowing the root rect.
  - Set `g_ScreenConstsVS` (`InvViewport`) directly using `Pg2D`'s scale+offset terms (`pos.xy * InvViewport.xy + InvViewport.zw`): `{2/rw, -2/rh, -1 - 2*x1/rw, +1 + 2*y1/rh}`, and drop `g_LastTechnique` / `g_LastPass` / `g_LastExecuteStream` so records upload it.
  - Publish `active_viewport_map()` while submitting the layer's records: `reimpl/render/render_cmd.cpp` remaps `RenderCmdOp::SetScreenConstants` (op 8, e.g. Scaleform `BeginDisplay` / `EndDisplay`) from HUD layout space into the target's letterbox rect and keeps `InvViewport` aligned for subsequent 2D draws (`MinimapWidget_Draw` blips), and masks Z/stencil clear flags in op 15 if `!has_depth`.
  - Afterwards restore RT/DS (through engine wrappers), viewport, `g_HalfResPassAllowed`, screen constants, and caches. The caller leaves the view type and repeats the frame-start reset.
- A layer target that shows something is cleared once (`dirty` → `false`) as soon as its layer has nothing this frame (unwanted via `gui_layers::layer_wanted`, empty range, inactive, monitor mode), and then skips RT binds, clears, and draws on every subsequent idle frame until wanted again.
- Layer depth surfaces are standard depth (`reversed_z::is_reversed_surface` exempts them via `gui_layer_targets::is_depth_surface`).

## Logs

- Per setup: `gui_layer_targets: registered '<name>' (hash …) entry … state … dyn index …`; and `created 5 direct layer targets (gun_left=512x256, gun_right=512x256, secondary=512x256, support=1024x512, pda=1280x720+D24S8)` on every (re)creation.
- 10 s: `gui_layer_targets: frames=… | <layer> drawn=… records=… | clears=… stale=… overflow=… failures=…`. Failures count degenerate root rects and failed clears. Overflow counts records past 1024 per layer.

## OPEN

- **Live 2026-12-29 (`mc2vr_carrier.log`):** direct `InvViewport.zw` layer targets verified (`created 2 direct layer targets (gun_left=512x256, gun_right=512x256)` — no 66 MB scratch RT; `gun_left` 169+16 frames / 2,433 records, `gun_right` 169+88+849+463 frames / 8,081 records, `stale=0 overflow=0 failures=0`, zero depth misses).
- A record of a layer with a view type other than 8 (or 5 for Scaleform setup) would switch the view type mid-layer (`1` binds DepthBufferCopy). GUI records are type 8/5 ([reverse_engineering/gui_renderer.md](reverse_engineering/gui_renderer.md)); engine widget records are unchecked.
- State the layer records leave behind carries into the walk's first records, as the HUD's did at the stock frame end. The draw-state caches are consistent, so no stale-cache issue is expected.
