// Which materials of a character model draw only its head (heads.py; docs/head_hiding.md): every
// draw range classified head / seam / body by what it hangs on (rigid meshes) or its vertices'
// bone weights (SKIN meshes). Used by the model override's head-hiding check and suggest-head.
#pragma once

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "assets/model.hpp"

namespace mc2vr::assets::heads {

struct Range {
    int slot = 0;
    std::string kind;                    // "rigid" / "skin"
    int lod = 0;                         // SEGM LOD mask of the slot
    std::uint32_t material = 0;          // MTRL index
    std::string cls;                     // "head" / "seam" / "body"
    std::optional<std::array<int, 3>> counts;          // skin: vertices head / seam / body
    std::optional<std::pair<double, double>> y;        // skin: min / max height (m)
};

// Every draw range of the model, in GEOM order (ValueError / FormatError on unexpected data).
std::vector<Range> classify(const Model &model);

struct Suggestion {
    std::vector<std::uint32_t> head_only, shared;   // material name hashes, MTRL order
    std::vector<Range> ranges;
};
Suggestion suggest(const Model &model);

// The suggest-head text: the ranges, the shared materials, models/<name>.toml's content.
std::string report(const Model &model, const std::string &name);

}  // namespace mc2vr::assets::heads
