#include "assets/preview.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <map>
#include <set>

#include "assets/rigid.hpp"
#include "assets/rigs.hpp"

namespace mc2vr::assets {

namespace {

constexpr int USAGE_POSITION = 0, USAGE_BLENDWEIGHT = 1, USAGE_BLENDINDICES = 2, USAGE_NORMAL = 3, USAGE_TEXCOORD = 5;
constexpr int TYPE_UBYTE4 = 5, TYPE_UBYTE4N = 8;
constexpr int TYPE_FLOAT2 = 1, TYPE_FLOAT3 = 2, TYPE_FLOAT4 = 3, TYPE_FLOAT16_2 = 15, TYPE_FLOAT16_4 = 16;

using Mat = std::array<double, 16>;

void xform(const Mat &m, const double p[3], double w, double out[3])
{
    for (int c = 0; c < 3; c++)
        out[c] = p[0] * m[std::size_t(c)] + p[1] * m[std::size_t(4 + c)] + p[2] * m[std::size_t(8 + c)] +
                 w * m[std::size_t(12 + c)];
}

bool read_vec3(const std::uint8_t *e, int type, double out[3])
{
    if (type == TYPE_FLOAT16_4) {
        for (int k = 0; k < 3; k++)
            out[k] = half_to_double(rd_u16(e + 2 * k));
        return true;
    }
    if (type == TYPE_FLOAT3 || type == TYPE_FLOAT4) {
        for (int k = 0; k < 3; k++) {
            float f;
            std::memcpy(&f, e + 4 * k, 4);
            out[k] = f;
        }
        return true;
    }
    return false;
}

bool read_vec2(const std::uint8_t *e, int type, float out[2])
{
    if (type == TYPE_FLOAT16_2 || type == TYPE_FLOAT16_4) {
        for (int k = 0; k < 2; k++)
            out[k] = float(half_to_double(rd_u16(e + 2 * k)));
        return true;
    }
    if (type == TYPE_FLOAT2 || type == TYPE_FLOAT3 || type == TYPE_FLOAT4) {
        std::memcpy(out, e, 8);
        return true;
    }
    return false;
}

// Inverse of an affine row-vector matrix (rotation / scale rows 0-2, translation row 3).
Mat inverse_affine(const Mat &m)
{
    double a[3][3], inv[3][3];
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++)
            a[i][j] = m[std::size_t(4 * i + j)];
    double det = a[0][0] * (a[1][1] * a[2][2] - a[1][2] * a[2][1]) - a[0][1] * (a[1][0] * a[2][2] - a[1][2] * a[2][0]) +
                 a[0][2] * (a[1][0] * a[2][1] - a[1][1] * a[2][0]);
    if (det == 0)
        return {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) {
            int i1 = (j + 1) % 3, i2 = (j + 2) % 3, j1 = (i + 1) % 3, j2 = (i + 2) % 3;
            inv[i][j] = (a[i1][j1] * a[i2][j2] - a[i1][j2] * a[i2][j1]) / det;
        }
    Mat r{};
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++)
            r[std::size_t(4 * i + j)] = inv[i][j];
    for (int j = 0; j < 3; j++)
        r[std::size_t(12 + j)] = -(m[12] * inv[0][j] + m[13] * inv[1][j] + m[14] * inv[2][j]);
    r[15] = 1;
    return r;
}

// The preview's binds, one per (node, kind): a SKIN palette bone or a rigid mesh's node.
class Binder {
public:
    explicit Binder(Preview &out) : out_(out) {}
    std::uint16_t none() { return get(-1, false); }
    std::uint16_t skin(int node) { return get(node, true); }
    std::uint16_t rigid(int node) { return get(node, false); }

private:
    std::uint16_t get(int node, bool skin)
    {
        if (node < 0 || std::size_t(node) >= out_.nodes.size())
            node = -1, skin = false;
        auto [it, added] = at_.emplace(std::pair{node, skin}, std::uint16_t(out_.binds.size()));
        if (added) {
            PreviewBind b;
            b.node = node;
            if (node >= 0)
                b.bind = skin ? out_.nodes[std::size_t(node)].inv_bind : inverse_affine(out_.nodes[std::size_t(node)].rest);
            out_.binds.push_back(b);
        }
        return it->second;
    }
    Preview &out_;
    std::map<std::pair<int, bool>, std::uint16_t> at_;
};

