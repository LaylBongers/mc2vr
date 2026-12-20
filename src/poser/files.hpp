// The data files tools/egoposer_export.py writes (formats in its docstring;
// docs/poser_server.md "Files"). Derived from licensed models: they live
// under data/ (and the deploy dir), never in git.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "poser/mat3.hpp"

namespace mc2vr::poser {

struct Tensor {
    std::string name;
    std::vector<uint32_t> shape;
    std::vector<float> data;
};

// egoposer.weights. False + a reason in *err on any format problem.
bool load_weights(const std::wstring &path, std::vector<Tensor> &out, std::string *err);

// rest_joints.bin, with the quantities the feature builder derives from it.
struct Rest {
    int32_t parent[22];
    V3 joint[22];      // SMPL canonical frame (+x left, +y up, +z forward), metres
    V3 eye_mid;
    double sole_y = 0;
    // derived
    double eye_height = 0;   // eye_mid.y - sole_y
    double head_height = 0;  // joint 15 .y - sole_y
    V3 o_head;               // joint 15 - eye_mid (head frame)
    // The grip -> wrist mapping per hand (left, right), derived from the
    // template's hand (tools/egoposer_export.py bake_grip, docs/egoposer.md):
    // R_wrist = R_grip grip_rot, the wrist joint at p_grip + R_wrist grip_offset
    // (wrist frame, template metres).
    M3 grip_rot[2];
    V3 grip_offset[2];
};
bool load_rest(const std::wstring &path, Rest &out, std::string *err);

// Whole file into memory (false if unreadable).
bool read_file(const std::wstring &path, std::vector<uint8_t> &out);

} // namespace mc2vr::poser
