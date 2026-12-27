#include "editor/render/renderer.hpp"

#include <epoxy/gl.h>

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
#include <vector>

namespace mc2vr::editor {

namespace {

const char *MESH_VS = R"(#version 330 core
layout(location = 0) in vec3 pos;
layout(location = 1) in vec3 nrm;
uniform mat4 vp;
out vec3 v_nrm;
out vec3 v_pos;
void main() { v_nrm = nrm; v_pos = pos; gl_Position = vp * vec4(pos, 1.0); }
)";

const char *MESH_FS = R"(#version 330 core
in vec3 v_nrm;
in vec3 v_pos;
uniform vec3 eye;
out vec4 color;
void main() {
    vec3 n = normalize(v_nrm);
    vec3 l = normalize(eye - v_pos);
    float d = abs(dot(n, l));                 // two-sided: stock meshes mix windings (shells)
    float key = max(dot(n, normalize(vec3(0.4, 1.0, 0.6))), 0.0);
    vec3 base = vec3(0.62, 0.60, 0.57);
    color = vec4(base * (0.18 + 0.62 * d + 0.25 * key), 1.0);
}
)";

const char *LINE_VS = R"(#version 330 core
layout(location = 0) in vec3 pos;
layout(location = 1) in vec3 col;
uniform mat4 vp;
out vec3 v_col;
void main() { v_col = col; gl_Position = vp * vec4(pos, 1.0); }
)";

const char *LINE_FS = R"(#version 330 core
in vec3 v_col;
out vec4 color;
void main() { color = vec4(v_col, 1.0); }
)";

const char *OVERLAY_VS = R"(#version 330 core
layout(location = 0) in vec3 pos;
layout(location = 1) in vec4 col;
uniform mat4 vp;
out vec4 v_col;
void main() { v_col = col; gl_Position = vp * vec4(pos, 1.0); }
)";

const char *OVERLAY_FS = R"(#version 330 core
in vec4 v_col;
out vec4 color;
void main() { color = v_col; }
)";

GLuint compile(GLenum type, const char *src)
{
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetShaderInfoLog(s, sizeof log, nullptr, log);
        throw std::runtime_error(std::string("shader: ") + log);
    }
    return s;
}

GLuint program(const char *vs, const char *fs)
{
    GLuint p = glCreateProgram(), a = compile(GL_VERTEX_SHADER, vs), b = compile(GL_FRAGMENT_SHADER, fs);
    glAttachShader(p, a);
    glAttachShader(p, b);
    glLinkProgram(p);
    glDeleteShader(a);
    glDeleteShader(b);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetProgramInfoLog(p, sizeof log, nullptr, log);
        throw std::runtime_error(std::string("program: ") + log);
    }
    return p;
}

struct LineBuf {
    std::vector<float> data;   // pos xyz, colour rgb
    void add(const std::array<float, 3> &a, const std::array<float, 3> &b, const std::array<float, 3> &c)
    {
        data.insert(data.end(), {a[0], a[1], a[2], c[0], c[1], c[2], b[0], b[1], b[2], c[0], c[1], c[2]});
    }
};

}  // namespace

struct Renderer::Gl {
    GLuint mesh_prog = 0, line_prog = 0, overlay_prog = 0;
    GLuint overlay_vao = 0, overlay_vbo = 0;
    GLuint mesh_vao = 0, mesh_vbo[3] = {0, 0, 0};
    GLuint bone_vao = 0, bone_vbo = 0, mark_vao = 0, mark_vbo = 0, grid_vao = 0, grid_vbo = 0;
    GLsizei mesh_indices = 0, bone_verts = 0, mark_verts = 0, grid_verts = 0;
    bool ready = false;
    std::shared_ptr<const assets::Preview> mesh;   // the uploaded mesh
    // the markers' inputs (rebuilt when they or the selection change)
    std::vector<assets::PreviewNode> nodes;
    std::vector<int> hardpoints;
    int marked = -1;
    bool markers_dirty = true;
};

Renderer::Renderer() : gl_(std::make_unique<Gl>()) {}
Renderer::~Renderer() = default;

