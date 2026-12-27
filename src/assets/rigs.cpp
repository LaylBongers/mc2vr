#include "assets/rigs.hpp"

#include <cmath>

namespace mc2vr::assets::rigs {

namespace {

Mat mul(const Mat &a, const Mat &b)
{
    Mat out;
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++) {
            double t = 0.0;
            for (int k = 0; k < 4; k++)
                t += a[std::size_t(4 * r + k)] * b[std::size_t(4 * k + c)];
            out[std::size_t(4 * r + c)] = t;
        }
    return out;
}

// Inverse of a rigid row-vector matrix (rotation rows 0-2, translation row 3).
Mat rigid_inverse(const Mat &m)
{
    double rt[3][3];
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++)
            rt[i][j] = m[std::size_t(4 * j + i)];
    double ti[3];
    for (int j = 0; j < 3; j++) {
        double t = 0.0;
        for (int k = 0; k < 3; k++)
            t += m[std::size_t(12 + k)] * rt[k][j];
        ti[j] = -t;
    }
    return {rt[0][0], rt[0][1], rt[0][2], 0.0, rt[1][0], rt[1][1], rt[1][2], 0.0,
            rt[2][0], rt[2][1], rt[2][2], 0.0, ti[0], ti[1], ti[2], 1.0};
}

// Row-vector rotation: about X, then Y, then Z (model axes), degrees.
Mat euler_xyz(const std::array<double, 3> &deg)
{
    const double I0 = 0.0, I1 = 1.0;
    auto rx = [&](double a) {
        double c = std::cos(a), s = std::sin(a);
        return Mat{I1, I0, I0, I0, I0, c, s, I0, I0, -s, c, I0, I0, I0, I0, I1};
    };
    auto ry = [&](double a) {
        double c = std::cos(a), s = std::sin(a);
        return Mat{c, I0, -s, I0, I0, I1, I0, I0, s, I0, c, I0, I0, I0, I0, I1};
    };
    auto rz = [&](double a) {
        double c = std::cos(a), s = std::sin(a);
        return Mat{c, s, I0, I0, -s, c, I0, I0, I0, I0, I1, I0, I0, I0, I0, I1};
    };
    constexpr double RAD = 3.14159265358979323846 / 180.0;
    double x = deg[0] * RAD, y = deg[1] * RAD, z = deg[2] * RAD;
    return mul(mul(rx(x), ry(y)), rz(z));
}

}  // namespace

Mat hardpoint_rest(const Mat &parent_rest, const Hardpoint &rec)
{
    Mat m = euler_xyz(rec.rotation);
    for (int k = 0; k < 3; k++)
        m[std::size_t(12 + k)] = parent_rest[std::size_t(12 + k)] + rec.offset[std::size_t(k)];
    return m;
}

std::vector<Mat> rest_world(const std::vector<HierNode> &nodes)
{
    std::vector<Mat> out;
    out.reserve(nodes.size());
    for (const HierNode &n : nodes) {
        Mat local;
        for (int i = 0; i < 16; i++)
            local[std::size_t(i)] = n.local[std::size_t(i)];
        if (n.parent < 0)
            out.push_back(local);
        else
            out.push_back(mul(local, out.at(std::size_t(n.parent))));
    }
    return out;
}

void append_hardpoints(Model &model, const std::vector<Hardpoint> &hardpoints)
{
    for (const Hardpoint &rec : hardpoints) {
        std::uint32_t h = hash_of(rec.name);
        for (const HierNode &n : model.nodes)
            if (n.hash == h)
                throw RigError("hardpoint " + rec.name + " (" + hex8(h) + "): the model already has a node of that hash");
        std::uint32_t ph = hash_of(rec.parent);
        std::vector<std::size_t> parents;
        for (std::size_t i = 0; i < model.nodes.size(); i++)
            if (model.nodes[i].hash == ph)
                parents.push_back(i);
        if (parents.size() != 1)
            throw RigError("hardpoint " + rec.name + ": parent " + rec.parent + " (" + hex8(ph) + ") found " +
                           std::to_string(parents.size()) + " times");
        std::size_t p = parents[0];
        std::vector<Mat> world = rest_world(model.nodes);
        const Mat &pw = world[p];
        Mat m = hardpoint_rest(pw, rec);
        Mat local = mul(m, rigid_inverse(pw));
        Mat inv = rigid_inverse(m);
        std::size_t idx = model.nodes.size();
        HierNode node;
        node.hash = h;
        node.flag = 0;
        node.first_child = -1;
        node.parent = std::int16_t(p);
        node.next_sibling = -1;
        node.pad = 0;
        for (int i = 0; i < 16; i++) {
            node.local[std::size_t(i)] = local[std::size_t(i)];
            node.inv_bind[std::size_t(i)] = inv[std::size_t(i)];
        }
        node.bbox = {-0.01, -0.01, -0.01, 1.0, 0.01, 0.01, 0.01, 1.0};
        // Link at the end of the parent's child chain.
        HierNode &parent = model.nodes[p];
        if (parent.first_child < 0) {
            parent.first_child = std::int16_t(idx);
        } else {
            std::size_t c = std::size_t(parent.first_child);
            while (model.nodes.at(c).next_sibling >= 0)
                c = std::size_t(model.nodes[c].next_sibling);
            model.nodes[c].next_sibling = std::int16_t(idx);
        }
        model.nodes.push_back(node);
        if (idx >= 0x7FFF)
            throw RigError("node list full");
    }
    model.info.node_count = std::uint32_t(model.nodes.size());
}

}  // namespace mc2vr::assets::rigs
