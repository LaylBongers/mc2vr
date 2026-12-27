// The viewport's OpenGL 3.3 core renderer (docs/editor.md): the model and its shown attachments
// with their materials' diffuse textures (else grey; headlight shading), a posed view's model
// skinned by its pose (View::posed: linear blend skinning on the GPU), the skeleton as lines,
// hardpoints as axes markers, a ground grid. Draws into whatever framebuffer is bound (the
// GtkGLArea's). Needs a current context with libepoxy; no GTK.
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
    // Takes a new view: a mesh or texture is uploaded only if it isn't on the GPU already (a
    // transform preview or a selection keeps them; ones no longer drawn are freed), the skeleton
    // and markers always (they're small).
    void set_view(const View &view);
    // Draws into a width x height framebuffer (device pixels); `selected` = the node index of the
    // selection (larger axes; a node that isn't a hardpoint gets them too), -1 = none. A new
    // selection rebuilds only the markers. `overlay`: triangles drawn last, over everything,
    // blended (per vertex xyz in model space, rgba: the gizmo, Gizmo::geometry). `textured`: the
    // materials' textures, else every mesh grey.
    void draw(int width, int height, const OrbitCamera &camera, int selected = -1,
              const std::vector<float> &overlay = {}, bool textured = true);

private:
    struct Gl;
    std::unique_ptr<Gl> gl_;
};

}  // namespace mc2vr::editor
