// A ps_3_0 bytecode patch: the shader's colour output decoded (rgb^2.2, alpha
// as written), for the linear pipeline's scene twins (hooks/linear_scene.hpp).
// Every oC0 write goes to a spare temp T; before the end token, T.rgb becomes
// |T.rgb|^2.2 (log, * 2.2, exp; 0 at 0) and T is moved to oC0. A
// `def cK, 2.2, 0, 0, 0` in the highest constant register (c223) is added
// after the version token. Pure token work, no D3D (native test:
// tools/test/test_ps_output_decode.cpp).
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace mc2vr::hooks::ps_output_decode {

// The patched bytecode, or empty when the shader can't take the patch: not
// ps_3_0, no oC0 write, no free temp, or its constants (direct, def or CTAB
// ranges) reach c223.
std::vector<uint32_t> patch(const uint32_t *code, size_t words);

} // namespace mc2vr::hooks::ps_output_decode
