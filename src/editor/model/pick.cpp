#include "editor/model/pick.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace mc2vr::editor {

float segment_distance(float px, float py, float ax, float ay, float bx, float by)
{
    float vx = bx - ax, vy = by - ay;
    float l2 = vx * vx + vy * vy;
    float t = l2 > 0 ? std::clamp(((px - ax) * vx + (py - ay) * vy) / l2, 0.f, 1.f) : 0.f;
    float dx = ax + t * vx - px, dy = ay + t * vy - py;
    return std::sqrt(dx * dx + dy * dy);
}

Pick pick_node(const View &view, const OrbitCamera &camera, float width, float height, float x, float y,
               float threshold)
{
    constexpr float MARKER = 0.06f;   // a hardpoint's axes marker (the renderer's unselected length)
    Pick best;
    float best_d = std::numeric_limits<float>::max(), best_z = best_d;
    for (std::size_t i = 0; i < view.nodes.size(); i++) {
        const auto &m = view.nodes[i].rest;
        Vec3 o{float(m[12]), float(m[13]), float(m[14])};
        std::array<float, 3> so;
        if (!camera.project(o, width, height, so))
            continue;
        bool hardpoint = std::find(view.hardpoints.begin(), view.hardpoints.end(), int(i)) != view.hardpoints.end();
        float d = std::hypot(so[0] - x, so[1] - y);
        if (hardpoint)
            for (std::size_t a = 0; a < 3; a++) {
                Vec3 ax{float(m[4 * a]), float(m[4 * a + 1]), float(m[4 * a + 2])};
                float l = std::sqrt(ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2]);
                if (l <= 0)
                    continue;
                Vec3 tip{o[0] + ax[0] / l * MARKER, o[1] + ax[1] / l * MARKER, o[2] + ax[2] / l * MARKER};
                std::array<float, 3> st;
                if (camera.project(tip, width, height, st))
                    d = std::min(d, segment_distance(x, y, so[0], so[1], st[0], st[1]));
            }
        if (d > threshold)
            continue;
        // a hardpoint beats any other node; then nearer on screen (to a pixel), then nearer the eye
        bool better = best.node < 0 || (hardpoint && !best.hardpoint) ||
                      (hardpoint == best.hardpoint && (d < best_d - 1.f || (std::abs(d - best_d) <= 1.f && so[2] < best_z)));
        if (better) {
            best = {int(i), hardpoint};
            best_d = d;
            best_z = so[2];
        }
    }
    return best;
}

int pick_attachment(const View &view, const OrbitCamera &camera, float width, float height, float x, float y)
{
    Ray ray = camera.ray(x, y, width, height);
    int best = -1;
    double best_t = 0;
    for (std::size_t k = 0; k < view.attachments.size(); k++) {
        const ViewAttachment &a = view.attachments[k];
        if (a.node < 0 || std::size_t(a.node) >= view.nodes.size())
            continue;
        // the ray into the item's space: world = item · local · rest (row vectors), so the item
        // point of a world point p is p · inverse(local · rest); rigid placements: the inverse is
        // the transposed rotation
        const auto &l = a.local, &r = view.nodes[std::size_t(a.node)].rest;
        std::array<double, 16> m{};
        for (int i = 0; i < 4; i++)
            for (int j = 0; j < 4; j++)
                for (int q = 0; q < 4; q++)
                    m[std::size_t(4 * i + j)] += l[std::size_t(4 * i + q)] * r[std::size_t(4 * q + j)];
        double o[3], d[3];
        for (int c = 0; c < 3; c++) {
            // row c of the rotation is the image of item axis c
            double po = 0, pd = 0;
            for (int k2 = 0; k2 < 3; k2++) {
                po += (ray.origin[std::size_t(k2)] - m[std::size_t(12 + k2)]) * m[std::size_t(4 * c + k2)];
                pd += ray.dir[std::size_t(k2)] * m[std::size_t(4 * c + k2)];
            }
            o[c] = po;
            d[c] = pd;
        }
        // slab test against the mesh's box
        const auto &b = a.mesh->bbox;
        double t0 = 0, t1 = 1e30;
        bool hit = true;
        for (int c = 0; c < 3 && hit; c++) {
            if (std::abs(d[c]) < 1e-12) {
                hit = o[c] >= b[std::size_t(c)] && o[c] <= b[std::size_t(c + 3)];
                continue;
            }
            double ta = (b[std::size_t(c)] - o[c]) / d[c], tb = (b[std::size_t(c + 3)] - o[c]) / d[c];
            t0 = std::max(t0, std::min(ta, tb));
            t1 = std::min(t1, std::max(ta, tb));
            hit = t0 <= t1;
        }
        if (hit && (best < 0 || t0 < best_t)) {
            best = int(k);
            best_t = t0;
        }
    }
    return best;
}

}  // namespace mc2vr::editor
