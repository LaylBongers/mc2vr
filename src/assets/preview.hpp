// A Model as something to look at (the editor's viewport, docs/editor.md): one LOD set's triangles
// in model space with normals and UVs, in ranges of one material (and one mesh slot at one node),
// and the rest skeleton (HIER). Rigid meshes ride the SEGM node of
// their slot (vertices in that node's space, placed by its rest matrix); SKIN meshes are in model
// space already (docs/reverse_engineering/asset_pipeline.md). Every vertex keeps what it is bound to
// (its node, or a SKIN mesh's palette bones and weights), so a posed skeleton can move it
// (animation.hpp). Read-only, no GL.
#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "assets/model.hpp"

namespace mc2vr::assets {

struct PreviewNode {
    std::uint32_t hash = 0;
    int parent = -1;
    std::array<double, 16> rest{};       // model-space rest, row-vector 4x4 (translation in row 3)
    std::array<double, 16> local{};      // HIER local (parent-relative)
    std::array<double, 16> inv_bind{};   // HIER inverse bind (the skinning palette's left factor)
};

// What a vertex is bound to: a node and the matrix taking a model-space rest vertex into that
// node's space. A SKIN palette bone: the node's inverse bind (palette = inverse bind x node matrix,
// as the engine builds it); a rigid mesh's node: the inverse of the node's rest (the mesh rides
// the node); node -1: nothing (the vertex stays where it is).
struct PreviewBind {
    int node = -1;
    std::array<double, 16> bind{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
};

// A material as the preview draws it (MTRL; docs/reverse_engineering/asset_pipeline.md).
struct PreviewMaterial {
    std::uint32_t name = 0;
    std::uint32_t texture = 0;   // the first (diffuse) texture's name hash, 0 = none
    std::uint16_t flags = 0;     // the serialized flag word (MATERIAL_FLAGS: alpha_test 0x8, ...)
};

// A run of triangles drawn alike: one PRMT draw range of one mesh slot drawn at one node.
struct PreviewRange {
    std::uint32_t first = 0, count = 0;   // in `indices` (count: a multiple of 3)
    int material = -1;                    // index in `materials`, -1 = none (out of range)
    int slot = -1;                        // the GEOM mesh slot
    int node = -1;                        // the SEGM node it is drawn at (-1: a slot no SEGM entry names)
};

struct Preview {
    std::vector<float> positions;          // xyz per vertex, model space (m)
    std::vector<float> normals;            // xyz per vertex, unit
    std::vector<float> uvs;                // uv per vertex (TEXCOORD0, D3D: v down; 0 where none)
    std::vector<std::uint16_t> joints;     // 4 per vertex: indices in `binds`
    std::vector<float> weights;            // 4 per vertex, summing to 1
    std::vector<PreviewBind> binds;
    std::vector<std::uint32_t> indices;    // triangles, front-wound
    std::vector<PreviewRange> ranges;      // cover `indices` in order
    std::vector<PreviewMaterial> materials;   // the base file's MTRL, in order
    std::vector<PreviewNode> nodes;        // HIER order
    std::array<double, 6> bbox{};          // of the vertices (else of the nodes): min xyz, max xyz
    int skipped_slots = 0;                 // mesh slots whose vertex layout isn't decoded
};

// The Model's nodes (HIER order): hash, parent, model-space rest, local, inverse bind.
std::vector<PreviewNode> preview_nodes(const Model &m);

// The triangles drawn in the LOD sets of `lod_mask` (SEGM bit n = LOD set n; 1 = LOD0): each
// SEGM entry's slot at its node (a slot drawn at several nodes, e.g. wheels, appears at each), and
// every node. `split`: a split Model's GEOM-only files (Q2..Q0, WadReader::find_files), whose
// meshes fill the rest of the slot table (docs/reverse_engineering/model_hier.md "Quality split").
Preview preview(const Model &m, std::uint8_t lod_mask = 1, const std::vector<Model> &split = {});

}  // namespace mc2vr::assets
