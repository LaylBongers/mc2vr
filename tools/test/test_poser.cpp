// The poser server's core (src/poser/) against the reference vectors from
// tools/egoposer_export.py (docs/poser_server.md "Tests"):
//   - the feature builder replaying the synthetic sample stream, against the
//     Python feature builder (tools/egoposer_features.py) at chosen samples;
//   - the forward pass on the reference windows, against PyTorch;
//   - the body (FK, back to STAGE), against the Python FK;
//   - the time per forward pass.
// x86_64, run under Wine from the repo root:
//   cmake --build build/win64 --target mc2vr_poser_test && wine build/win64/bin/mc2vr_poser_test.exe data/egoposer
// Exit code 0 = every check within its tolerance.

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "common/poser_shm.hpp"
#include "poser/body.hpp"
#include "poser/features.hpp"
#include "poser/files.hpp"
#include "poser/net.hpp"

using namespace mc2vr;
using namespace mc2vr::poser;

namespace {

struct Case {
    uint32_t index, flags, frames;
    const float *feat, *root, *pose, *global, *local, *pos;
};

double max_abs_diff(const float *a, const float *b, int n)
{
    double m = 0;
    for (int i = 0; i < n; i++) m = std::max(m, (double)std::fabs(a[i] - b[i]));
    return m;
}

double max_abs(const float *a, int n)
{
    double m = 0;
    for (int i = 0; i < n; i++) m = std::max(m, (double)std::fabs(a[i]));
    return m;
}

double now_us()
{
    LARGE_INTEGER t, f;
    QueryPerformanceCounter(&t);
    QueryPerformanceFrequency(&f);
    return (double)t.QuadPart * 1e6 / (double)f.QuadPart;
}

} // namespace

