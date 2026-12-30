// Triangle meshes to the engine's rigid Model: triangle strips, the stride-20 vertex layout, AREA,
// PRMT and the one-node Model around them (docs/mod_assets.md "Layout").
#pragma once

#include <array>
#include <string>
#include <vector>

#include "assets/model.hpp"

namespace mc2vr::assets {

using Tri = std::array<long long, 3>;

// The front-wound, non-degenerate triangles of a strip index list.
std::vector<Tri> strip_triangles(const std::vector<long long> &idx);
// Greedy strips over a triangle list (each triangle exactly once, winding kept).
std::vector<std::vector<long long>> stripify(const std::vector<Tri> &tris);
// One index list, strips joined with degenerate triangles, each strip on an even position.
std::vector<long long> join_strips(const std::vector<std::vector<long long>> &strips);
// stripify + join, checked to decode to exactly the source triangles (Error otherwise).
std::vector<long long> triangles_to_strip(const std::vector<Tri> &tris);

// Engine-space vertices (position, uv, unit normal) and front-wound triangles, grouped by material.
struct RigidVertex {
    std::array<double, 3> pos;
    std::array<double, 2> uv;
    std::array<double, 3> normal;
};
struct RigidPart {
    std::uint32_t material = 0;   // 0-based index into build_model's materials list
    std::vector<Tri> tris;
};
struct RigidMesh {
    std::vector<RigidVertex> verts;
    std::vector<RigidPart> parts;
    RigidMesh scaled(double s) const;
};

// A Model laid out as the stock one-node props without collision; `materials` are serialized
// PgMaterials (each RigidPart::material indexes into it). Returns the model (name hash: hash_of(name)).
Model build_model(const std::string &name, const RigidMesh &mesh, const std::vector<Bytes> &materials);

// Sanity of one of our models: index range, strip winding vs the vertex normals, AREA, bbox.
struct GeometryCheck {
    std::size_t verts = 0, indices = 0, triangles = 0, front_facing = 0, ranges = 0;
    std::array<double, 6> bbox{};
    std::string str() const;   // one line for `verify`
};
GeometryCheck check_geometry(const Model &m);

}  // namespace mc2vr::assets
