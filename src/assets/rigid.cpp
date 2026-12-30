#include "assets/rigid.hpp"
#include "assets/toml_writer.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <unordered_set>

namespace mc2vr::assets {

namespace {

// Vertex layout and shader keys of the W8's PgDiffFP sub-meshes: stride 20, position FLOAT16_4
// (w 1), texcoord FLOAT16_2, normal FLOAT16_4 (w 1); no tangent (no normal map).
const std::vector<VertexElement> DECL_PNT20 = {
    {0, 0, 16, 0, 0, 0}, {0, 8, 15, 0, 5, 0}, {0, 12, 16, 0, 3, 0}, {255, 0, 17, 0, 0, 0}};
constexpr std::uint32_t VS_KEYS_PNT20[2] = {0x35957B11, 0xA9EA4CF7};

using V3 = std::array<double, 3>;
V3 cross(const V3 &a, const V3 &b)
{
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
V3 sub(const V3 &a, const V3 &b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }

double sum_sq(const V3 &v)
{
    return v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
}

bool degenerate(const Tri &t) { return t[0] == t[1] || t[1] == t[2] || t[0] == t[2]; }

// A triangle's rotation starting at its smallest index (same winding).
Tri canon(const Tri &t)
{
    int k = 0;
    for (int i = 1; i < 3; i++)
        if (t[i] < t[k])
            k = i;
    return {t[k], t[(k + 1) % 3], t[(k + 2) % 3]};
}

}  // namespace

std::vector<Tri> strip_triangles(const std::vector<long long> &idx)
{
    std::vector<Tri> out;
    for (std::size_t k = 0; k + 2 < idx.size(); k++) {
        long long a = idx[k], b = idx[k + 1], c = idx[k + 2];
        if (a == b || b == c || a == c)
            continue;
        out.push_back(k % 2 == 0 ? Tri{a, b, c} : Tri{b, a, c});
    }
    return out;
}

std::vector<std::vector<long long>> stripify(const std::vector<Tri> &in)
{
    std::vector<Tri> tris;
    for (const Tri &t : in)
        if (!degenerate(t))
            tris.push_back(t);
    using E = std::pair<long long, long long>;
    std::map<E, std::vector<std::pair<std::size_t, long long>>> edge;   // directed edge -> [(triangle, third)]
    for (std::size_t i = 0; i < tris.size(); i++) {
        auto [a, b, c] = tris[i];
        edge[{a, b}].push_back({i, c});
        edge[{b, c}].push_back({i, a});
        edge[{c, a}].push_back({i, b});
    }
    std::vector<bool> used(tris.size(), false);
    auto list = [&](const E &e) -> const std::vector<std::pair<std::size_t, long long>> * {
        auto it = edge.find(e);
        return it == edge.end() ? nullptr : &it->second;
    };
    auto neighbours = [&](std::size_t i) {
        auto [a, b, c] = tris[i];
        int n = 0;
        for (E e : {E{b, a}, E{c, b}, E{a, c}})
            if (auto *l = list(e))
                for (auto &[j, x] : *l)
                    n += !used[j];
        return n;
    };
    auto walk = [&](std::vector<long long> s, bool mark) {
        std::unordered_set<std::size_t> taken;
        while (true) {
            long long u = s[s.size() - 2], v = s[s.size() - 1];
            E e = (s.size() - 2) % 2 == 0 ? E{u, v} : E{v, u};
            const std::pair<std::size_t, long long> *nxt = nullptr;
            if (auto *l = list(e))
                for (auto &jx : *l)
                    if (!used[jx.first] && (mark || !taken.count(jx.first))) {
                        nxt = &jx;
                        break;
                    }
            if (!nxt)
                return s;
            if (mark)
                used[nxt->first] = true;
            else
                taken.insert(nxt->first);
            s.push_back(nxt->second);
        }
    };
    std::vector<std::size_t> order(tris.size());
    std::vector<int> key(tris.size());
    for (std::size_t i = 0; i < tris.size(); i++) {
        order[i] = i;
        key[i] = neighbours(i);
    }
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return key[a] < key[b]; });
    std::vector<std::vector<long long>> strips;
    for (std::size_t i : order) {
        if (used[i])
            continue;
        used[i] = true;
        auto [a, b, c] = tris[i];
        std::vector<long long> rots[3] = {{a, b, c}, {b, c, a}, {c, a, b}};
        std::size_t best = 0, best_len = 0;
        for (std::size_t r = 0; r < 3; r++) {
            std::size_t len = walk(rots[r], false).size();
            if (r == 0 || len > best_len) {
                best = r;
                best_len = len;
            }
        }
        strips.push_back(walk(rots[best], true));
    }
    return strips;
}

