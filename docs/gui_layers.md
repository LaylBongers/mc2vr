# Widget render layers

HUD widget subtrees that a script moves out of the head-locked HUD panel ([hud.md](hud.md)) into a layer of their own: a per-layer render target (`LayerSpec`: name, optional engine texture name, width×height, `needs_stencil`, `crop_to_root`) that either an in-world model material or `vr/ui_compositor` samples. Users: the four in-world hand panels ([hand_panels.md](hand_panels.md)) — `gun_left` (`512×256`, `mc2vr_gun_left`), `gun_right` (`512×256`, `mc2vr_gun_right`), `secondary` (`512×256`, `mc2vr_secondary`), and `support` (`1024×512`, `mc2vr_support`). Contract: `src/carrier/vr/gui_layers.hpp`. Since 2026-12-24; generalized to per-layer specs + Flash/Minimap support 2026-12-29.

## Tags (script, update thread)

- `Vr.SetWidgetLayer(uId, sLayer)` ([mod_scripts.md](mod_scripts.md)): `"gun_left"` / `"gun_right"` / `"secondary"` / `"support"`; `""`, nil or any other string untags. `uId` as the GUI bindings take it: light userdata (`LuaArg_GetLightUserdata`), resolved as `[[g_GuiMgr+0x68]+0x44][uId]`, range-checked against `+0x4c`. An unknown uId is ignored (logged).
- A widget's layer is its nearest tagged ancestor's (parent link `+0xec`, the widget included). Tag the root of the subtree.
- The tag table (`vr/gui_layers.cpp`): 32 entries, each one 64-bit atomic (widget pointer, uId, layer), written by the update thread only, read lock-free by the build thread. A tag matches only its own widget object, so a reused uId slot doesn't inherit it; each write drops tags whose widget left its uId slot.
- Tags are kept while layers are inactive and ignored: every widget draws stock.

## Build (our `GuiMgr_DrawViewWidgets`, build thread)

Reimplemented ([reimpl.md](reimpl.md)); RE on the Ghidra plate. While `gui_layers::active()` (= `hud::layout_16x9()`, the HMD in use) and some widget is tagged:
- The stock walk resolves each drawn widget's layer; layered image, text, sprite, minimap (3), and flash (6) widgets are collected per layer instead of drawn in the stock walk (always suppressed from the head-locked HUD regardless of `layer_wanted`). Unhandled widget types draw stock (logged once).
- **On-demand emission:** `set_wanted_mask(mask)` (update thread, atomic release, driven by `hand_panels::on_frame()`) records which texture-backed layers have a live in-world panel. `layer_wanted(layer)` (build thread, atomic acquire) returns true for overlay-only layers (`texture_name == nullptr`) and for texture-backed layers whose bit (`1u << layer`) is set.
- After the stock deferred passes, inside the table's critical section, per layer where `layer_wanted(layer)` is true and widgets were collected: `g_PrimWriteCount` noted, then its 2D widgets (fresh batch state), deferred `MinimapWidget_DrawBorder`, `FlashWidget` (`Widget_Draw(w, nullptr)`), and `MinimapWidget_Draw` are emitted in stock relative order, each in its own sort group (slot 8/9), write count noted, `on_layer_built(layer, first, end, root rect, has_stencil_widgets)`. Unwanted layers skip emission and publish an empty range `[0, 0)`. The root rect is the tagged root's pixel rect through its vtbl `+0x20` (the walk's own getter; base: the cache at `+0x40`), in the HUD layout's pixels (1920×1080).
- The records stay inside the HUD ranges; the render side (our `PgPrimitive_SubmitToGPU`, `vr/gui_layer_targets`) takes them out of the panel and the eye passes and draws them directly into each layer's target.

## Publish

`on_publish` inside our `LtiRenderer_PublishIfNewFrame` reimplementation (`reimpl/render/publish_frame.cpp`, right after `PgPrimitive_PublishFrame` and `hud::on_publish`) freezes this build's ranges with the list under an SRW lock; layers not built publish empty. `published()` (render thread, once per frame) copies them, empty unless the published list is the one being drawn (`g_PrimitiveBase`, as `hud::begin_frame` checks).

## Log

- `script_api: Vr.SetWidgetLayer(<uId>, "<layer>") -> <layer>|none[ (no such widget, ignored)]`, `script_api: Vr.IsActive() -> 0|1` (first 20 each).
- `gui_layers: <layer> built: records [a, b), root rect (…)` (first 3 per layer).
- `gui_layers: publishes=…, built gun_left=… gun_right=… secondary=… support=…, tags=…, active=…` every 10 s while tags exist or layers were built.
- Once: second tagged root in a layer, more than 128 widgets in a layer, a layer built twice in a frame (two views: only the first range is published), a layered minimap/flash widget; `dropped the stale tag …`; `tag table full`.

## OPEN

- Live 2026-12-24: the HUD and menus look and sort as before; the right-hand gun counter is emitted as its layer and shown on its gun panel.
- A layer emitted in two views of one build publishes only the first range (split-screen; not used on PC as far as known).
- Layered widgets keep their HUD layout positions; the render side maps the root rect to the target.
