#include "assets/gltf.hpp"

#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>

namespace mc2vr::assets::gltf {

using py::Num;

namespace {

constexpr long long MODE_TRIANGLES = 4;

Num jnum(const json::Value &v)
{
    if (v.kind == json::Value::Kind::Int)
        return Num::integer(v.i);
    if (v.kind == json::Value::Kind::Bool)
        return Num::integer(v.b);
    return Num(v.number());
}

using Mat4 = std::array<std::array<Num, 4>, 4>;
using Mat3 = std::array<std::array<Num, 3>, 3>;

Mat4 mat_mul(const Mat4 &a, const Mat4 &b)
{
    Mat4 out;
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) {
            std::array<Num, 4> t;
            for (int k = 0; k < 4; k++)
                t[k] = a[i][k] * b[k][j];
            out[i][j] = py::sum(t);
        }
    return out;
}

Mat4 node_matrix(const json::Value &n)
{
    Mat4 out;
    if (const json::Value *m = n.get("matrix")) {   // column-major
        for (int r = 0; r < 4; r++)
            for (int c = 0; c < 4; c++)
                out[r][c] = jnum((*m)[std::size_t(c * 4 + r)]);
        return out;
    }
    auto vec = [&](const char *key, std::initializer_list<long long> def) {
        std::vector<Num> v;
        if (const json::Value *x = n.get(key)) {
            for (const json::Value &e : x->arr)
                v.push_back(jnum(e));
        } else {
            for (long long d : def)
                v.push_back(Num::integer(d));
        }
        return v;
    };
    std::vector<Num> t = vec("translation", {0, 0, 0}), q = vec("rotation", {0, 0, 0, 1}), s = vec("scale", {1, 1, 1});
    if (t.size() != 3 || q.size() != 4 || s.size() != 3)
        throw ValueError("glTF node: translation / rotation / scale size");
    const Num x = q[0], y = q[1], z = q[2], w = q[3];
    const Num one = Num::integer(1), two = Num::integer(2);
    Mat3 r = {{{one - two * (y * y + z * z), two * (x * y - z * w), two * (x * z + y * w)},
               {two * (x * y + z * w), one - two * (x * x + z * z), two * (y * z - x * w)},
               {two * (x * z - y * w), two * (y * z + x * w), one - two * (x * x + y * y)}}};
    for (int i = 0; i < 3; i++)
        out[i] = {r[i][0] * s[0], r[i][1] * s[1], r[i][2] * s[2], t[i]};
    out[3] = {Num::integer(0), Num::integer(0), Num::integer(0), Num::integer(1)};
    return out;
}

Num det3(const Mat4 &m)
{
    return (m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0])) +
           m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
}

// Inverse transpose of the upper 3x3 up to a positive factor: the cofactor matrix, negated for a
// mirroring transform. Normals are renormalized.
Mat3 normal_matrix(const Mat4 &m)
{
    Mat3 c;
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++)
            c[i][j] = m[(i + 1) % 3][(j + 1) % 3] * m[(i + 2) % 3][(j + 2) % 3] -
                      m[(i + 1) % 3][(j + 2) % 3] * m[(i + 2) % 3][(j + 1) % 3];
    Num sign = det3(m).d() < 0 ? Num(-1.0) : Num(1.0);
    for (auto &row : c)
        for (auto &x : row)
            x = sign * x;
    return c;
}

int width(const std::string &type)
{
    if (type == "SCALAR") return 1;
    if (type == "VEC2") return 2;
    if (type == "VEC3") return 3;
    if (type == "VEC4") return 4;
    if (type == "MAT4") return 16;
    throw ValueError("glTF accessor type " + type);
}

}  // namespace

