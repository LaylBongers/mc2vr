#include "editor/render/renderer.hpp"

#include <epoxy/gl.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "assets/texture.hpp"

namespace mc2vr::editor {

namespace {

// `model`: the mesh's placement in the host model's space (an attachment's; else identity, rigid).
// `skinned`: linear blend skinning by the vertex's binds (Preview::joints / weights), each bind's
// matrix (bind x posed node, row-vector) as 4 texel rows of the `skin` buffer texture.
const char *MESH_VS = R"(#version 330 core
layout(location = 0) in vec3 pos;
layout(location = 1) in vec3 nrm;
layout(location = 2) in vec2 uv;
layout(location = 3) in uvec4 joints;
layout(location = 4) in vec4 weights;
uniform mat4 vp;
uniform mat4 model;
uniform bool skinned;
uniform samplerBuffer skin;
out vec3 v_nrm;
out vec3 v_pos;
out vec2 v_uv;
mat4 bind_matrix(uint j) {
    int b = int(j) * 4;
    return mat4(texelFetch(skin, b), texelFetch(skin, b + 1), texelFetch(skin, b + 2), texelFetch(skin, b + 3));
}
void main() {
    mat4 s = mat4(1.0);
    if (skinned)
        s = weights.x * bind_matrix(joints.x) + weights.y * bind_matrix(joints.y) +
            weights.z * bind_matrix(joints.z) + weights.w * bind_matrix(joints.w);
    mat4 m = model * s;
    vec4 p = m * vec4(pos, 1.0);
    v_nrm = mat3(m) * nrm;
    v_pos = p.xyz;
    v_uv = uv;
    gl_Position = vp * p;
}
)";

// the material's diffuse texture (else grey) with the headlight shading; `alpha_test`: texels
// under half alpha are cut (alpha-tested and blended materials alike)
const char *MESH_FS = R"(#version 330 core
in vec3 v_nrm;
in vec3 v_pos;
in vec2 v_uv;
uniform vec3 eye;
uniform sampler2D tex;
uniform bool textured;
uniform bool alpha_test;
out vec4 color;
void main() {
    vec4 base = vec4(0.62, 0.60, 0.57, 1.0);
    if (textured) {
        base = texture(tex, v_uv);
        if (alpha_test && base.a < 0.5)
            discard;
    }
    vec3 n = normalize(v_nrm);
    vec3 l = normalize(eye - v_pos);
    float d = abs(dot(n, l));                 // two-sided: stock meshes mix windings (shells)
    float key = max(dot(n, normalize(vec3(0.4, 1.0, 0.6))), 0.0);
    color = vec4(base.rgb * (0.18 + 0.62 * d + 0.25 * key), 1.0);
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

// A mesh on the GPU (positions, normals, uvs, joints, weights, indices), kept while a view draws it.
struct GpuMesh {
    GLuint vao = 0, vbo[6] = {0, 0, 0, 0, 0, 0};
    std::shared_ptr<const assets::Preview> src;
};

// A texture on the GPU, kept while a view draws it.
struct GpuTexture {
    GLuint id = 0;
    std::shared_ptr<const assets::Texture> src;
};

GpuMesh upload_mesh(std::shared_ptr<const assets::Preview> p)
{
    GpuMesh m;
    m.src = std::move(p);
    glGenVertexArrays(1, &m.vao);
    glGenBuffers(6, m.vbo);
    glBindVertexArray(m.vao);
    const assets::Preview &pv = *m.src;
    const std::vector<float> *attr[4] = {&pv.positions, &pv.normals, &pv.uvs, &pv.weights};
    const GLuint loc[4] = {0, 1, 2, 4}, buf[4] = {0, 1, 2, 4};
    const GLint size[4] = {3, 3, 2, 4};
    for (int k = 0; k < 4; k++) {
        glBindBuffer(GL_ARRAY_BUFFER, m.vbo[buf[k]]);
        glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(attr[k]->size() * 4), attr[k]->data(), GL_STATIC_DRAW);
        glVertexAttribPointer(loc[k], size[k], GL_FLOAT, GL_FALSE, size[k] * 4, nullptr);
        glEnableVertexAttribArray(loc[k]);
    }
    glBindBuffer(GL_ARRAY_BUFFER, m.vbo[3]);
    glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(pv.joints.size() * 2), pv.joints.data(), GL_STATIC_DRAW);
    glVertexAttribIPointer(3, 4, GL_UNSIGNED_SHORT, 8, nullptr);
    glEnableVertexAttribArray(3);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m.vbo[5]);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, GLsizeiptr(pv.indices.size() * 4), pv.indices.data(), GL_STATIC_DRAW);
    glBindVertexArray(0);
    return m;
}

void free_mesh(GpuMesh &m)
{
    glDeleteBuffers(6, m.vbo);
    glDeleteVertexArrays(1, &m.vao);
}

