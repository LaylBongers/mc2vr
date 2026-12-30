# HUD depth

Opened 2026-10-07. The near-field focus discomfort that spawned it turned out to be two `hmd_delta` eye-offset bugs ([camera.md](camera.md) § Eye-offset frame), both fixed; the HUD itself was the remaining defect. The flat HUD is now its own layer (below); the world markers are still open.

## Finding

User-perceived, live-confirmed: the HUD/crosshair reads as placed way too close ("in your face"), making fixating near objects uncomfortable. Evidence numbers: 2026-10-07 eye-dump run (frames 11414…11566, runtime ipd 0.0647, `fovL` (−0.994 0.812 0.953 −0.954) rad).

## Root cause

The HUD is composited into the per-eye pass images (screen-space drawing into the carrier-owned front before the `eye_share` captures). It does NOT go through the per-eye camera rewrite (`hmd_delta` only rewrites `viewContextData` camera rows — [view_rewrite.md](view_rewrite.md)), so it lands at **identical NDC coordinates in both eyes**. But the world is not: the per-eye OpenXR frusta are asymmetric with different centers — left `cL = (tan(−0.994)+tan(0.812))/2 = −0.233` tangent units, right `cR ≈ +0.234` (measured world L/R offset −451 px, predicted −460; 1.7% span scale). So:

1. **Crossed disparity**: the left eye places the HUD at world direction −0.233, the right at +0.234 — inverted relative to real objects (real points always have the left eye seeing them right of the right eye). Crossed by ~0.467 tangent units ⇒ perceived at `z = ipd/0.467 ≈ 0.14 m` — a floating HUD ~14 cm in front of the face. Invisible pre-VR (mono output).
2. ~~Aspect distortion~~ resolved by HMD-native rendering ([render_resolution.md](render_resolution.md)). The image now has the eye's own aspect, the engine lays out the HUD at that aspect, and it renders correctly.

## HUD layer (live 2026-11-09, `vr/hud.cpp`)