// One PRMG (rigid MESH or SKIN / TINY, all serialized alike): its first range_count draw ranges'
// strip triangles, appended to `out` placed by `place` (null: model space), a PreviewRange each
// (of `slot` at `node`). Vertices bind to the node a placed mesh rides, else (`skinned`: a SKIN
// PRMG, INFO 0x38 with its palette runs) to their palette bones by the blend indices and weights.
bool add_prmg(const Chunk &p, const Mat *place, bool skinned, int slot, int node, Binder &binder, Preview &out)
{
    Reader ri(p.kid("INFO").data);
    std::uint32_t n_ranges = ri.u32();
    // the palette: {first node, count} runs expanded in order
    std::vector<int> palette;
    if (skinned && ri.size() >= 0x18) {
        ri.seek(0x14);
        std::uint32_t runs = std::min<std::uint32_t>(ri.u32(), 8);
        for (std::uint32_t k = 0; k < runs && ri.pos() + 4 <= ri.size(); k++) {
            int first = ri.u16(), n = ri.u16();
            for (int j = 0; j < n; j++)
                palette.push_back(first + j);
        }
    }
    const Chunk *strm = nullptr;
    int pos_off = -1, pos_type = 0, nrm_off = -1, nrm_type = 0, uv_off = -1, uv_type = 0;
    int bi_off = -1, bw_off = -1;
    for (const Chunk &s : p.kids) {
        if (s.tag != "STRM")
            continue;
        const Bytes &decl = s.kid("decl").data;
        int po = -1, pt = 0, no = -1, nt = 0, uo = -1, ut = 0, io = -1, wo = -1;
        for (std::size_t i = 0; i + 8 <= decl.size(); i += 8) {
            const std::uint8_t *e = &decl[i];
            int st = rd_u16(e), o = rd_u16(e + 2), t = e[4], u = e[6], ui = e[7];
            if (st == 0xff)
                break;   // D3DDECL_END
            if (st != 0 || ui != 0)
                continue;
            if (u == USAGE_POSITION)
                po = o, pt = t;
            else if (u == USAGE_NORMAL)
                no = o, nt = t;
            else if (u == USAGE_TEXCOORD)
                uo = o, ut = t;
            else if (u == USAGE_BLENDINDICES && t == TYPE_UBYTE4)
                io = o;
            else if (u == USAGE_BLENDWEIGHT && t == TYPE_UBYTE4N)
                wo = o;
        }
        if (po >= 0) {
            strm = &s;
            pos_off = po, pos_type = pt, nrm_off = no, nrm_type = nt, uv_off = uo, uv_type = ut;
            bi_off = io, bw_off = wo;
            break;
        }
    }
    if (!strm || (pos_type != TYPE_FLOAT16_4 && pos_type != TYPE_FLOAT3 && pos_type != TYPE_FLOAT4))
        return false;
    Reader rs(strm->kid("info").data);
    rs.u32();
    std::uint32_t stride = rs.u32(), count = rs.u32();
    const Bytes &data = strm->kid("data").data;
    if (std::size_t(stride) * count > data.size())
        throw FormatError("STRM data size");
    std::uint32_t base = std::uint32_t(out.positions.size() / 3);
    std::vector<double> nsum(std::size_t(count) * 3, 0.0);
    bool have_normals = nrm_off >= 0;
    Mat rot{};
    if (place) {
        rot = *place;
        rot[12] = rot[13] = rot[14] = 0;
    }
    for (std::uint32_t v = 0; v < count; v++) {
        const std::uint8_t *vx = &data[std::size_t(v) * stride];
        double p3[3], q[3];
        read_vec3(vx + pos_off, pos_type, p3);
        if (place)
            xform(*place, p3, 1, q);
        else
            q[0] = p3[0], q[1] = p3[1], q[2] = p3[2];
        for (int k = 0; k < 3; k++)
            out.positions.push_back(float(q[k]));
        float uv[2] = {0, 0};
        if (uv_off >= 0)
            read_vec2(vx + uv_off, uv_type, uv);
        out.uvs.insert(out.uvs.end(), {uv[0], uv[1]});
        // what the vertex follows
        std::uint16_t j[4];
        float w[4] = {1, 0, 0, 0};
        if (place) {
            j[0] = j[1] = j[2] = j[3] = binder.rigid(node);
        } else if (!palette.empty() && bi_off >= 0 && bw_off >= 0) {
            float sum = 0;
            for (int k = 0; k < 4; k++) {
                std::uint8_t pi = vx[bi_off + k];
                j[k] = pi < palette.size() ? binder.skin(palette[pi]) : binder.none();
                w[k] = float(vx[bw_off + k]) / 255.f;
                sum += w[k];
            }
            if (sum > 0)
                for (float &x : w)
                    x /= sum;
            else
                j[0] = j[1] = j[2] = j[3] = binder.none(), w[0] = 1;
        } else {
            j[0] = j[1] = j[2] = j[3] = binder.none();
        }
        out.joints.insert(out.joints.end(), j, j + 4);
        out.weights.insert(out.weights.end(), w, w + 4);
        double n3[3] = {0, 0, 0};
        if (have_normals && read_vec3(vx + nrm_off, nrm_type, n3)) {
            if (place) {
                double r[3];
                xform(rot, n3, 0, r);
                n3[0] = r[0], n3[1] = r[1], n3[2] = r[2];
            }
            for (int k = 0; k < 3; k++)
                nsum[std::size_t(v) * 3 + std::size_t(k)] = n3[k];
        } else {
            have_normals = false;
        }
    }
    const Bytes &ibuf = p.kid("IBUF").kid("data").data;
    std::vector<long long> idx(ibuf.size() / 2);
    for (std::size_t k = 0; k < idx.size(); k++)
        idx[k] = rd_u16(&ibuf[2 * k]);
    const Bytes &prmt = p.kid("PRMT").data;
    std::size_t first_tri = out.indices.size();
    for (std::uint32_t r = 0; r < n_ranges && 16 * std::size_t(r) + 16 <= prmt.size(); r++) {
        Reader rp(prmt);
        rp.seek(16 * std::size_t(r));
        std::uint32_t material = rp.u32();
        std::uint32_t start = rp.u32();
        std::uint16_t prims = rp.u16();
        std::size_t end = std::min(idx.size(), std::size_t(start) + prims + 2);
        if (start >= end)
            continue;
        std::vector<long long> strip(idx.begin() + start, idx.begin() + long(end));
        PreviewRange range;
        range.first = std::uint32_t(out.indices.size());
        range.material = material < out.materials.size() ? int(material) : -1;
        range.slot = slot;
        range.node = node;
        for (const Tri &t : strip_triangles(strip))
            for (long long i : t)
                if (i < 0 || i >= count)
                    throw FormatError("index out of range");
                else
                    out.indices.push_back(base + std::uint32_t(i));
        range.count = std::uint32_t(out.indices.size()) - range.first;
        if (range.count)
            out.ranges.push_back(range);
    }
    if (!have_normals) {
        // smooth vertex normals from the triangles
        std::fill(nsum.begin(), nsum.end(), 0.0);
        for (std::size_t t = first_tri; t + 2 < out.indices.size(); t += 3) {
            const float *a = &out.positions[3 * out.indices[t]], *b = &out.positions[3 * out.indices[t + 1]],
                        *c = &out.positions[3 * out.indices[t + 2]];
            double e1[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, e2[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
            double n[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
            for (int j = 0; j < 3; j++)
                for (int k = 0; k < 3; k++)
                    nsum[std::size_t(out.indices[t + std::size_t(j)] - base) * 3 + std::size_t(k)] += n[k];
        }
    }
    for (std::uint32_t v = 0; v < count; v++) {
        double *n = &nsum[std::size_t(v) * 3];
        double l = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        for (int k = 0; k < 3; k++)
            out.normals.push_back(l > 0 ? float(n[k] / l) : (k == 1 ? 1.f : 0.f));
    }
    return true;
}

}  // namespace

std::vector<PreviewNode> preview_nodes(const Model &m)
{
    std::vector<PreviewNode> out;
    std::vector<rigs::Mat> world = rigs::rest_world(m.nodes);
    for (std::size_t i = 0; i < m.nodes.size(); i++) {
        PreviewNode n;
        n.hash = m.nodes[i].hash;
        n.parent = m.nodes[i].parent;
        for (std::size_t k = 0; k < 16; k++)
            n.rest[k] = world[i][k];
        n.local = m.nodes[i].local;
        n.inv_bind = m.nodes[i].inv_bind;
        out.push_back(n);
    }
    return out;
}

Preview preview(const Model &m, std::uint8_t lod_mask, const std::vector<Model> &split)
{
    Preview out;
    for (const Material &mt : m.materials)
        out.materials.push_back({mt.name, mt.textures.empty() ? 0u : mt.textures.front(), mt.flags});
    out.nodes = preview_nodes(m);
    Binder binder(out);
    // slot -> its mesh, from the base file and the split files' GEOMs (each GEOM's INDX names
    // its slots)
    std::map<int, const Model::GeomItem *> mesh_of;
    for (const Model *g : [&] {
             std::vector<const Model *> all = {&m};
             for (const Model &x : split)
                 all.push_back(&x);
             return all;
         }()) {
        std::vector<const Model::GeomItem *> meshes;
        for (const auto &it : g->geom_items)
            if (it.tag != "INFO" && it.tag != "INDX")
                meshes.push_back(&it);
        for (std::size_t k = 0; k < std::min(g->slots.size(), meshes.size()); k++)
            mesh_of.emplace(g->slots[k], meshes[k]);
    }
    auto draw = [&](int slot, const Model::GeomItem &g, int node) {
        Chunk c = g.mesh ? g.mesh->chunk() : g.raw ? *g.raw : Chunk{};
        // a rigid MESH rides its node (vertices in the node's space); SKIN etc. are in model space
        const Mat *place = g.tag == "MESH" && node >= 0 && node < int(out.nodes.size())
                               ? &out.nodes[std::size_t(node)].rest
                               : nullptr;
        bool any = false, bad = false;
        for (const Chunk &p : c.kids)
            if (p.tag == "PRMG") {
                any = true;
                std::size_t np = out.positions.size(), nn = out.normals.size(), nu = out.uvs.size(),
                            nj = out.joints.size(), nw = out.weights.size(), ni = out.indices.size(), nr = out.ranges.size();
                bool ok = false;
                try {
                    ok = add_prmg(p, place, g.tag == "SKIN", slot, node, binder, out);
                } catch (const Error &) {
                }
                if (!ok) {   // leave nothing half-added
                    out.positions.resize(np);
                    out.normals.resize(nn);
                    out.uvs.resize(nu);
                    out.joints.resize(nj);
                    out.weights.resize(nw);
                    out.indices.resize(ni);
                    out.ranges.resize(nr);
                    bad = true;
                }
            }
        if (!any || bad)
            out.skipped_slots++;
    };
    // every SEGM entry of the wanted LOD sets draws its slot at its node (a slot can be drawn at
    // several nodes: a vehicle's wheels; a model-space mesh once)
    std::set<int> segm_slots, drawn_unplaced;
    for (const Segm &sg : m.segm) {
        segm_slots.insert(sg.slot);
        auto it = mesh_of.find(sg.slot);
        if (!(sg.lod_mask & lod_mask) || it == mesh_of.end())
            continue;
        if (it->second->tag != "MESH" && !drawn_unplaced.insert(sg.slot).second)
            continue;
        draw(sg.slot, *it->second, sg.node);
    }
    // slots no SEGM entry names: once, in model space
    for (const auto &[slot, g] : mesh_of)
        if (!segm_slots.count(slot))
            draw(slot, *g, -1);
    double inf = std::numeric_limits<double>::infinity();
    out.bbox = {inf, inf, inf, -inf, -inf, -inf};
    auto grow = [&](double x, double y, double z) {
        double p[3] = {x, y, z};
        for (int k = 0; k < 3; k++) {
            out.bbox[std::size_t(k)] = std::min(out.bbox[std::size_t(k)], p[k]);
            out.bbox[std::size_t(k + 3)] = std::max(out.bbox[std::size_t(k + 3)], p[k]);
        }
    };
    for (std::size_t i = 0; i + 2 < out.positions.size(); i += 3)
        grow(out.positions[i], out.positions[i + 1], out.positions[i + 2]);
    if (out.positions.empty())
        for (const PreviewNode &n : out.nodes)
            grow(n.rest[12], n.rest[13], n.rest[14]);
    if (out.bbox[0] > out.bbox[3])
        out.bbox = {-1, -1, -1, 1, 1, 1};
    return out;
}

}  // namespace mc2vr::assets
