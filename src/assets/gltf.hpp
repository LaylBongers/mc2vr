// A minimal glTF 2.0 binary (.glb) reader: the triangle meshes of the default scene with their node
// transforms applied (gltf.py). Reads POSITION, NORMAL, TEXCOORD_0, the indices and the material
// names; positions and normals in glTF's own axes (+Y up), the caller maps them to the engine's.
#pragma once

#include <array>
#include <optional>
#include <string>
#include <vector>

#include "assets/common.hpp"
#include "assets/json.hpp"
#include "assets/pynum.hpp"

namespace mc2vr::assets::gltf {

using Vec3 = std::array<double, 3>;
using Vec2 = std::array<double, 2>;

// One primitive in world space; triangles wound counter-clockwise seen from the front.
struct Primitive {
    std::string mesh;
    std::optional<std::string> material;   // nullopt: the primitive has none
    std::vector<Vec3> positions, normals;
    std::vector<Vec2> uvs;
    std::vector<std::array<long long, 3>> triangles;
};

class Glb {
public:
    explicit Glb(const std::string &path);
    // Every triangle primitive of the default scene's mesh nodes, in world space.
    std::vector<Primitive> primitives() const;
    const json::Value &json() const { return json_; }

private:
    using Mat4 = std::array<std::array<py::Num, 4>, 4>;
    std::vector<std::vector<py::Num>> accessor(std::size_t i) const;
    std::vector<Primitive> mesh(std::size_t mi, const Mat4 &m) const;
    std::string path_;
    json::Value json_;
    Bytes bin_;
};

}  // namespace mc2vr::assets::gltf