void Renderer::init()
{
    Gl &g = *gl_;
    g.mesh_prog = program(MESH_VS, MESH_FS);
    g.line_prog = program(LINE_VS, LINE_FS);
    g.overlay_prog = program(OVERLAY_VS, OVERLAY_FS);
    glGenVertexArrays(1, &g.overlay_vao);
    glGenBuffers(1, &g.overlay_vbo);
    glBindVertexArray(g.overlay_vao);
    glBindBuffer(GL_ARRAY_BUFFER, g.overlay_vbo);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 28, nullptr);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, 28, reinterpret_cast<void *>(12));
    glEnableVertexAttribArray(1);
    glGenVertexArrays(1, &g.mesh_vao);
    glGenBuffers(3, g.mesh_vbo);
    glBindVertexArray(g.mesh_vao);
    glBindBuffer(GL_ARRAY_BUFFER, g.mesh_vbo[0]);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 12, nullptr);
    glEnableVertexAttribArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, g.mesh_vbo[1]);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 12, nullptr);
    glEnableVertexAttribArray(1);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g.mesh_vbo[2]);
    for (auto [vao, vbo] : {std::pair{&g.bone_vao, &g.bone_vbo}, {&g.mark_vao, &g.mark_vbo}, {&g.grid_vao, &g.grid_vbo}}) {
        glGenVertexArrays(1, vao);
        glGenBuffers(1, vbo);
        glBindVertexArray(*vao);
        glBindBuffer(GL_ARRAY_BUFFER, *vbo);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 24, nullptr);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 24, reinterpret_cast<void *>(12));
        glEnableVertexAttribArray(1);
    }
    glBindVertexArray(0);
    // ground grid: 4 m, 0.25 m steps, y = 0
    LineBuf grid;
    for (int i = -8; i <= 8; i++) {
        float x = float(i) * 0.25f;
        std::array<float, 3> c = i == 0 ? std::array<float, 3>{0.42f, 0.42f, 0.46f} : std::array<float, 3>{0.27f, 0.27f, 0.30f};
        grid.add({x, 0, -2}, {x, 0, 2}, c);
        grid.add({-2, 0, x}, {2, 0, x}, c);
    }
    glBindBuffer(GL_ARRAY_BUFFER, g.grid_vbo);
    glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(grid.data.size() * 4), grid.data.data(), GL_STATIC_DRAW);
    g.grid_verts = GLsizei(grid.data.size() / 6);
    g.ready = true;
}

void Renderer::shutdown()
{
    Gl &g = *gl_;
    if (!g.ready)
        return;
    glDeleteBuffers(3, g.mesh_vbo);
    GLuint bufs[] = {g.bone_vbo, g.mark_vbo, g.grid_vbo, g.overlay_vbo};
    glDeleteBuffers(4, bufs);
    GLuint vaos[] = {g.mesh_vao, g.bone_vao, g.mark_vao, g.grid_vao, g.overlay_vao};
    glDeleteVertexArrays(5, vaos);
    glDeleteProgram(g.mesh_prog);
    glDeleteProgram(g.line_prog);
    glDeleteProgram(g.overlay_prog);
    *gl_ = Gl{};
}

namespace {

std::array<float, 3> origin_of(const assets::PreviewNode &n)
{
    return {float(n.rest[12]), float(n.rest[13]), float(n.rest[14])};
}

}  // namespace

void Renderer::set_view(const View &view)
{
    Gl &g = *gl_;
    if (view.mesh != g.mesh) {
        static const assets::Preview none;
        const assets::Preview &p = view.mesh ? *view.mesh : none;
        glBindVertexArray(g.mesh_vao);
        glBindBuffer(GL_ARRAY_BUFFER, g.mesh_vbo[0]);
        glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(p.positions.size() * 4), p.positions.data(), GL_STATIC_DRAW);
        glBindBuffer(GL_ARRAY_BUFFER, g.mesh_vbo[1]);
        glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(p.normals.size() * 4), p.normals.data(), GL_STATIC_DRAW);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g.mesh_vbo[2]);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, GLsizeiptr(p.indices.size() * 4), p.indices.data(), GL_STATIC_DRAW);
        glBindVertexArray(0);
        g.mesh_indices = GLsizei(p.indices.size());
        g.mesh = view.mesh;
    }

    // bones: parent -> child; hardpoints' links in their own colour. Not from a parent at the model
    // origin (a root / grouping node: a vehicle's parts all hang on one, the lines would only
    // radiate from the origin)
    const std::vector<assets::PreviewNode> &nodes = view.nodes;
    LineBuf bones;
    for (std::size_t i = 0; i < nodes.size(); i++) {
        int par = nodes[i].parent;
        if (par < 0 || std::size_t(par) >= nodes.size())
            continue;
        const assets::PreviewNode &pn = nodes[std::size_t(par)];
        if (std::abs(pn.rest[12]) + std::abs(pn.rest[13]) + std::abs(pn.rest[14]) < 1e-4)
            continue;
        bool hardpoint = std::find(view.hardpoints.begin(), view.hardpoints.end(), int(i)) != view.hardpoints.end();
        bones.add(origin_of(nodes[std::size_t(par)]), origin_of(nodes[i]),
                  hardpoint ? std::array<float, 3>{0.2f, 0.8f, 1.0f} : std::array<float, 3>{0.95f, 0.75f, 0.2f});
    }
    glBindBuffer(GL_ARRAY_BUFFER, g.bone_vbo);
    glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(bones.data.size() * 4), bones.data.data(), GL_DYNAMIC_DRAW);
    g.bone_verts = GLsizei(bones.data.size() / 6);
    g.nodes = view.nodes;
    g.hardpoints = view.hardpoints;
    g.markers_dirty = true;
}