// DXT levels as they are where the driver has S3TC (desktop GL: GL_EXT_texture_compression_s3tc),
// else decoded to RGBA (assets::texture_rgba); 0 for a format neither knows.
GLuint upload_texture(const assets::Texture &t, bool s3tc)
{
    GLenum dxt = t.info.format == assets::TEX_DXT1   ? GL_COMPRESSED_RGBA_S3TC_DXT1_EXT
                 : t.info.format == assets::TEX_DXT3 ? GL_COMPRESSED_RGBA_S3TC_DXT3_EXT
                 : t.info.format == assets::TEX_DXT5 ? GL_COMPRESSED_RGBA_S3TC_DXT5_EXT
                                                     : 0;
    GLuint id = 0;
    glGenTextures(1, &id);
    glBindTexture(GL_TEXTURE_2D, id);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    GLint levels = 0;
    for (std::size_t i = 0; i < t.mips.size(); i++, levels++) {
        int w = t.width(i), h = t.height(i);
        if (dxt && s3tc) {
            glCompressedTexImage2D(GL_TEXTURE_2D, GLint(i), dxt, w, h, 0, GLsizei(t.mips[i].size()), t.mips[i].data());
            continue;
        }
        std::vector<std::uint8_t> rgba = assets::texture_rgba(t.info.format, w, h, t.mips[i]);
        if (rgba.empty())
            break;
        glTexImage2D(GL_TEXTURE_2D, GLint(i), GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    }
    if (!levels) {
        glDeleteTextures(1, &id);
        return 0;
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, levels - 1);   // stock chains stop at 4x4
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glBindTexture(GL_TEXTURE_2D, 0);
    return id;
}

using Mat16 = std::array<double, 16>;

// a · b, row vectors (a first)
Mat16 mul(const Mat16 &a, const Mat16 &b)
{
    Mat16 r{};
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            for (int k = 0; k < 4; k++)
                r[std::size_t(4 * i + j)] += a[std::size_t(4 * i + k)] * b[std::size_t(4 * k + j)];
    return r;
}

}  // namespace