std::vector<long long> join_strips(const std::vector<std::vector<long long>> &strips)
{
    std::vector<long long> out;
    for (const auto &s : strips) {
        if (!out.empty()) {
            if (out.size() % 2)
                out.push_back(out.back());
            long long last = out.back();
            out.push_back(last);
            out.push_back(s[0]);
        }
        out.insert(out.end(), s.begin(), s.end());
    }
    return out;
}

std::vector<long long> triangles_to_strip(const std::vector<Tri> &tris)
{
    std::vector<long long> idx = join_strips(stripify(tris));
    std::vector<Tri> src, got;
    for (const Tri &t : tris)
        if (!degenerate(t))
            src.push_back(canon(t));
    for (const Tri &t : strip_triangles(idx))
        got.push_back(canon(t));
    std::sort(src.begin(), src.end());
    std::sort(got.begin(), got.end());
    if (src != got)
        throw Error("strip conversion lost or turned a triangle");
    return idx;
}

RigidMesh RigidMesh::scaled(double s) const
{
    RigidMesh out;
    out.parts = parts;
    out.verts.reserve(verts.size());
    for (const RigidVertex &v : verts)
        out.verts.push_back({{v.pos[0] * s, v.pos[1] * s, v.pos[2] * s}, v.uv, v.normal});
    return out;
}

