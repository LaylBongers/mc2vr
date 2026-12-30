// Widget render layers (docs/gui_layers.md): HUD widget subtrees that scripts
// move out of the head-locked HUD panel into their own layer, rendered to a
// named texture that in-world panel models sample (first users: the gun ammo
// counters, one panel per held gun).
//
// The pieces, by thread:
//   - Script (update thread): Vr.SetWidgetLayer(uId, "<layer>") tags a widget
//     (vr/script_api); untagged with "" or nil. A widget's layer is its
//     nearest tagged ancestor's (the parent chain, widget +0xec).
//   - Build (our GuiMgr_DrawViewWidgets, build thread, inside the widget
//     table's critical section): while layers are active, layered widgets are
//     skipped in the stock loop and emitted per layer after the stock passes,
//     each layer in its own sort group (RenderShell slot 8), bracketed by the
//     engine's record write count: on_layer_built.
//   - Publish (PgPrimitive_PublishFrame return, hooks/hud.cpp, build thread):
//     on_publish freezes this build's ranges with the record list.
//   - Render (our PgPrimitive_SubmitToGPU, render thread): the published
//     ranges are taken out of the HUD panel and the eye passes, and drawn into
//     each layer's render target before pass 1's walk, which is registered in
//     the engine's texture registry under texture_name(layer), like the
//     engine's own ColorBufferCopy (vr/gui_layer_targets).
//   - World (update thread): panel models from mc2vr.wad name those textures
//     and are attached to held guns or hands (vr/hand_panels).
#pragma once

#include <cstdint>

namespace mc2vr::gui_layers {

enum Layer : uint8_t {
    kNone = 0,
    kGunLeft = 1,    // the left hand's gun panel
    kGunRight = 2,   // the right hand's gun panel
    kSecondary = 3,  // the held secondary item's panel
    kSupport = 4,    // the held support item's panel
    kPda = 5,        // the handheld PDA screen (engine texture "mc2vr_pda")
    kCount = 6,
};

// Static per-layer target descriptor. Adding a new VR UI layer (e.g. a wrist
// minimap or handheld PDA) adds an enum value above and one row in kSpecs.
struct LayerSpec {
    const char *name;          // script name ("gun_left")
    const char *texture_name;  // engine texture registry name (for modeled diegetic layers), or nullptr for compositor-only
    uint32_t width;            // render target width in pixels
    uint32_t height;           // render target height in pixels
    bool needs_stencil;        // allocate a D24S8 depth-stencil (needed for Flash / Minimap stencil masks)
    bool crop_to_root;         // true: letterbox tagged root rect into target; false: full 1920x1080 layout
    bool on_demand;            // true: only emit when its bit is set in wanted_mask; false: always emit when tagged
};

const LayerSpec &spec(Layer layer);

// "gun_left" / "gun_right" / "secondary" / "support" -> the layer; anything else (incl. "" and null) -> kNone.
Layer layer_by_name(const char *name);
const char *layer_name(Layer layer);

// Layers are active while the HUD layer is (hud::layout_16x9: the HMD in use).
// Inactive: tags are kept but ignored, every widget draws as stock.
bool active();

// ---- tags (script side, update thread; read on the build thread) ----
// widget = the engine widget object for uId (the GUI manager's widget table
// [[g_GuiMgr+0x68]+0x44][uId]); stored with the tag so a reused uId slot
// doesn't inherit it.
void set_widget_layer(uint32_t uid, const void *widget, Layer layer);
// The tag set on exactly this widget (not inherited), kNone if none or stale.
Layer own_layer(uint32_t uid, const void *widget);
// Whether any widget is tagged (the build skips the parent walks otherwise).
bool any_tags();

// ---- on-demand wanted mask (update thread -> build thread) ----
// Bitmask (bit 1u << layer) of on-demand layers that currently have a live
// in-world panel sampling them (driven by hand_panels and pda_handheld).
// Unwanted on-demand layers are still suppressed from the head-locked HUD walk,
// but skip layer emission in GuiMgr_DrawViewWidgets so their render targets stay idle.
void set_wanted_mask(uint32_t mask);
void set_layer_wanted(Layer layer, bool wanted);
// Build thread: true for always-on layers (!on_demand) and for on-demand
// layers whose bit is set in the wanted mask; false for kNone/invalid.
bool layer_wanted(Layer layer);

// ---- build side (our GuiMgr_DrawViewWidgets, build thread) ----
// A pixel rect in the HUD layer's layout space (hud::kLayoutW x kLayoutH).
struct Rect {
    float x1, y1, x2, y2;
};
// The layer's records of this build are [first, end) (write counts around its
// emission), its root's cached pixel rect (the tagged widget's +0x40..), and
// whether any Flash / Minimap widget was emitted into it.
// Called once per layer per build that emitted any widget of it.
void on_layer_built(Layer layer, uint32_t first, uint32_t end, const Rect &root, bool has_stencil_widgets = false);
// PgPrimitive_PublishFrame return: this build's ranges go with the list just
// published; layers without a call since the last publish publish empty.
void on_publish();

// ---- render side (our PgPrimitive_SubmitToGPU, render thread) ----
struct Published {
    uint32_t first = 0, end = 0;  // [first, end) record indices; empty if first == end
    Rect root{};
    bool has_stencil_widgets = false;
};
// The ranges published with the list being drawn (a snapshot: call once per
// frame, before pass 1, and use the copy for both passes).
void published(Published (&out)[kCount]);

} // namespace mc2vr::gui_layers
