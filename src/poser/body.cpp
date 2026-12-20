// Forward kinematics and the output record — see body.hpp.

#include "poser/body.hpp"

#include <cmath>

namespace mc2vr::poser {

M3 decode6d(const float v[6])
{
    const V3 a{v[0], v[1], v[2]}, b{v[3], v[4], v[5]};
    const V3 b1 = normalized(a);
    const V3 b2 = normalized(b - b1 * dot(b1, b));
    return M3::from_cols(b1, b2, cross(b1, b2));
}

void solve_body(const Rest &rest, const float root[6], const float pose[126], const Window &win, BodyPose &out)
{
    M3 G[22];
    V3 P[22];
    out.local[0] = decode6d(root);
    for (int i = 1; i < 22; i++) out.local[i] = decode6d(pose + 6 * (i - 1));
    G[0] = out.local[0];
    P[0] = {};
    for (int i = 1; i < 22; i++) {
        const int p = rest.parent[i];
        G[i] = G[p] * out.local[i];
        P[i] = P[p] + G[p] * (rest.joint[i] - rest.joint[p]);
    }
    const V3 t = win.head_joint - P[15];
    const M3 to_stage = transpose(kStageToAmass);
    for (int i = 0; i < 22; i++) {
        out.global[i] = to_stage * G[i];
        out.pos[i] = to_stage * ((P[i] + t) * (1.0 / win.scale));
    }
}

void to_shm(const BodyPose &b, const M3 &raw_pelvis, const Window &win, uint32_t seq, poser_shm::Body &out)
{
    out.time = win.time;
    out.grid = win.grid;
    out.seq = seq;
    out.flags = win.flags;
    out.scale = (float)win.scale;
    out.window_frames = win.frames;
    out.hand_tracked[0] = (float)win.hand_tracked[0];
    out.hand_tracked[1] = (float)win.hand_tracked[1];
    mat_to_quat(raw_pelvis, out.raw_pelvis_rot);
    for (int i = 0; i < 22; i++) {
        poser_shm::Joint &j = out.joint[i];
        mat_to_quat(b.global[i], j.global_rot);
        mat_to_quat(b.local[i], j.local_rot);
        j.pos[0] = (float)b.pos[i].x, j.pos[1] = (float)b.pos[i].y, j.pos[2] = (float)b.pos[i].z;
        j.reserved = 0;
    }
}

double rotation_angle(const M3 &a, const M3 &b)
{
    const M3 d = transpose(a) * b;
    const double c = 0.5 * (d.m[0][0] + d.m[1][1] + d.m[2][2] - 1.0);
    return std::acos(c > 1.0 ? 1.0 : c < -1.0 ? -1.0 : c);
}

} // namespace mc2vr::poser
