// Hardpoints appended to a stock model's node list (HIER): a model asset's new `[nodes.<name>]` keys
// (docs/reverse_engineering/model_hier.md "Rules for the toolset"). Row-vector 4x4
// matrices (world = local x parent's world, translation in row 3), as HIER stores them.
#pragma once

#include <array>
#include <string>
#include <vector>

#include "assets/model.hpp"

namespace mc2vr::assets::rigs {

struct RigError : Error {
    using Error::Error;
};

using Mat = std::array<double, 16>;

// Each node's model-space rest matrix from the HIER locals (parents precede children).
std::vector<Mat> rest_world(const std::vector<HierNode> &nodes);

// A hardpoint (a flag-0 node): its engine name and spec (`parent` a name or 8 hex digits, `offset` m, `rotation` XYZ
// Euler degrees; model axes).
struct Hardpoint {
    std::string name;
    std::string parent;
    std::array<double, 3> offset{0, 0, 0};
    std::array<double, 3> rotation{0, 0, 0};
};

// A hardpoint's model-space rest: the rotation in model axes at the parent's rest origin plus the
// offset (what append_hardpoints stores; the editor moves a hardpoint's preview with it).
Mat hardpoint_rest(const Mat &parent_rest, const Hardpoint &hp);

// Appends each hardpoint: flag 0, parent-relative local, inverse bind = inverse of its model-space
// rest, bbox +-0.01, linked at the end of its parent's child chain; INFO node_count updated.
void append_hardpoints(Model &model, const std::vector<Hardpoint> &hardpoints);

}  // namespace mc2vr::assets::rigs