Glb::Glb(const std::string &path) : path_(path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
        throw Error("cannot open " + path);
    Bytes data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (data.size() < 12 || std::memcmp(data.data(), "glTF", 4) != 0 || rd_u32(&data[4]) != 2)
        throw ValueError(path + ": not a glTF 2.0 binary");
    std::size_t length = std::min<std::size_t>(rd_u32(&data[8]), data.size());
    std::size_t pos = 12;
    bool have_json = false;
    while (pos < length) {
        if (pos + 8 > data.size())
            throw ValueError(path + ": truncated chunk");
        std::uint32_t size = rd_u32(&data[pos]);
        std::size_t end = std::min<std::size_t>(pos + 8 + size, data.size());
        if (std::memcmp(&data[pos + 4], "JSON", 4) == 0) {
            json_ = json::parse(std::string_view(reinterpret_cast<const char *>(&data[pos + 8]), end - pos - 8));
            have_json = true;
        } else if (std::memcmp(&data[pos + 4], "BIN\0", 4) == 0) {
            bin_.assign(data.begin() + std::ptrdiff_t(pos + 8), data.begin() + std::ptrdiff_t(end));
        }
        pos += 8 + size;
    }
    if (!have_json)
        throw ValueError(path + ": no JSON chunk");
}

std::vector<std::vector<Num>> Glb::accessor(std::size_t i) const
{
    const json::Value &a = json_["accessors"][i];
    if (a.has("sparse"))
        throw ValueError(path_ + ": sparse accessors are not supported");
    std::size_t n = std::size_t(a["count"].integer());
    int w = width(a["type"].str());
    long long ct = a["componentType"].integer();
    int csize;
    switch (ct) {
    case 5120: case 5121: csize = 1; break;
    case 5122: case 5123: csize = 2; break;
    case 5125: case 5126: csize = 4; break;
    default: throw ValueError(path_ + ": componentType " + std::to_string(ct));
    }
    if (!a.has("bufferView"))
        return std::vector<std::vector<Num>>(n, std::vector<Num>(std::size_t(w), Num::integer(0)));
    const json::Value &bv = json_["bufferViews"][std::size_t(a["bufferView"].integer())];
    if (const json::Value *b = bv.get("buffer"); b && b->integer() != 0)
        throw ValueError(path_ + ": external buffers are not supported");
    std::size_t base = std::size_t((bv.has("byteOffset") ? bv["byteOffset"].integer() : 0) +
                                   (a.has("byteOffset") ? a["byteOffset"].integer() : 0));
    std::size_t elem = std::size_t(csize * w);
    std::size_t stride = bv.has("byteStride") ? std::size_t(bv["byteStride"].integer()) : elem;
    bool normalized = false;
    if (const json::Value *nv = a.get("normalized"))
        normalized = nv->kind == json::Value::Kind::Bool ? nv->b : nv->number() != 0;
    std::vector<std::vector<Num>> out(n);
    for (std::size_t k = 0; k < n; k++) {
        std::size_t off = base + stride * k;
        if (off + elem > bin_.size())
            throw ValueError(path_ + ": accessor past the buffer");
        const std::uint8_t *p = bin_.data() + off;
        out[k].resize(std::size_t(w));
        for (int c = 0; c < w; c++) {
            const std::uint8_t *q = p + c * csize;
            Num v;
            switch (ct) {
            case 5120: v = Num::integer(std::int8_t(q[0])); break;
            case 5121: v = Num::integer(q[0]); break;
            case 5122: v = Num::integer(rd_i16(q)); break;
            case 5123: v = Num::integer(rd_u16(q)); break;
            case 5125: v = Num::integer(rd_u32(q)); break;
            default: v = Num(double(rd_f32(q))); break;
            }
            if (normalized) {
                double lim;
                switch (ct) {
                case 5120: lim = 127; break;
                case 5121: lim = 255; break;
                case 5122: lim = 32767; break;
                case 5123: lim = 65535; break;
                default: throw ValueError(path_ + ": normalized accessor of componentType " + std::to_string(ct));
                }
                double x = v.d() / lim;
                v = Num(x < -1.0 ? -1.0 : x);
            }
            out[k][std::size_t(c)] = v;
        }
    }
    return out;
}

