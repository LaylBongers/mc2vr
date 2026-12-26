// The viewport's OpenGL 3.3 core renderer (docs/editor.md): the model untextured (headlight
// shading), the skeleton as lines, records as axes markers, a ground grid. Draws into whatever
// framebuffer is bound (GtkGLArea's, or the headless test's FBO). Needs a current context with
// libepoxy; no GTK.
#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "editor/model/camera.hpp"
#include "editor/model/project.hpp"

namespace mc2vr::editor {

class Renderer {
public:
    Renderer();
    ~Renderer();
    // GL objects: call with the context current (realize / unrealize).
    void init();
    void shutdown();
    // Takes a new view: the mesh is uploaded only if it isn't the one drawn already (a transform
    // preview or a selection keeps it), the skeleton and markers always (they're small).
    void set_view(const View &view);
    // Draws into a width x height framebuffer (device pixels); `selected` = the node index of the
    // selection (larger axes; a node that isn't a record gets them too), -1 = none. A new
    // selection rebuilds only the markers. `overlay`: triangles drawn last, over everything,
    // blended (per vertex xyz in model space, rgba: the gizmo, Gizmo::geometry).
    void draw(int width, int height, const OrbitCamera &camera, int selected = -1,
              const std::vector<float> &overlay = {});

private:
    struct Gl;
    std::unique_ptr<Gl> gl_;
};

}  // namespace mc2vr::editor
