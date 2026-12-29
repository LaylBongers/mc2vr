// VR UI stage coordinator (docs/menus.md, docs/hud.md).
//
// Single integration point between the engine hooks/reimplementations
// (reimpl/input/update_mouse.cpp, reimpl/render/submit_to_gpu.cpp) and the VR
// UI subsystems (vr/hud, vr/vr_menu, vr/ui_pointer, vr/ui_compositor,
// vr/gui_layer_targets). Adding a new VR UI panel (handheld PDA, wrist
// minimap, floating support wheel) plugs into ui_stage rather than growing
// engine reimplementations with per-feature includes.
#pragma once

#include <cstdint>

namespace mc2vr::ui_stage {

// Update thread (reimpl/input/update_mouse.cpp, right after MouseDevice_Poll):
// updates interactive VR UI surface producers and resolves dual-hand pointers.
// Returns true if the primary VR pointer moved or 2D widget hover changed and
// Input_UpdateMouse should post an "OnMouseMove" Lua event.
bool on_mouse_poll();

// Render thread (reimpl/render/submit_to_gpu.cpp):
// Frame start: refreshes OpenXR eye poses & STAGE->LOCAL for HUD and overlays.
void begin_frame();
// End of each eye pass (pass 1 = LEFT, 2 = RIGHT): pass 1 assembles the frame's
// stereo overlay quads & controller laser beams; both passes draw them.
void draw(uint32_t pass);

}  // namespace mc2vr::ui_stage