namespace {

// XYZ axes (red, green, blue) at every hardpoint, larger at the selected one (also a selected node
// that isn't a hardpoint)
void build_markers(const std::vector<assets::PreviewNode> &nodes, std::vector<int> hardpoints, int selected,
                   LineBuf &marks)
{
    if (selected >= 0 && std::find(hardpoints.begin(), hardpoints.end(), selected) == hardpoints.end())
        hardpoints.push_back(selected);
    for (int i : hardpoints) {
        if (i < 0 || std::size_t(i) >= nodes.size())
            continue;
        const auto &m = nodes[std::size_t(i)].rest;
        auto o = origin_of(nodes[std::size_t(i)]);
        bool sel = i == selected;
        float len = sel ? 0.12f : 0.06f, dim = sel ? 1.f : 0.65f;
        for (int a = 0; a < 3; a++) {
            // row-vector matrices: row a is the image of axis a
            std::array<float, 3> d{float(m[std::size_t(4 * a)]), float(m[std::size_t(4 * a + 1)]), float(m[std::size_t(4 * a + 2)])};
            float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            if (l > 0)
                for (float &x : d)
                    x /= l;
            std::array<float, 3> c{0, 0, 0};
            c[std::size_t(a)] = dim;
            if (sel)
                for (int k = 0; k < 3; k++)
                    if (k != a)
                        c[std::size_t(k)] = 0.25f;
            marks.add(o, {o[0] + d[0] * len, o[1] + d[1] * len, o[2] + d[2] * len}, c);
        }
    }
}

}  // namespace

void Renderer::draw(int width, int height, const OrbitCamera &camera, int selected, const std::vector<float> &overlay)
{
    Gl &g = *gl_;
    if (g.ready && (g.markers_dirty || selected != g.marked)) {
        LineBuf marks;
        build_markers(g.nodes, g.hardpoints, selected, marks);
        glBindBuffer(GL_ARRAY_BUFFER, g.mark_vbo);
        glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(marks.data.size() * 4), marks.data.data(), GL_DYNAMIC_DRAW);
        g.mark_verts = GLsizei(marks.data.size() / 6);
        g.marked = selected;
        g.markers_dirty = false;
    }
    glViewport(0, 0, width, height);
    glClearColor(0.13f, 0.14f, 0.16f, 1.f);
    glClearDepth(1.0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    if (!g.ready)
        return;
    Mat4 vp = camera.view_projection(float(width) / float(std::max(1, height)));
    auto eye = camera.eye();
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDisable(GL_CULL_FACE);

    glUseProgram(g.line_prog);
    glUniformMatrix4fv(glGetUniformLocation(g.line_prog, "vp"), 1, GL_FALSE, vp.data());
    glBindVertexArray(g.grid_vao);
    glDrawArrays(GL_LINES, 0, g.grid_verts);

    if (g.mesh_indices) {
        glUseProgram(g.mesh_prog);
        glUniformMatrix4fv(glGetUniformLocation(g.mesh_prog, "vp"), 1, GL_FALSE, vp.data());
        glUniform3f(glGetUniformLocation(g.mesh_prog, "eye"), eye[0], eye[1], eye[2]);
        glBindVertexArray(g.mesh_vao);
        glDrawElements(GL_TRIANGLES, g.mesh_indices, GL_UNSIGNED_INT, nullptr);
    }
    // skeleton and markers over the mesh (x-ray): they're inside it
    glDisable(GL_DEPTH_TEST);
    glUseProgram(g.line_prog);
    glBindVertexArray(g.bone_vao);
    glDrawArrays(GL_LINES, 0, g.bone_verts);
    glBindVertexArray(g.mark_vao);
    glDrawArrays(GL_LINES, 0, g.mark_verts);
    if (!overlay.empty()) {
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glUseProgram(g.overlay_prog);
        glUniformMatrix4fv(glGetUniformLocation(g.overlay_prog, "vp"), 1, GL_FALSE, vp.data());
        glBindVertexArray(g.overlay_vao);
        glBindBuffer(GL_ARRAY_BUFFER, g.overlay_vbo);
        glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(overlay.size() * 4), overlay.data(), GL_STREAM_DRAW);
        glDrawArrays(GL_TRIANGLES, 0, GLsizei(overlay.size() / 7));
        glDisable(GL_BLEND);
    }
    glBindVertexArray(0);
    glUseProgram(0);
}

}  // namespace mc2vr::editor