struct Renderer::Gl {
    GLuint mesh_prog = 0, line_prog = 0, overlay_prog = 0;
    GLuint overlay_vao = 0, overlay_vbo = 0;
    GLuint bone_vao = 0, bone_vbo = 0, mark_vao = 0, mark_vbo = 0, grid_vao = 0, grid_vbo = 0;
    GLuint skin_buf = 0, skin_tex = 0;   // the posed view's bind matrices (a buffer texture)
    bool skinned = false;
    GLsizei bone_verts = 0, mark_verts = 0, grid_verts = 0;
    bool ready = false, s3tc = false;
    // what the view draws: its mesh at the model origin, each attachment at local x its node
    std::map<const assets::Preview *, GpuMesh> meshes;
    std::map<const assets::Texture *, GpuTexture> textures;
    std::shared_ptr<const assets::Preview> mesh;
    std::vector<ViewAttachment> attachments;
    std::map<std::uint32_t, GLuint> texture_of;   // texture name hash -> GL texture (0: none)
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
    g.s3tc = epoxy_has_gl_extension("GL_EXT_texture_compression_s3tc");
    glGenBuffers(1, &g.skin_buf);
    glGenTextures(1, &g.skin_tex);
    glBindBuffer(GL_TEXTURE_BUFFER, g.skin_buf);
    glBufferData(GL_TEXTURE_BUFFER, 64, nullptr, GL_DYNAMIC_DRAW);
    glBindTexture(GL_TEXTURE_BUFFER, g.skin_tex);
    glTexBuffer(GL_TEXTURE_BUFFER, GL_RGBA32F, g.skin_buf);
    glBindTexture(GL_TEXTURE_BUFFER, 0);
    glBindBuffer(GL_TEXTURE_BUFFER, 0);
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
    for (auto &[p, m] : g.meshes)
        free_mesh(m);
    for (auto &[p, t] : g.textures)
        glDeleteTextures(1, &t.id);
    GLuint bufs[] = {g.bone_vbo, g.mark_vbo, g.grid_vbo, g.overlay_vbo, g.skin_buf};
    glDeleteBuffers(5, bufs);
    glDeleteTextures(1, &g.skin_tex);
    GLuint vaos[] = {g.bone_vao, g.mark_vao, g.grid_vao, g.overlay_vao};
    glDeleteVertexArrays(4, vaos);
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
    // the meshes and textures the view draws: uploaded once, dropped when no longer drawn
    std::set<const assets::Preview *> meshes;
    auto want_mesh = [&](const std::shared_ptr<const assets::Preview> &p) {
        if (!p)
            return;
        meshes.insert(p.get());
        if (!g.meshes.count(p.get()))
            g.meshes.emplace(p.get(), upload_mesh(p));
    };
    want_mesh(view.mesh);
    for (const ViewAttachment &a : view.attachments)
        want_mesh(a.mesh);
    for (auto it = g.meshes.begin(); it != g.meshes.end();)
        if (meshes.count(it->first)) {
            ++it;
        } else {
            free_mesh(it->second);
            it = g.meshes.erase(it);
        }
    std::set<const assets::Texture *> textures;
    g.texture_of.clear();
    for (const auto &[hash, t] : view.textures) {
        textures.insert(t.get());
        auto it = g.textures.find(t.get());
        if (it == g.textures.end())
            it = g.textures.emplace(t.get(), GpuTexture{upload_texture(*t, g.s3tc), t}).first;
        g.texture_of[hash] = it->second.id;
    }
    for (auto it = g.textures.begin(); it != g.textures.end();)
        if (textures.count(it->first)) {
            ++it;
        } else {
            glDeleteTextures(1, &it->second.id);
            it = g.textures.erase(it);
        }
    g.mesh = view.mesh;
    g.attachments = view.attachments;
    // a pose: each bind's matrix, bind x the posed node (row-vector, 4 rows of RGBA32F)
    g.skinned = view.posed && view.mesh && !view.mesh->binds.empty();
    if (g.skinned) {
        std::vector<float> rows;
        rows.reserve(view.mesh->binds.size() * 16);
        const Mat16 identity = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        for (const assets::PreviewBind &b : view.mesh->binds) {
            bool posed = b.node >= 0 && std::size_t(b.node) < view.nodes.size();
            Mat16 m = posed ? mul(b.bind, view.nodes[std::size_t(b.node)].rest) : identity;
            for (double x : m)
                rows.push_back(float(x));
        }
        glBindBuffer(GL_TEXTURE_BUFFER, g.skin_buf);
        glBufferData(GL_TEXTURE_BUFFER, GLsizeiptr(rows.size() * 4), rows.data(), GL_DYNAMIC_DRAW);
        glBindBuffer(GL_TEXTURE_BUFFER, 0);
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

void Renderer::draw(int width, int height, const OrbitCamera &camera, int selected, const std::vector<float> &overlay,
                    bool textured)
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

    glUseProgram(g.mesh_prog);
    glUniformMatrix4fv(glGetUniformLocation(g.mesh_prog, "vp"), 1, GL_FALSE, vp.data());
    glUniform3f(glGetUniformLocation(g.mesh_prog, "eye"), eye[0], eye[1], eye[2]);
    glUniform1i(glGetUniformLocation(g.mesh_prog, "tex"), 0);
    glActiveTexture(GL_TEXTURE0);
    GLint u_model = glGetUniformLocation(g.mesh_prog, "model"), u_textured = glGetUniformLocation(g.mesh_prog, "textured"),
          u_alpha = glGetUniformLocation(g.mesh_prog, "alpha_test"), u_skinned = glGetUniformLocation(g.mesh_prog, "skinned");
    glUniform1i(glGetUniformLocation(g.mesh_prog, "skin"), 1);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_BUFFER, g.skin_tex);
    glActiveTexture(GL_TEXTURE0);
    // a mesh placed by `place` (row vectors: GL's column-major upload of it is the transpose the
    // shader's column vectors need), range by range with its material's texture
    auto draw_mesh = [&](const assets::Preview *p, const Mat16 &place, bool skinned) {
        auto it = g.meshes.find(p);
        if (!p || it == g.meshes.end())
            return;
        glUniform1i(u_skinned, skinned);
        float m[16];
        for (int k = 0; k < 16; k++)
            m[k] = float(place[std::size_t(k)]);
        glUniformMatrix4fv(u_model, 1, GL_FALSE, m);
        glBindVertexArray(it->second.vao);
        for (const assets::PreviewRange &r : p->ranges) {
            GLuint tex = 0;
            bool cut = false;
            if (textured && r.material >= 0) {
                const assets::PreviewMaterial &mt = p->materials[std::size_t(r.material)];
                if (auto t = g.texture_of.find(mt.texture); t != g.texture_of.end())
                    tex = t->second;
                cut = (mt.flags & 0x8) || (mt.flags & 0x7);   // alpha_test, or a blend mode
            }
            glBindTexture(GL_TEXTURE_2D, tex);
            glUniform1i(u_textured, tex != 0);
            glUniform1i(u_alpha, cut);
            glDrawElements(GL_TRIANGLES, GLsizei(r.count), GL_UNSIGNED_INT,
                           reinterpret_cast<void *>(std::uintptr_t(r.first) * 4));
        }
    };
    const Mat16 identity = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    draw_mesh(g.mesh.get(), identity, g.skinned);
    for (const ViewAttachment &a : g.attachments)
        if (a.node < 0)
            draw_mesh(a.mesh.get(), a.local, false);
        else if (std::size_t(a.node) < g.nodes.size())
            draw_mesh(a.mesh.get(), mul(a.local, g.nodes[std::size_t(a.node)].rest), false);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_BUFFER, 0);
    glActiveTexture(GL_TEXTURE0);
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
