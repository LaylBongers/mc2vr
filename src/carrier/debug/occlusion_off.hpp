// debug_occlusion_off=on: the engine's occlusion culling off, for A/B
// measurements of what it saves (docs/occluder_boxes.md).
//
// Our ViewObjects_DrawAndEmitOcclusionBoxes (reimpl/render/view_objects.cpp)
// emits no occlusion boxes while it is on. Without boxes no object gets a new
// query ring id, and an object without one counts as visible: every object
// passing the frustum cull is drawn. For telling whether a visual issue comes
// from occlusion culling (vr/occlusion_queries.hpp).
#pragma once

namespace mc2vr::occlusion_off {

// mc2vr.conf debug_occlusion_off=on|off (default off). False on bad input.
bool set_enabled(const char *value);

// Tap: true while the boxes are to be left out.
bool boxes_off();

} // namespace mc2vr::occlusion_off