Model build_model(const std::string &name, const RigidMesh &mesh, const std::vector<Bytes> &materials)
{
    std::uint32_t h = hash_of(name);
    const auto &verts = mesh.verts;
    if (materials.empty())
        throw ValueError(name + ": no materials");
    if (mesh.parts.empty())
        throw ValueError(name + ": no parts");
    if (verts.size() >= 0x10000)
        throw ValueError(name + ": " + std::to_string(verts.size()) + " vertices (u16 indices: at most 65535)");
    if (verts.empty())
        throw ValueError(name + ": no triangles");

    std::vector<Material> parsed_mats;
    parsed_mats.reserve(materials.size());
    for (const Bytes &mb : materials) {
        Reader r(mb);
        parsed_mats.push_back(Material::read(r));
        if (r.pos() != mb.size())
            throw Error(name + ": material bytes have trailing data");
    }

    Writer vdata;
    for (const RigidVertex &v : verts) {
        for (double x : {v.pos[0], v.pos[1], v.pos[2], 1.0, v.uv[0], v.uv[1], v.normal[0], v.normal[1], v.normal[2], 1.0})
            vdata.u16(half_from_double(x));
    }
    V3 mn = verts[0].pos, mx = verts[0].pos;
    for (const RigidVertex &v : verts)
        for (int k = 0; k < 3; k++) {
            if (v.pos[k] < mn[k]) mn[k] = v.pos[k];
            if (v.pos[k] > mx[k]) mx[k] = v.pos[k];
        }
    V3 centre;
    for (int k = 0; k < 3; k++)
        centre[k] = (mn[k] + mx[k]) / 2;
    double radius = std::sqrt(sum_sq(sub(mx, mn))) / 2;

    // Stripify each material part into its own PrimRange, concatenated directly in IBUF (matching
    // stock multi-range PRMGs: no inter-range degenerate join).
    std::vector<long long> idx;
    std::vector<PrimRange> ranges;
    ranges.reserve(mesh.parts.size());
    for (const RigidPart &part : mesh.parts) {
        if (part.material >= parsed_mats.size())
            throw ValueError(name + ": material index " + std::to_string(part.material) + " out of range");
        for (const Tri &t : part.tris)
            for (long long i : t)
                if (i < 0 || i >= (long long)verts.size())
                    throw ValueError(name + ": triangle index out of range");
        std::vector<long long> strip = triangles_to_strip(part.tris);
        if (strip.size() < 3)
            throw ValueError(name + ": no triangles");
        std::size_t start_index = idx.size();
        std::size_t prims = strip.size() - 2;
        if (prims > 0xFFFF || start_index + strip.size() > 0xFFFFFFFFu)
            throw ValueError(name + ": too many strip triangles for one range");
        std::set<long long> used(strip.begin(), strip.end());
        long long lo = *used.begin(), hi = *used.rbegin();
        idx.insert(idx.end(), strip.begin(), strip.end());
        PrimRange rng;
        rng.material = part.material;
        rng.start_index = std::uint32_t(start_index);
        rng.prim_count = std::uint16_t(prims);
        rng.min_index = std::uint16_t(lo);
        rng.max_index = std::uint16_t(hi);
        rng.vertex_count = std::uint16_t(hi - lo + 1);
        ranges.push_back(rng);
    }

    // AREA: one half-float per consecutive triple in IBUF (ibuf.size() - 2 entries, matching stock
    // multi-range PRMGs; 0 for degenerates).
    std::vector<V3> hp;
    hp.reserve(verts.size());
    for (const RigidVertex &v : verts)
        hp.push_back({half_round(v.pos[0]), half_round(v.pos[1]), half_round(v.pos[2])});
    std::size_t total_area = idx.size() - 2;
    Writer areas;
    for (std::size_t t = 0; t < total_area; t++) {
        long long a = idx[t], b = idx[t + 1], c = idx[t + 2];
        V3 cr = cross(sub(hp[std::size_t(b)], hp[std::size_t(a)]), sub(hp[std::size_t(c)], hp[std::size_t(a)]));
        double area = (a == b || b == c || a == c) ? 0.0 : 0.5 * std::sqrt(sum_sq(cr));
        areas.u16(half_from_double(area));
    }

    // Merged list feeds MeshBatch_EmitShadow (which checks each entry's cast_shadow bit) and its
    // first entry gates MeshBatch_EmitDepthPrepass (skip if blend/refraction/hidden: serialized
    // bits 0x0307). Reuse `ranges` directly (as stock unmerged PRMGs do) and place depth-prepass
    // ranges first in `merged` so blended materials don't suppress opaque parts' depth prepass.
    std::vector<PrimRange> merged = ranges;
    std::stable_partition(merged.begin(), merged.end(), [&](const PrimRange &r) {
        return (parsed_mats[r.material].flags & 0x0307u) == 0;
    });

    Prmg pg;
    pg.info.range_count = std::uint32_t(ranges.size());
    pg.info.merged_count = std::uint32_t(merged.size());
    pg.info.blend_shape_count = 0;
    pg.info.vs_key0 = VS_KEYS_PNT20[0];
    pg.info.vs_key1 = VS_KEYS_PNT20[1];
    pg.info.sphere = {centre[0], centre[1], centre[2], radius};
    pg.info.bbox = {mn[0], mn[1], mn[2], mx[0], mx[1], mx[2]};
    pg.stream.kid_tags = {"info", "decl", "data"};
    pg.stream.n_elems = std::uint32_t(DECL_PNT20.size());
    pg.stream.stride = 20;
    pg.stream.count = std::uint32_t(verts.size());
    pg.stream.decl = DECL_PNT20;
    pg.stream.data = std::move(vdata.out);
    pg.area = {std::uint32_t(total_area), std::move(areas.out)};
    Writer ib;
    for (long long i : idx)
        ib.u16(std::uint16_t(i));
    pg.ibuf = {std::uint32_t(idx.size()), std::move(ib.out)};
    pg.ranges = std::move(ranges);
    pg.merged = std::move(merged);
    pg.items = {{"INFO", {}}, {"STRM", {}}, {"AREA", {}}, {"IBUF", {}}, {"PRMT", {}}};
    Mesh m_mesh;
    m_mesh.items.push_back({"INFO", std::nullopt, std::nullopt});
    m_mesh.items.push_back({"PRMG", std::move(pg), std::nullopt});

    Model m;
    m.info.version = 0x39;
    m.info.bbox = {mn[0], mn[1], mn[2], mx[0], mx[1], mx[2]};
    m.info.flags = 0x290;
    m.info.node_count = 1;
    m.info.material_count = std::uint32_t(parsed_mats.size());
    m.info.segm_count = 1;
    m.info.slot_count = 1;
    m.info.u30 = 0;
    m.info.lod_set_count = 1;
    m.info.f38 = 30.0;
    m.info.f3c = 5.0;
    m.info.u40 = 0;
    m.info.lod_masks = {0, 0, 1, 0};
    HierNode node;
    node.hash = h;
    node.flag = 1;
    node.first_child = node.parent = node.next_sibling = -1;
    node.pad = 0;
    node.local = {1.0, 0.0, -0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0};
    for (int i = 0; i < 16; i++)
        node.inv_bind[std::size_t(i)] = i % 5 == 0 ? 1.0 : 0.0;
    node.bbox = {mn[0], mn[1], mn[2], 1.0, mx[0], mx[1], mx[2], 1.0};
    m.nodes = {node};
    m.materials = std::move(parsed_mats);
    m.segm = {Segm{0, 0, 1}};
    m.slots = {0};
    m.geom_items.push_back({"INFO", std::nullopt, std::nullopt});
    m.geom_items.push_back({"INDX", std::nullopt, std::nullopt});
    m.geom_items.push_back({"MESH", std::move(m_mesh), std::nullopt});
    m.items = {{"INFO", {}}, {"HIER", {}}, {"MTRL", {}}, {"SEGM", {}}, {"GEOM", {}}};
    return m;
}

