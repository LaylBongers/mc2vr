// A Model as something to look at (the editor's viewport, docs/editor.md): one LOD set's triangles
// in model space with normals, and the rest skeleton (HIER). Rigid meshes ride the SEGM node of
// their slot (vertices in that node's space, placed by its rest matrix); SKIN meshes are in model
// space already (docs/reverse_engineering/asset_pipeline.md). Read-only, no GL.
#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "assets/model.hpp"

namespace mc2vr::assets {

struct PreviewNode {
    std::uint32_t hash = 0;
    int parent = -1;
    std::array<double, 16> rest{};   // model-space rest, row-vector 4x4 (translation in row 3)
};

struct Preview {
    std::vector<float> positions;          // xyz per vertex, model space (m)
    std::vector<float> normals;            // xyz per vertex, unit
    std::vector<std::uint32_t> indices;    // triangles, front-wound
    std::vector<PreviewNode> nodes;        // HIER order
    std::array<double, 6> bbox{};          // of the vertices (else of the nodes): min xyz, max xyz
    int skipped_slots = 0;                 // mesh slots whose vertex layout isn't decoded
};

// The triangles of every mesh slot drawn in the LOD sets of `lod_mask` (SEGM bit n = LOD set n;
// 1 = LOD0), and every node.
Preview preview(const Model &m, std::uint8_t lod_mask = 1);

}  // namespace mc2vr::assets
