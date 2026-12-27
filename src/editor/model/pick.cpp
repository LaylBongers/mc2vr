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

}  // namespace mc2vr::editor