std::vector<Primitive> Glb::primitives() const
{
    const json::Value &j = json_;
    std::size_t scene_index = j.has("scene") ? std::size_t(j["scene"].integer()) : 0;
    const json::Value &scene = j["scenes"][scene_index];
    std::vector<Primitive> out;
    struct Walk {
        const Glb &g;
        std::vector<Primitive> &out;
        void operator()(std::size_t ni, const Mat4 &parent) const
        {
            const json::Value &node = g.json_["nodes"][ni];
            Mat4 m = mat_mul(parent, node_matrix(node));
            if (const json::Value *mesh = node.get("mesh")) {
                auto prims = g.mesh(std::size_t(mesh->integer()), m);
                for (auto &p : prims)
                    out.push_back(std::move(p));
            }
            if (const json::Value *kids = node.get("children"))
                for (const json::Value &c : kids->arr)
                    (*this)(std::size_t(c.integer()), m);
        }
    };
    Mat4 ident;
    for (int i = 0; i < 4; i++)
        for (int k = 0; k < 4; k++)
            ident[i][k] = Num(i == k ? 1.0 : 0.0);
    if (const json::Value *nodes = scene.get("nodes"))
        for (const json::Value &ni : nodes->arr)
            Walk{*this, out}(std::size_t(ni.integer()), ident);
    return out;
}

std::vector<Primitive> Glb::mesh(std::size_t mi, const Mat4 &m) const
{
    const json::Value &j = json_;
    const json::Value &mesh = j["meshes"][mi];
    std::string mesh_name = mesh.has("name") ? mesh["name"].str() : "mesh" + std::to_string(mi);
    Mat3 nm = normal_matrix(m);
    bool flip = det3(m).d() < 0;
    std::vector<Primitive> prims;
    for (const json::Value &p : mesh["primitives"].arr) {
        if ((p.has("mode") ? p["mode"].integer() : MODE_TRIANGLES) != MODE_TRIANGLES)
            throw ValueError(path_ + ": mesh " + mesh_name + ": only triangle primitives are supported");
        const json::Value &at = p["attributes"];
        for (const char *need : {"POSITION", "NORMAL", "TEXCOORD_0"})
            if (!at.has(need))
                throw ValueError(path_ + ": mesh " + mesh_name + ": no " + need);
        Primitive prim;
        prim.mesh = mesh_name;
        for (const auto &v : accessor(std::size_t(at["POSITION"].integer()))) {
            Vec3 pos;
            for (int r = 0; r < 3; r++) {
                std::array<Num, 3> t;
                for (int c = 0; c < 3; c++)
                    t[c] = m[r][c] * v[std::size_t(c)];
                pos[r] = (py::sum(t) + m[r][3]).d();
            }
            prim.positions.push_back(pos);
        }
        for (const auto &v : accessor(std::size_t(at["NORMAL"].integer()))) {
            std::array<Num, 3> t;
            for (int r = 0; r < 3; r++) {
                std::array<Num, 3> u;
                for (int c = 0; c < 3; c++)
                    u[c] = nm[r][c] * v[std::size_t(c)];
                t[r] = py::sum(u);
            }
            std::array<Num, 3> sq;
            for (int k = 0; k < 3; k++)
                sq[k] = t[k] * t[k];
            double l = std::sqrt(py::sum(sq).d());
            if (l == 0.0)
                l = 1.0;
            prim.normals.push_back({t[0].d() / l, t[1].d() / l, t[2].d() / l});
        }
        for (const auto &v : accessor(std::size_t(at["TEXCOORD_0"].integer()))) {
            if (v.size() < 2)
                throw ValueError(path_ + ": TEXCOORD_0 not a VEC2");
            prim.uvs.push_back({v[0].d(), v[1].d()});
        }
        std::vector<long long> idx;
        if (p.has("indices")) {
            for (const auto &v : accessor(std::size_t(p["indices"].integer())))
                idx.push_back(v[0].is_int ? v[0].i : (long long)v[0].f);
        } else {
            for (std::size_t k = 0; k < prim.positions.size(); k++)
                idx.push_back((long long)k);
        }
        for (std::size_t k = 0; k + 2 < idx.size(); k += 3) {
            if (flip)   // a mirroring transform turns the winding over
                prim.triangles.push_back({idx[k], idx[k + 2], idx[k + 1]});
            else
                prim.triangles.push_back({idx[k], idx[k + 1], idx[k + 2]});
        }
        if (p.has("material")) {
            std::size_t mi2 = std::size_t(p["material"].integer());
            const json::Value &mat = j["materials"][mi2];
            prim.material = mat.has("name") ? mat["name"].str() : "material" + std::to_string(mi2);
        }
        prims.push_back(std::move(prim));
    }
    return prims;
}

}  // namespace mc2vr::assets::gltf
