// EgoPoser's network, our own fp32 forward pass on the CPU (docs/egoposer.md
// "Network", docs/poser_server.md "Inference"). It starts at the embedding:
// the input is the preprocessed 80 x 60 window (features.hpp).
//
//   tokens  t_i = E(x[40+i]) + E(x[2i]), i < 40       (SlowFast, one shared Linear 60->256)
//   3x      post-norm TransformerEncoderLayer(256, 8 heads, FFN 2048, ReLU)
//   last token -> root_orient MLP (256->256->6), pose_body MLP (256->256->126)
//
// The last layer runs only the newest token's query (its attention, FFN and
// norms): the output reads nothing else.
//
// Built with AVX2 + FMA (this file only): call cpu_supported() before
// anything here.
#pragma once

#include <string>
#include <vector>

#include "poser/files.hpp"

namespace mc2vr::poser {

inline constexpr int kFrames = 80, kFeatures = 60, kTokens = 40, kWidth = 256, kHeads = 8, kFfn = 2048;

// AVX2 + FMA present (this function itself is plain x86-64).
bool cpu_supported();

class Net {
public:
    // From the exported tensors; false + reason on a missing/misshaped tensor.
    bool load(const std::vector<Tensor> &tensors, std::string *err);

    // feat: [80][60] row-major. root: 6D, pose: 21 x 6D (the repo's outputs).
    void forward(const float *feat, float root[6], float pose[126]);

    // A packed Linear: weight [N][K] (torch) as 16-column panels
    // [ceil(N/16)][K][16], zero-padded; bias padded to the panels.
    struct Linear {
        int n = 0, k = 0;
        std::vector<float> panel;
        std::vector<float> bias;
    };

private:
    struct Layer {
        Linear in_proj, out_proj, ff1, ff2;
        std::vector<float> ln1_w, ln1_b, ln2_w, ln2_b;
    };
    Linear embed_;
    Layer layer_[3];
    Linear root1_, root2_, pose1_, pose2_;

    // scratch
    std::vector<float> x_, slow_, fast_, qkv_, att_, tmp_, hid_;
};

} // namespace mc2vr::poser
