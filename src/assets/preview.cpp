#include "assets/preview.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <map>

#include "assets/rigid.hpp"
#include "assets/rigs.hpp"

namespace mc2vr::assets {

namespace {

constexpr int USAGE_POSITION = 0, USAGE_NORMAL = 3;
constexpr int TYPE_FLOAT3 = 2, TYPE_FLOAT4 = 3, TYPE_FLOAT16_4 = 16;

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

// One PRMG (rigid MESH or SKIN / TINY, all serialized alike): its first range_count draw ranges'
// strip triangles, appended to `out` placed by `place` (null: model space).
bool add_prmg(const Chunk &p, const Mat *place, Preview &out)
{
    Reader ri(p.kid("INFO").data);
    std::uint32_t n_ranges = ri.u32();
    const Chunk *strm = nullptr;
    int pos_off = -1, pos_type = 0, nrm_off = -1, nrm_type = 0;
    for (const Chunk &s : p.kids) {
        if (s.tag != "STRM")
            continue;
        const Bytes &decl = s.kid("decl").data;
        int po = -1, pt = 0, no = -1, nt = 0;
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
        }
        if (po >= 0) {
            strm = &s;
            pos_off = po, pos_type = pt, nrm_off = no, nrm_type = nt;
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
        rp.u32();
        std::uint32_t start = rp.u32();
        std::uint16_t prims = rp.u16();
        std::size_t end = std::min(idx.size(), std::size_t(start) + prims + 2);
        if (start >= end)
            continue;
        std::vector<long long> strip(idx.begin() + start, idx.begin() + long(end));
        for (const Tri &t : strip_triangles(strip))
            for (long long i : t)
                if (i < 0 || i >= count)
                    throw FormatError("index out of range");
                else
                    out.indices.push_back(base + std::uint32_t(i));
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

Preview preview(const Model &m, std::uint8_t lod_mask)
{
    Preview out;
    std::vector<rigs::Mat> world = rigs::rest_world(m.nodes);
    for (std::size_t i = 0; i < m.nodes.size(); i++) {
        PreviewNode n;
        n.hash = m.nodes[i].hash;
        n.parent = m.nodes[i].parent;
        for (std::size_t k = 0; k < 16; k++)
            n.rest[k] = world[i][k];
        out.nodes.push_back(n);
    }
    // slot -> (drawn in the wanted LOD sets, the node it rides)
    std::map<int, std::pair<bool, int>> slots;
    for (const Segm &s : m.segm) {
        auto &e = slots.try_emplace(s.slot, false, int(s.node)).first->second;
        if (s.lod_mask & lod_mask) {
            if (!e.first)
                e.second = s.node;
            e.first = true;
        }
    }
    std::vector<const Model::GeomItem *> meshes;
    for (const auto &g : m.geom_items)
        if (g.tag != "INFO" && g.tag != "INDX")
            meshes.push_back(&g);
    for (std::size_t k = 0; k < std::min(m.slots.size(), meshes.size()); k++) {
        auto it = slots.find(m.slots[k]);
        if (it != slots.end() && !it->second.first)
            continue;
        const Model::GeomItem &g = *meshes[k];
        Chunk c = g.mesh ? g.mesh->chunk() : g.raw ? *g.raw : Chunk{};
        const Mat *place = nullptr;
        if (g.tag == "MESH" && it != slots.end() && it->second.second < int(out.nodes.size()))
            place = &out.nodes[std::size_t(it->second.second)].rest;
        bool any = false, bad = false;
        for (const Chunk &p : c.kids)
            if (p.tag == "PRMG") {
                any = true;
                std::size_t np = out.positions.size(), nn = out.normals.size(), ni = out.indices.size();
                bool ok = false;
                try {
                    ok = add_prmg(p, place, out);
                } catch (const Error &) {
                }
                if (!ok) {   // leave nothing half-added
                    out.positions.resize(np);
                    out.normals.resize(nn);
                    out.indices.resize(ni);
                    bad = true;
                }
            }
        if (!any || bad)
            out.skipped_slots++;
    }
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
