#include "assets/heads.hpp"

#include <algorithm>
#include <charconv>
#include <map>
#include <set>

#include "assets/pynum.hpp"

namespace mc2vr::assets::heads {

namespace {

const std::uint32_t BONE_HEAD = hash_of("Bone_Head");   // 705C4508
const std::set<std::uint32_t> SEAM_BONES = {hash_of("Bone_Neck"), hash_of("Bone_Chest"), hash_of("Bone_LShoulder"),
                                            hash_of("Bone_RShoulder")};
constexpr int USAGE_POSITION = 0, USAGE_BLENDWEIGHT = 1, USAGE_BLENDINDICES = 2;
constexpr int TYPE_UBYTE4 = 5, TYPE_UBYTE4N = 8, TYPE_FLOAT16_4 = 16;

std::set<int> subtree(const std::vector<HierNode> &nodes, int root)
{
    std::map<int, std::vector<int>> kids;
    for (std::size_t i = 0; i < nodes.size(); i++)
        kids[nodes[i].parent].push_back(int(i));
    std::set<int> out;
    std::vector<int> todo = {root};
    while (!todo.empty()) {
        int i = todo.back();
        todo.pop_back();
        out.insert(i);
        for (int k : kids[i])
            todo.push_back(k);
    }
    return out;
}

struct SkinPrmg {
    std::vector<std::vector<std::pair<int, int>>> weights;   // per vertex: (node, weight)
    std::vector<double> ys;
    std::vector<std::pair<std::uint32_t, std::set<int>>> ranges;   // (material, vertices)
};

std::vector<SkinPrmg> skin_prmgs(const Chunk &chunk)
{
    std::vector<SkinPrmg> out;
    for (const Chunk &p : chunk.kids) {
        if (p.tag != "PRMG")
            continue;
        const Bytes &info = p.kid("INFO").data;
        Reader ri(info);
        std::uint32_t n_ranges = ri.u32();
        ri.seek(20);
        std::uint32_t n_runs = ri.u32();
        std::vector<int> palette;
        for (std::uint32_t r = 0; r < n_runs; r++) {
            ri.seek(24 + 4 * std::size_t(r));
            int first = ri.u16(), count = ri.u16();
            for (int k = first; k < first + count; k++)
                palette.push_back(k);
        }
        SkinPrmg sp;
        bool have = false;
        for (const Chunk &s : p.kids) {
            if (s.tag != "STRM")
                continue;
            Reader rs(s.kid("info").data);
            rs.u32();
            std::uint32_t stride = rs.u32(), count = rs.u32();
            const Bytes &decl = s.kid("decl").data;
            std::map<int, std::pair<int, int>> off;   // usage -> (offset, type)
            for (std::size_t i = 0; i < decl.size() / 8; i++) {
                const std::uint8_t *e = &decl[8 * i];
                int st = rd_u16(e), o = rd_u16(e + 2), t = e[4], u = e[6], ui = e[7];
                if (st == 0 && ui == 0)
                    off[u] = {o, t};
            }
            if (!off.count(USAGE_BLENDINDICES))
                continue;
            if (!off.count(USAGE_BLENDWEIGHT) || !off.count(USAGE_POSITION))
                throw FormatError("SKIN STRM without weights or positions");
            const Bytes &data = s.kid("data").data;
            auto [oi, ti] = off[USAGE_BLENDINDICES];
            auto [ow, tw] = off[USAGE_BLENDWEIGHT];
            auto [op, tp] = off[USAGE_POSITION];
            if (ti != TYPE_UBYTE4 || tw != TYPE_UBYTE4N || tp != TYPE_FLOAT16_4)
                throw FormatError("SKIN vertex element types");
            sp.weights.clear();
            sp.ys.clear();
            for (std::uint32_t v = 0; v < count; v++) {
                std::size_t base = std::size_t(v) * stride;
                if (base + stride > data.size())
                    throw FormatError("SKIN STRM data size");
                sp.ys.push_back(py::half_to_double(rd_u16(&data[base + std::size_t(op) + 2])));
                std::vector<std::pair<int, int>> w;
                for (int k = 0; k < 4; k++) {
                    int idx = data[base + std::size_t(oi) + std::size_t(k)];
                    int x = data[base + std::size_t(ow) + std::size_t(k)];
                    if (x)
                        w.push_back({palette.at(std::size_t(idx)), x});
                }
                sp.weights.push_back(std::move(w));
            }
            have = true;
        }
        if (!have)
            throw FormatError("SKIN PRMG without blend indices");
        const Bytes &ibuf = p.kid("IBUF").kid("data").data;
        std::vector<int> idx(ibuf.size() / 2);
        for (std::size_t k = 0; k < idx.size(); k++)
            idx[k] = rd_u16(&ibuf[2 * k]);
        const Bytes &prmt = p.kid("PRMT").data;
        Reader rp(prmt);
        for (std::uint32_t r = 0; r < n_ranges; r++) {
            rp.seek(16 * std::size_t(r));
            std::uint32_t mat = rp.u32(), start = rp.u32();
            std::uint16_t prims = rp.u16();
            std::set<int> verts;
            for (std::size_t k = start; k < std::size_t(start) + prims + 2 && k < idx.size(); k++)
                verts.insert(idx[k]);
            sp.ranges.push_back({mat, std::move(verts)});
        }
        out.push_back(std::move(sp));
    }
    return out;
}

std::string fixed2(double x)
{
    char b[64];
    auto r = std::to_chars(b, b + sizeof b, x, std::chars_format::fixed, 2);
    return std::string(b, r.ptr);
}

std::string pad_left(std::string s, std::size_t n) { return s.size() < n ? std::string(n - s.size(), ' ') + s : s; }
std::string pad_right(std::string s, std::size_t n) { return s.size() < n ? s + std::string(n - s.size(), ' ') : s; }

std::string flags_list(std::uint32_t word)
{
    Value names = material_flags_names(word);
    std::string out;
    for (const Value &f : names.arr) {
        if (!out.empty())
            out += ", ";
        if (f.is_string()) {
            out += "\"" + f.s + "\"";
        } else {
            char b[32];
            std::snprintf(b, sizeof b, "0x%llx", (long long)f.i);
            out += b;
        }
    }
    return out;
}

}  // namespace

std::vector<Range> classify(const Model &model)
{
    const auto &nodes = model.nodes;
    std::vector<int> head_nodes;
    for (std::size_t i = 0; i < nodes.size(); i++)
        if (nodes[i].hash == BONE_HEAD)
            head_nodes.push_back(int(i));
    if (head_nodes.size() != 1)
        throw ValueError(std::to_string(head_nodes.size()) + " Bone_Head nodes");
    std::set<int> head = subtree(nodes, head_nodes[0]);
    std::set<int> seam;
    for (std::size_t i = 0; i < nodes.size(); i++)
        if (SEAM_BONES.count(nodes[i].hash))
            seam.insert(int(i));
    std::map<int, std::vector<int>> segm;
    std::map<int, int> lods;
    for (const Segm &s : model.segm) {
        segm[s.slot].push_back(s.node);
        lods[s.slot] |= s.lod_mask;
    }
    std::vector<Range> out;
    std::vector<const Model::GeomItem *> mesh_children;
    for (const auto &g : model.geom_items)
        if (g.tag != "INFO" && g.tag != "INDX")
            mesh_children.push_back(&g);
    for (std::size_t k = 0; k < std::min(model.slots.size(), mesh_children.size()); k++) {
        int slot = model.slots[k];
        const Model::GeomItem &g = *mesh_children[k];
        if (g.tag == "MESH" && g.mesh) {
            const auto &sn = segm[slot];
            bool all_head = !sn.empty() && std::all_of(sn.begin(), sn.end(), [&](int n) { return head.count(n) > 0; });
            std::string cls = all_head ? "head" : "body";
            for (const Prmg *pg : g.mesh->prmgs())
                for (const PrimRange &r : pg->ranges)
                    out.push_back({slot, "rigid", lods[slot], r.material, cls, std::nullopt, std::nullopt});
        } else if (g.tag == "SKIN" && g.raw) {
            for (const SkinPrmg &sp : skin_prmgs(*g.raw)) {
                for (const auto &[mat, verts] : sp.ranges) {
                    std::array<int, 3> c{0, 0, 0};
                    for (int v : verts) {
                        const auto &w = sp.weights.at(std::size_t(v));
                        bool any_head = false, all_seam = true;
                        for (const auto &[b, x] : w) {
                            any_head |= head.count(b) > 0;
                            all_seam &= seam.count(b) > 0;
                        }
                        c[any_head ? 0 : all_seam ? 1 : 2]++;
                    }
                    std::string cls = c[2] ? "body" : c[0] ? "head" : "seam";
                    std::optional<std::pair<double, double>> y;
                    if (!verts.empty()) {
                        double lo = sp.ys.at(std::size_t(*verts.begin())), hi = lo;
                        for (int v : verts) {
                            double yy = sp.ys.at(std::size_t(v));
                            if (yy < lo) lo = yy;
                            if (yy > hi) hi = yy;
                        }
                        y = std::pair{lo, hi};
                    }
                    out.push_back({slot, "skin", lods[slot], mat, cls, c, y});
                }
            }
        } else {
            throw ValueError("mesh slot " + std::to_string(slot) + ": unknown GEOM child " + g.tag);
        }
    }
    return out;
}

Suggestion suggest(const Model &model)
{
    Suggestion s;
    s.ranges = classify(model);
    std::map<std::uint32_t, std::set<bool>> by_mat;
    for (const Range &r : s.ranges)
        by_mat[r.material].insert(r.cls == "head");
    for (const auto &[i, set] : by_mat) {
        std::uint32_t nm = model.materials.at(i).name;
        if (set == std::set<bool>{true})
            s.head_only.push_back(nm);
        else if (set.size() == 2)
            s.shared.push_back(nm);
    }
    return s;
}

std::string report(const Model &model, const std::string &name)
{
    Suggestion s = suggest(model);
    std::vector<std::string> lines;
    lines.push_back("# " + name + ": " + std::to_string(model.nodes.size()) + " nodes, " +
                    std::to_string(model.materials.size()) +
                    " materials. Draw ranges: slot, kind, LOD mask, material, class, vertices head/seam/body, height (m):");
    for (const Range &r : s.ranges) {
        std::string counts = r.counts ? std::to_string((*r.counts)[0]) + "/" + std::to_string((*r.counts)[1]) + "/" +
                                            std::to_string((*r.counts)[2])
                                      : "-";
        std::string y = r.y ? "y " + fixed2(r.y->first) + "-" + fixed2(r.y->second) : "";
        char lod[16];
        std::snprintf(lod, sizeof lod, "0x%02x", r.lod);
        lines.push_back("#   slot " + pad_left(std::to_string(r.slot), 2) + " " + pad_right(r.kind, 5) + " lod " + lod + " " +
                        hex8(model.materials.at(r.material).name) + " " + pad_right(r.cls, 4) + " " + pad_left(counts, 14) +
                        " " + y);
    }
    for (std::uint32_t h : s.shared)
        lines.push_back("# SHARED " + hex8(h) +
                        ": drawn by head and body ranges: a flag can't hide only the head (split the draws first); left out");
    lines.push_back("# assets/models/" + name + ".toml:");
    lines.push_back("kind = \"model\"");
    lines.push_back("inherits = \"" + name + "\"");
    if (!s.shared.empty()) {
        std::string l = "# left out, drawn by head and body ranges (split the draws first): ";
        for (std::size_t i = 0; i < s.shared.size(); i++)
            l += (i ? ", " : "") + hex8(s.shared[i]);
        lines.push_back(l);
    }
    lines.push_back("\n[materials]");
    for (std::uint32_t h : s.head_only) {
        const Material *x = nullptr;
        for (const Material &m : model.materials)
            if (m.name == h) {
                x = &m;
                break;
            }
        lines.push_back("\"" + hex8(h) + "\".flags = [" + flags_list(x->flags | FIRST_PERSON_HIDDEN) + "]");
    }
    std::string out;
    for (std::size_t i = 0; i < lines.size(); i++)
        out += (i ? "\n" : "") + lines[i];
    return out;
}

}  // namespace mc2vr::assets::heads
