// Records appended to a stock model's node list (HIER): a model asset's new `[nodes.<name>]` keys
// (rigs.py; docs/reverse_engineering/model_hier.md "Rules for the toolset"). Row-vector 4x4
// matrices (world = local x parent's world, translation in row 3), as HIER stores them.
#pragma once

#include <array>
#include <string>
#include <vector>

#include "assets/model.hpp"
#include "assets/pynum.hpp"

namespace mc2vr::assets::rigs {

struct RigError : Error {
    using Error::Error;
};

using Mat = std::array<py::Num, 16>;

// Each node's model-space rest matrix from the HIER locals (parents precede children).
std::vector<Mat> rest_world(const std::vector<HierNode> &nodes);

// A record: its engine name and spec (`parent` a name or 8 hex digits, `offset` m, `rotation` XYZ
// Euler degrees; model axes).
struct Record {
    std::string name;
    std::string parent;
    std::array<double, 3> offset{0, 0, 0};
    std::array<double, 3> rotation{0, 0, 0};
};

// Appends each record: flag 0, parent-relative local, inverse bind = inverse of its model-space
// rest, bbox +-0.01, linked at the end of its parent's child chain; INFO node_count updated.
void append_records(Model &model, const std::vector<Record> &records);

}  // namespace mc2vr::assets::rigs