std::string GeometryCheck::str() const
{
    std::string b;
    for (std::size_t i = 0; i < 6; i++)
        b += (i ? ", " : "") + toml_float(bbox[i]);
    return std::to_string(verts) + " verts, " + std::to_string(indices) + " indices, " + std::to_string(triangles) +
           " triangles (" + std::to_string(front_facing) + " front-facing)" +
           (ranges > 1 ? ", " + std::to_string(ranges) + " ranges" : "") + ", bbox [" + b + "]";
}

GeometryCheck check_geometry(const Model &m)
{
    auto meshes = m.meshes();
    if (meshes.empty() || meshes[0]->prmgs().empty())
        throw FormatError("no MESH / PRMG");
    const Prmg &pg = *meshes[0]->prmgs()[0];
    const Stream &st = pg.stream;
    if (st.count == 0 || pg.ranges.empty())
        throw FormatError("empty geometry");
    if (m.info.material_count != m.materials.size())
        throw FormatError("material count");
    if (pg.info.range_count != pg.ranges.size() || pg.info.merged_count != pg.merged.size())
        throw FormatError("PRMT count");
    std::vector<std::array<double, 10>> V(st.count);
    for (std::size_t i = 0; i < st.count; i++)
        for (int k = 0; k < 10; k++)
            V[i][std::size_t(k)] = half_to_double(rd_u16(&st.data[st.stride * i + 2 * std::size_t(k)]));
    std::vector<long long> I;
    I.reserve(pg.ibuf.n);
    for (std::uint32_t k = 0; k < pg.ibuf.n; k++)
        I.push_back(rd_u16(&pg.ibuf.data[2 * k]));
    if (I.size() < 3 || I.size() - 2 != pg.area.n)
        throw FormatError("prim count / AREA");

    std::size_t cursor = 0, total_tris = 0, front = 0;
    long long global_min = (long long)st.count, global_max = -1;
    for (const PrimRange &r : pg.ranges) {
        if (r.material >= m.materials.size())
            throw FormatError("material index out of range");
        std::size_t len = std::size_t(r.prim_count) + 2;
        if (r.prim_count == 0 || r.start_index != cursor || cursor + len > I.size())
            throw FormatError("range index slice");
        cursor += len;
        std::vector<long long> strip(I.begin() + std::ptrdiff_t(r.start_index),
                                     I.begin() + std::ptrdiff_t(r.start_index + len));
        long long mni = *std::min_element(strip.begin(), strip.end());
        long long mxi = *std::max_element(strip.begin(), strip.end());
        if (!(mni == r.min_index && mxi == r.max_index && mni >= 0 && mxi < (long long)st.count &&
              r.vertex_count == std::uint16_t(mxi - mni + 1)))
            throw FormatError("index range");
        global_min = std::min(global_min, mni);
        global_max = std::max(global_max, mxi);
        auto tris = strip_triangles(strip);
        total_tris += tris.size();
        for (const Tri &t : tris) {
            const auto &A = V[std::size_t(t[0])], &B = V[std::size_t(t[1])], &C = V[std::size_t(t[2])];
            V3 cr = cross(sub({B[0], B[1], B[2]}, {A[0], A[1], A[2]}), sub({C[0], C[1], C[2]}, {A[0], A[1], A[2]}));
            double dot = 0;
            for (int j = 0; j < 3; j++)
                dot += cr[std::size_t(j)] * (A[std::size_t(6 + j)] + B[std::size_t(6 + j)] + C[std::size_t(6 + j)]);
            front += dot > 0;
        }
    }
    if (cursor != I.size() || global_min != 0 || global_max != (long long)st.count - 1)
        throw FormatError("index range");
    for (const PrimRange &r : pg.merged) {
        std::size_t len = std::size_t(r.prim_count) + 2;
        if (r.material >= m.materials.size() || r.prim_count == 0 || std::size_t(r.start_index) + len > I.size())
            throw FormatError("merged range");
    }

    GeometryCheck g;
    g.verts = st.count;
    g.indices = I.size();
    g.triangles = total_tris;
    g.front_facing = front;
    g.ranges = pg.ranges.size();
    for (int k = 0; k < 3; k++) {
        double lo = V[0][std::size_t(k)], hi = lo;
        for (const auto &v : V) {
            lo = std::min(lo, v[std::size_t(k)]);
            hi = std::max(hi, v[std::size_t(k)]);
        }
        g.bbox[std::size_t(k)] = lo;
        g.bbox[std::size_t(k + 3)] = hi;
    }
    return g;
}

}  // namespace mc2vr::assets