Head-locked, carrier-side, drawn once. What is HUD comes from the engine itself ([reverse_engineering/gui_renderer.md](reverse_engineering/gui_renderer.md)):
- **Classification at build time:** our `RenderShell_EndSubView` (reimplemented, [reimpl.md](reimpl.md)) brackets the HUD/GUI steps after `Hud_DrawWorldMarkers` by `g_PrimWriteCount`. The HUD ranges are published with the record list by our `LtiRenderer_PublishIfNewFrame` reimplementation (`reimpl/render/publish_frame.cpp`, direct calls after `PgPrimitive_PublishFrame`).
- **Laid out at 16:9:** while the layer is in use, the GUI sees one fixed 1920×1080 screen (`hud::kLayoutW/H`) on every thread. Nothing is swapped temporarily; each value is set where the engine produces it. RE: [reverse_engineering/gui_widgets.md](reverse_engineering/gui_widgets.md) (layout, re-layout triggers) and [reverse_engineering/view_blocks.md](reverse_engineering/view_blocks.md) (who reads the screen geometry, on which thread).
  - **UI scale** (view block `+0x34`, read by GUI code only): 2.25 in every block. It's written by our `RenderShell_SetupViewports` (its only writer, reimplemented: [reimpl.md](reimpl.md)) and at the mode switch. The stock H/480 values are saved there first, and the two GUI readers that draw into the eye image get them back at their load via `hooks/hud.cpp` MidHooks (writing raw float bits to `XMM0` without touching x87 state): world markers `0x0060f659`, pinned markers `0x00611809`. This sizes the minimap border (`MinimapWidget_UpdateBorderRect`, every frame on the update thread), text (`TextWidget_OnScreenChange`'s cache), blips and indicators.
  - **Aspect mode** `+0x2bc4`: WIDESCREEN. OnScreenResize snaps it from the render size (4:3 for the HMD's 0.9) before SetupViewports, and SetupRenderTargets' mutated stretch and the device restore re-snap it. So it's set at the end of our `SetupViewports`, after setup / restore (`vr/render_outputs`), and at the switch. In split-screen (not used on PC as far as known), mode 0 picks top/bottom halves, so WIDESCREEN would pick left/right. Readers: Lua `GetScreenRatio`, `GuiMgr_CheckAspectMode` (re-lays out), BeginDisplay's mode-3 pillarbox, split-screen viewports; the camera uses `+0x2bc8/+0x2bcc`. Script-set modes 2/3 are left alone.
  - **W/H, GUI readers only** (the scene and camera keep the real size; all four are clean reimplementations, no register-poke MidHooks, [reimpl.md](reimpl.md)):
    - widget layout: `Widget_CorrectForResolution` (`reimpl/gui/widget_layout.cpp`);
    - the GUI screen info and the scripts' `NewScreenWidth/Height`: `GuiMgr_OnScreenResize` (`reimpl/gui/on_screen_resize.cpp`, replaced at its 4 plaintext call sites);
    - HUD step 4: `Hud_DrawOffscreenIndicators` and `Hud_IndicatorNdcToPixels` (`reimpl/hud/offscreen_indicators.cpp`);
    - Scaleform's display rect: `GuiRenderer_BeginDisplay` (`reimpl/gui/begin_display.cpp`).
  - **Mode switch** (update tick): when switching on, the policy is applied before the mode flag is published; when switching off, the reverse. A build therefore never sees a mismatched scale. Then `reimpl::GuiMgr_OnScreenResize` runs once, `info->viewCount` is kept synced with `shell->viewCount`, and every widget in the draw list is re-laid out directly via `Widget_OnScreenChange` (no bogus view-count poke and no spurious Lua event).
  - Mode = HMD in use (`render_size::hmd_in_use`: session VISIBLE/FOCUSED, already debounced by the runtime) and the layer target exists. There's no debounce of our own, as for the render-size switch ([render_resolution.md](render_resolution.md)). A build records which layout it ran with; only 16:9 builds are drawn as the layer, so the frame or two around a switch keep the stock path. A tracking drop (no pose for the frame) keeps the layer and composites with the last eye FOVs/IPD: the panel is head-locked.
- **Drawn once:** on headset frames, our `SubmitToGPU` takes the HUD records out of the walk. Pass 1 draws them afterwards into a carrier-owned 1920×1080 HUD target: transparent, its own depth-stencil for the minimap's stencil mask, alpha accumulated so the result is premultiplied. Pass 2 skips them. Before the draw, the engine's op-8 handler `RenderCmd_SetScreenConstants` sets the viewport and pixel-to-clip constants for 1920×1080: the engine-2D records carry no op 8 and inherit the view context's 2016×2240 one. The last-technique/pass caches are dropped so the constants upload. Everything is restored afterwards.
- **Composite:** after each pass (after `EndSubmit`, which StretchRects main into the front in menus), `vr/ui_compositor` draws the HUD texture (alongside any other overlay quads and controller laser beams) into that eye's image through `vr/UiPanel.hlsl` using each eye's OpenXR pose and asymmetric FOV: head-locked (`Space::View`) at `hud_distance` metres / `hud_size` degrees wide in gameplay, or on a tethered vertical `Space::Stage` panel with cursor dot and laser beam when a menu or loading screen is active ([menus.md](menus.md)). Device state is restored with a state block, the targets from the engine's bind caches.
- The world markers stay in the eye images. Monitor mode (no headset) keeps the stock HUD.
- The grab indicator rings are drawn into each eye image just before the composite, the same way (state block, front without depth), so the UI overlays stay on top of them ([interaction.md](grab_rings.md)).
- Log: `hud: frames layered=… of …, layout=16:9|stock, relayouts=…` and `ui_compositor: passes=… quads=… beams=… failures=…` every 10 s; `hud: layout -> …` at each switch.

Live: the HUD renders correctly on the panel at a comfortable distance; every headset frame is layered (2 composites per frame), no failures, 90 Hz unchanged at 4× MSAA. The crosshair is on the panel; in this third-person game it lines up somewhat better than before.

16:9 layout: Live 2026-11-09 with the earlier build-time swap: the main menu, the text, the minimap content (1528.5, 756, 225×225) and most HUD elements were correct. The minimap border and the edge-clamped objective icon were about 2× too large, with a rare flicker to the right size. Cause: `MinimapWidget_UpdateBorderRect` reads the live UI scale on the update thread, outside the swap. The swap raced it, and it would also race the camera's W/H reads ([reverse_engineering/view_blocks.md](reverse_engineering/view_blocks.md)). The swap and the TextWidget scale-cache hook are removed; the screen policy above replaces them. **Live 2026-11-09: fixed.** Border quad 346.5 px (154 × 2.25), view-1 UI scale 2.25 in HUD mode and stock 3.0 on the monitor, every headset frame layered. The border, the objective icon and the HUD elements line up, with no flicker.

OPEN:
- ~~`Reticle_UpdateState` reads view 1's W/H for the stinger reticle's size~~ `publish_lock_on` (`reimpl/hud/reticle_state.cpp`) now uses `1920×1080` (`hud::kLayoutW × hud::kLayoutH`) when `hud::layout_16x9()` is active; awaiting live check. Four readers remain unclassified ([reverse_engineering/view_blocks.md](reverse_engineering/view_blocks.md)).
- ~~Bink overlay rects~~ synced to `MovieWidget`'s laid-out `1920×1080` `pixelRect` in reimplemented `MovieWidget_Draw` (`reimpl/gui/movie_widget_draw.cpp`, [menus.md](menus.md#main-menu-bink-video-sync)); live-verified 2026-12-29.
- Destroyable-crate and helicopter-pickup icons fall in the HUD ranges and are on the panel: no longer uncomfortable, but they don't line up with their objects.

## Reticle (live 2026-12-24)

With a VR gun in hand, shots follow the barrel ([weapons.md](weapons.md#aim-ray)). The reticle sits at a fixed spot on the panel and no longer marks where they go, so it is hidden.
- **Where:** the reticle script, as the original developers would have done it ([mod_scripts.md](mod_scripts.md)). Our `MrxGuiHudReticle` (`assets/scripts/MrxGuiHudReticle.lua`): `HandleReticleGunSwitchEvent` treats a `'Normal'` reticle as hidden when `Vr.IsHandAimed(tEvent.uNewCurrentGunGuid)`: the HMD in use and the VR player on foot (any gun, empty hands too), or holding the HUD's gun in a tracked hand while seated. Kept: seat weapons (camera-aimed), `'Homing'` (lock-on launchers), `'Laser'` (the designator), monitor mode.
- **When:** the handler runs on the engine's `GuiWeaponEquippedUpdate`, sent when `HudWeapons_PollChanged` marks the current gun changed. Our reimplementation of it (`reimpl/hud/hud_weapons_poll.cpp`) also counts a change of the gun's hand-aim state (HMD on/off, a seat entered or left), so the event goes out again.
- Log: `script_api: registered the Vr module …` at boot; `script_api: Vr.IsHandAimed(<gun>) -> 0|1` (the first 20 calls).

Live 2026-12-24: no reticle in the headset; our script ran (`Vr.IsHandAimed(…) -> 0` before the HMD was in use, `-> 1` in it).

OPEN:
- **HMD taken off:** no re-publish was seen after `hud: layout -> eye image (stock)` (log ended 6 s later; the GUI may not poll while paused), so the reticle stayed hidden. Accepted for now: monitor-mode gunplay isn't emulated yet. Likely cause found 2026-12-25: the hand-aim record in `HudWeapons_PollChanged` was one record shared by the engine's several publisher instances, so the alternating instances hid the change; now a member of each publisher object (`ReticleStateVr`, our `ReticleState_Create`, [hand_panels.md](hand_panels.md#per-hand-data)). Re-check live.
- Not checked yet: a vehicle gunner seat (reticle expected), the stinger lock-on and the designator spinner.

## World markers per eye (live 2026-11-09, `vr/world_markers.cpp`)

Per-address facts are on the Ghidra plates (`Hud_DrawWorldMarkers` and its callees).
- **Why they were wrong:** each marker is projected with the view's single camera (`World_ProjectToNdc`/`World_ProjectToPixels`), drawn by `Hud_DrawQuad` at a fixed pixel size scaled by `s` = H/480 (≈ 4.7 at 2240 px; one marker kind applies `s` twice), at that projection's depth. Both eyes replay the same records: no stereo, and far too large.
- **Build:** `Hud_DrawQuad` (`0x00617c70`, reimplemented in `reimpl/hud/draw_quad.cpp`; every caller draws markers) notes each emitted quad's record with its centre `(cx, cy)`, half height `hy` (`size * yScale`) and original NDC depth via `world_markers::on_quad`, retiring the MidHook at `0x00617d91`. Its material check `0x006188f0` (`GuiTextureTable_IsLoaded`, previously thought VM-blocked) resolved to native mutated `.text` `0x006c7660` (`GuiTextureTable_IsLoaded_Impl`), which simply calls plaintext `HashTable_FindSlot` (`0x008244e0`) on `[drawCtx+0x10]+0x408` and checks `entry[0xc] != 0`; our reimplementation inlines that single lookup directly. Consecutive quads at the same depth are one marker (background + icon) and share the first quad's centre as anchor. Depth-0 quads (`Hud_DrawPinnedMarkers`, pinned to the screen edge) are left alone.
- **Draw:** per eye, the anchor goes through the pass's mono → eye clip map (`view_rewrite::mono_clip_to_eye`, the same delta the scene gets), and the quad is moved to the eye's anchor and scaled around it to `marker_size` degrees tall (default 3), through the technique's pixel-to-clip screen constant (VS c2 = (2/W, −2/H, −1, 1), `Technique.screenConsts`), read back from the device first and restored after the draw. (The material's VS c0–c1 is the texture-coordinate transform; changing it scrolled the icon textures — first attempt.)
- Log: `markers: placed=… no-delta=… not-pixel-map=… dropped=…` every 10 s.

Live: the icons render correctly, fuse in stereo at their objects' distance, and look about the right size at 3°. ~1,000–2,700 quads placed per second, no misses, 90 Hz unchanged.

OPEN:
- Depth-tested with the single camera's depth, not per eye (no visible problem so far).
- Pinned markers (`Hud_DrawPinnedMarkers`, depth 0, stuck to the screen edge) are unchanged: mono, original size. Under reversed-Z ([depth_precision.md](depth_precision.md)) the HUD draws with the screen-space vertex shaders, whose depth is a literal in the stock sense (pinned markers' 0 = nearest), flipped on the reversed scene depth. A world marker's depth is `World_ProjectToNdc`'s, through the view's reversed projection, so our reimplemented `Hud_DrawQuad` converts a nonzero depth back to the stock sense (1 − d) after noting it, before calling `LtiRenderer_Draw2DBatch`. OPEN (live): world markers still depth-tested; pinned markers and the HUD drawn over the scene.

