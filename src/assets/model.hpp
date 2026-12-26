// The typed Model (ModelResource_Load and its chunk readers): INFO, HIER, MTRL, SEGM, GEOM {INFO,
// INDX, MESH {INFO, PRMG {INFO, STRM, AREA, IBUF, PRMT}}}; unknown chunks (PHY2, STAM, BSHP, MIXR,
// SKIN/TINY meshes, blend-shape chunks) kept raw in their place, so a stock Model re-serializes
// byte-identically. formats.py; docs/reverse_engineering/asset_pipeline.md.
//
// Floats are carried as double (exact for the values read) and packed as float32 on write, as the
// reference does: values computed in double (rigs.cpp) are rounded only once.
#pragma once

#include <array>
#include <optional>
#include <string>
#include <vector>

#include "assets/ucfx.hpp"
#include "assets/value.hpp"

namespace mc2vr::assets {

// Model INFO, 0x48 bytes (Model_ReadInfoChunk).
struct ModelInfo {
    std::uint32_t version = 0;               // 0x39 in every model seen
    std::array<double, 6> bbox{};            // min xyz, max xyz
    std::uint32_t flags = 0;                 // 0x290 props/cells, 0x90 vehicles, 0xb0 boats
    std::uint32_t node_count = 0, material_count = 0, segm_count = 0, slot_count = 0, u30 = 0, lod_set_count = 0;
    double f38 = 0, f3c = 0;                 // 30.0 / 5.0 props, 20.0 / 5.0 vehicles
    std::uint32_t u40 = 0;
    std::array<std::uint8_t, 4> lod_masks{};
    static constexpr std::size_t SIZE = 0x48;
    static ModelInfo read(Reader &r);
    void write(Writer &w) const;
};

// HIER entry, 0xb0 bytes (Model_ReadHierChunk).
struct HierNode {
    std::uint32_t hash = 0;
    std::int16_t flag = 0, first_child = -1, parent = -1, next_sibling = -1;
    std::uint32_t pad = 0;
    std::array<double, 16> local{};     // row-vector 4x4, translation in row 3
    std::array<double, 16> inv_bind{};
    std::array<double, 8> bbox{};       // min xyz 1, max xyz 1
    static constexpr std::size_t SIZE = 0xb0;
    static HierNode read(Reader &r);
    void write(Writer &w) const;
};

struct Segm {
    std::uint16_t node = 0;
    std::uint8_t slot = 0, lod_mask = 0;
};

// The serialized PgMaterial flag word (u16) as names: (name, field mask, value). Meanings and
// evidence: formats.py MATERIAL_FLAGS, docs/reverse_engineering/asset_pipeline.md "Material flags".
struct MaterialFlag {
    const char *name;
    std::uint16_t mask, value;
};
extern const std::vector<MaterialFlag> MATERIAL_FLAGS;
const MaterialFlag *material_flag(std::string_view name);
inline constexpr std::uint16_t FIRST_PERSON_HIDDEN = 0x1000;

// The flag word as an asset file's `flags` list: a name per named field value, then the remaining
// bits as one integer (canonical: material_flags_word inverts it).
Value material_flags_names(std::uint32_t word);
// An asset file's `flags` (a list of names and integers) as the flag word; ValueError unless the
// list is canonical, as `materials` prints it.
std::uint16_t material_flags_word(const Value &flags);

// One serialized PgMaterial (PgMaterial_Read); variable length (texture count).
struct Material {
    std::uint32_t name = 0;
    std::array<double, 12> colours{};        // 4 RGB: diffuse, specular, ambient, emissive
    std::array<std::uint32_t, 4> scalars{};  // raw words: opacity, specular power, reflection weight, IOR
    std::array<double, 4> v40{};
    std::array<double, 5> uv{};
    std::uint16_t flags = 0;
    std::vector<std::uint32_t> textures;
    std::uint32_t shader = 0, surface = 0;
    static Material read(Reader &r);
    void write(Writer &w) const;
    Bytes pack() const;
};

// PRMG INFO, 0x3c bytes (MeshSubmesh_LoadPrmg).
struct PrmgInfo {
    std::uint32_t range_count = 0, merged_count = 0, blend_shape_count = 0;
    std::uint32_t vs_key0 = 0, vs_key1 = 0;   // vertex-shader keys (table 0x0197ca40)
    std::array<double, 4> sphere{};
    std::array<double, 6> bbox{};
    static constexpr std::size_t SIZE = 0x3c;
    static PrmgInfo read(Reader &r);
    void write(Writer &w) const;
};

// PRMT entry, 0x10 bytes: one DrawIndexedPrimitive (triangle strip).
struct PrimRange {
    std::uint32_t material = 0, start_index = 0;
    std::uint16_t prim_count = 0, min_index = 0, max_index = 0, vertex_count = 0;
    static PrimRange read(Reader &r);
    void write(Writer &w) const;
};

// D3DVERTEXELEMENT9.
struct VertexElement {
    std::uint16_t stream = 0, offset = 0;
    std::uint8_t type = 0, method = 0, usage = 0, usage_index = 0;
};

// STRM {info {element count incl. END, stride, vertex count}, decl, data}.
struct Stream {
    std::vector<std::string> kid_tags;
    std::uint32_t n_elems = 0, stride = 0, count = 0;
    std::vector<VertexElement> decl;
    Bytes data;
    static Stream read(const Chunk &c);
    Chunk chunk() const;
};

// Counted buffer: AREA (n strip triangles, a half-float area each) / IBUF (n u16 indices).
struct CountedData {
    std::uint32_t n = 0;
    Bytes data;
};

// A rigid sub-mesh: INFO, STRM, AREA, IBUF, PRMT (+ blend-shape chunks kept raw), in file order.
struct Prmg {
    struct Item {
        std::string tag;              // INFO / STRM / AREA / IBUF / PRMT: typed; else raw
        std::optional<Chunk> raw;
    };
    std::vector<Item> items;
    PrmgInfo info;
    Stream stream;
    CountedData area, ibuf;
    std::vector<PrimRange> ranges, merged;
    static Prmg read(const Chunk &c);
    Chunk chunk() const;
};

// MESH {INFO (sub-mesh count), PRMG...}; other children kept raw.
struct Mesh {
    struct Item {
        std::string tag;
        std::optional<Prmg> prmg;
        std::optional<Chunk> raw;
    };
    std::vector<Item> items;
    std::vector<const Prmg *> prmgs() const;
    std::vector<Prmg *> prmgs();
    static Mesh read(const Chunk &c);
    Chunk chunk() const;
};

// A Model file. `items` keeps the top-level order; INFO / HIER / MTRL / SEGM / GEOM are typed,
// everything else raw. GEOM's children likewise (`geom_items`: INFO, INDX typed, MESH typed, SKIN
// and others raw).
struct Model {
    struct Item {
        std::string tag;
        std::optional<Chunk> raw;   // unset for the typed chunks
    };
    struct GeomItem {
        std::string tag;
        std::optional<Mesh> mesh;   // MESH
        std::optional<Chunk> raw;   // SKIN, TINY, ...
    };
    std::vector<Item> items;
    ModelInfo info;
    std::vector<HierNode> nodes;
    std::vector<Material> materials;
    std::vector<Segm> segm;
    std::vector<GeomItem> geom_items;
    std::vector<std::uint16_t> slots;   // GEOM INDX

    static Model read(const Bytes &data);
    std::vector<const Mesh *> meshes() const;
    std::vector<Chunk> chunks() const;
    Bytes serialize() const { return ucfx_write(chunks()); }
};

}  // namespace mc2vr::assets
