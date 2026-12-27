// Picking in the viewport (docs/editor.md "Picking"): the node (or the shown attachment) under a
// screen point, from the view
// and the camera. No GL, no GTK: the viewport only forwards the click.
#pragma once

#include "editor/model/camera.hpp"
#include "editor/model/project.hpp"

namespace mc2vr::editor {

struct Pick {
    int node = -1;         // index into View::nodes, -1 = nothing
    bool hardpoint = false;   // one of the layer's hardpoints (editable)
};

// The node nearest the screen point (x, y) within `threshold` screen units, for a width x height
// viewport (y down). The layer's hardpoints (their origin and axes marker) are preferred: any hardpoint
// within the threshold wins over the other nodes (the skeleton's joints, read-only); among the
// same kind the nearest on screen, then the nearest to the eye. Nodes behind the eye don't count.
Pick pick_node(const View &view, const OrbitCamera &camera, float width, float height, float x, float y,
               float threshold = 10.f);

// The shown attachment (View::attachments index) under the screen point: the nearest whose mesh's
// bounding box, placed on its node, the ray through the point hits; -1 = none.
int pick_attachment(const View &view, const OrbitCamera &camera, float width, float height, float x, float y);

// Distance from p to the segment a-b, in 2D (screen).
float segment_distance(float px, float py, float ax, float ay, float bx, float by);

}  // namespace mc2vr::editor