int wmain(int argc, wchar_t **argv)
{
    const std::wstring dir = argc > 1 ? argv[1] : L"data/egoposer";
    if (!cpu_supported()) {
        printf("SKIP: this CPU lacks AVX2/FMA\n");
        return 1;
    }
    std::string err;
    std::vector<Tensor> tensors;
    Rest rest;
    if (!load_weights(dir + L"/egoposer.weights", tensors, &err)) {
        printf("FAIL: egoposer.weights: %s (run python3 tools/egoposer_export.py)\n", err.c_str());
        return 1;
    }
    if (!load_rest(dir + L"/rest_joints.bin", rest, &err)) {
        printf("FAIL: rest_joints.bin: %s\n", err.c_str());
        return 1;
    }
    Net net;
    if (!net.load(tensors, &err)) {
        printf("FAIL: weights: %s\n", err.c_str());
        return 1;
    }
    std::vector<uint8_t> ref;
    if (!read_file(dir + L"/reference.bin", ref) || ref.size() < 32 || memcmp(ref.data(), "MC2EGORF", 8) != 0) {
        printf("FAIL: reference.bin missing or bad\n");
        return 1;
    }
    uint32_t n_samples, n_cases;
    float eye_height;
    memcpy(&n_samples, &ref[12], 4);
    memcpy(&n_cases, &ref[16], 4);
    memcpy(&eye_height, &ref[20], 4);
    std::vector<poser_shm::Sample> samples(n_samples);
    memcpy(samples.data(), &ref[32], sizeof(poser_shm::Sample) * n_samples);
    std::vector<Case> cases;
    size_t off = 32 + sizeof(poser_shm::Sample) * n_samples;
    const size_t case_size = 16 + 4 * (80 * 60 + 6 + 126 + 22 * 9 * 2 + 22 * 3);
    if (ref.size() != off + case_size * n_cases) {
        printf("FAIL: reference.bin size\n");
        return 1;
    }
    for (uint32_t c = 0; c < n_cases; c++, off += case_size) {
        Case k;
        memcpy(&k.index, &ref[off], 4);
        memcpy(&k.flags, &ref[off + 4], 4);
        memcpy(&k.frames, &ref[off + 8], 4);
        const float *f = reinterpret_cast<const float *>(&ref[off + 16]);
        k.feat = f, f += 80 * 60;
        k.root = f, f += 6;
        k.pose = f, f += 126;
        k.global = f, f += 22 * 9;
        k.local = f, f += 22 * 9;
        k.pos = f;
        cases.push_back(k);
    }
    printf("reference: %u samples, %u cases, player eye height %.2f m; template eye height %.4f m\n", n_samples,
           n_cases, eye_height, rest.eye_height);

    double worst_feat = 0, worst_net_abs = 0, worst_net_rel = 0, worst_e2e_rel = 0, worst_rot = 0, worst_pos = 0;
    int bad_flags = 0;
    float root[6], pose[126];
    float out[132], refout[132];

    // Network on every reference window (PyTorch's features).
    for (const Case &k : cases) {
        net.forward(k.feat, root, pose);
        memcpy(out, root, sizeof root), memcpy(out + 6, pose, sizeof pose);
        memcpy(refout, k.root, 24), memcpy(refout + 6, k.pose, 504);
        const double a = max_abs_diff(out, refout, 132), r = a / max_abs(refout, 132);
        worst_net_abs = std::max(worst_net_abs, a);
        worst_net_rel = std::max(worst_net_rel, r);
    }

    // Feature builder + network + body, replaying the stream.
    Builder b;
    Window win;
    for (uint32_t i = 0; i < n_samples; i++) {
        b.push(samples[i]);
        for (const Case &k : cases) {
            if (k.index != i) continue;
            b.build(rest, eye_height, win);
            const double fe = max_abs_diff(win.feat, k.feat, 80 * 60);
            worst_feat = std::max(worst_feat, fe);
            if (win.flags != k.flags || win.frames != k.frames) {
                printf("  sample %u: flags %u/%u frames %u/%u (ours/reference)\n", i, win.flags, k.flags, win.frames,
                       k.frames);
                bad_flags++;
            }
            net.forward(win.feat, root, pose);
            memcpy(out, root, sizeof root), memcpy(out + 6, pose, sizeof pose);
            memcpy(refout, k.root, 24), memcpy(refout + 6, k.pose, 504);
            worst_e2e_rel = std::max(worst_e2e_rel, max_abs_diff(out, refout, 132) / max_abs(refout, 132));
            BodyPose body;
            solve_body(rest, root, pose, win, body);
            double rot = 0, pos = 0;
            for (int j = 0; j < 22; j++) {
                for (int e = 0; e < 9; e++) {
                    rot = std::max(rot, std::fabs(body.global[j].m[e / 3][e % 3] - k.global[j * 9 + e]));
                    rot = std::max(rot, std::fabs(body.local[j].m[e / 3][e % 3] - k.local[j * 9 + e]));
                }
                const V3 p = body.pos[j];
                pos = std::max({pos, std::fabs(p.x - k.pos[j * 3]), std::fabs(p.y - k.pos[j * 3 + 1]),
                                std::fabs(p.z - k.pos[j * 3 + 2])});
            }
            worst_rot = std::max(worst_rot, rot);
            worst_pos = std::max(worst_pos, pos);
            printf("  sample %3u: frames %2u flags %2u | features %.2e | e2e rel %.2e | rot %.2e pos %.2e m\n", i,
                   win.frames, win.flags, fe, max_abs_diff(out, refout, 132) / max_abs(refout, 132), rot, pos);
        }
    }

    // Time per forward pass.
    std::vector<double> t;
    for (int i = 0; i < 20; i++) net.forward(cases[0].feat, root, pose);  // warm
    for (int i = 0; i < 600; i++) {
        const double t0 = now_us();
        net.forward(cases[i % cases.size()].feat, root, pose);
        t.push_back(now_us() - t0);
    }
    std::sort(t.begin(), t.end());
    double mean = 0;
    for (double v : t) mean += v;
    mean /= (double)t.size();

    const bool ok = worst_feat <= 1e-5 && worst_net_rel <= 1e-4 && worst_e2e_rel <= 1e-4 && worst_rot <= 1e-4 &&
                    worst_pos <= 1e-4 && bad_flags == 0;
    printf("features (C++ vs Python):     max abs %.3e (tolerance 1e-5)\n", worst_feat);
    printf("network  (C++ vs PyTorch):    max abs %.3e, max rel %.3e (tolerance 1e-4 rel)\n", worst_net_abs,
           worst_net_rel);
    printf("end to end (our features):    max rel %.3e\n", worst_e2e_rel);
    printf("body     (C++ vs Python FK):  rotation entries %.3e, positions %.3e m (tolerance 1e-4)\n", worst_rot,
           worst_pos);
    printf("flag/frame mismatches:        %d\n", bad_flags);
    printf("forward pass, 1 thread:       mean %.0f us, min %.0f, median %.0f, p99 %.0f, max %.0f (%zu runs)\n", mean,
           t.front(), t[t.size() / 2], t[t.size() * 99 / 100], t.back(), t.size());
    printf("%s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
