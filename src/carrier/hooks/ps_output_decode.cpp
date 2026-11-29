// ps_output_decode — see ps_output_decode.hpp.

#include "hooks/ps_output_decode.hpp"

#include <cstring>

namespace mc2vr::hooks::ps_output_decode {

namespace {

// D3D9 shader tokens (d3d9types.h).
constexpr uint32_t kEnd = 0x0000FFFF, kPs30 = 0xFFFF0300;
constexpr uint32_t kOpMov = 1, kOpMul = 5, kOpExp = 14, kOpLog = 15, kOpDcl = 31, kOpDef = 81, kOpDefI = 48,
                   kOpDefB = 47, kOpComment = 0xFFFE;
constexpr uint32_t kRegTemp = 0, kRegConst = 2, kRegColorOut = 8;
constexpr int kMaxTemps = 32, kMaxConsts = 224;

uint32_t reg_type(uint32_t tok)
{
    return ((tok >> 28) & 7) | ((tok >> 8) & 0x18);
}

uint32_t with_type(uint32_t tok, uint32_t type)
{
    return (tok & ~0x70000000u & ~0x1800u) | ((type & 7) << 28) | ((type & 0x18) << 8);
}

// The highest float-constant register end (index + count) in the CTAB, or 0.
int ctab_const_end(const uint32_t *comment, uint32_t words)
{
    if (words < 8 || comment[0] != 0x42415443) return 0;  // 'CTAB'
    const auto *base = reinterpret_cast<const uint8_t *>(comment + 1);
    const uint32_t bytes = (words - 1) * 4;
    uint32_t count = 0, info = 0;
    std::memcpy(&count, base + 12, 4);
    std::memcpy(&info, base + 16, 4);
    int end = 0;
    for (uint32_t k = 0; k < count && info + 20 * (k + 1) <= bytes; k++) {
        uint16_t set = 0, index = 0, n = 0;
        std::memcpy(&set, base + info + 20 * k + 4, 2);
        std::memcpy(&index, base + info + 20 * k + 6, 2);
        std::memcpy(&n, base + info + 20 * k + 8, 2);
        if (set == 2 && index + n > end) end = index + n;  // D3DXRS_FLOAT4
    }
    return end;
}

// The twin's bytecode: every oC0 write goes to a spare temp T; before the end
// token, T.rgb is decoded (log, * 2.2, exp: |x|^2.2, 0 at 0) and T moved to
// oC0. A `def cK, 2.2, 0, 0, 0` in the highest free constant is added after the
// version token. Empty when the shader can't take it.
} // namespace

std::vector<uint32_t> patch(const uint32_t *code, size_t words)
{
    std::vector<uint32_t> out;
    if (words < 2 || code[0] != kPs30) return out;
    int maxTemp = -1, constEnd = 0;
    bool writesOc0 = false;
    size_t endAt = 0;
    for (size_t i = 1; i < words;) {
        const uint32_t t = code[i];
        if (t == kEnd) {
            endAt = i;
            break;
        }
        const uint32_t op = t & 0xFFFF;
        if (op == kOpComment) {
            const uint32_t n = (t >> 16) & 0x7FFF;
            if (i + 1 + n > words) return out;
            const int e = ctab_const_end(code + i + 1, n);
            if (e > constEnd) constEnd = e;
            i += 1 + n;
            continue;
        }
        const uint32_t n = (t >> 24) & 0xF;
        if (i + 1 + n > words) return out;
        if (op == kOpDef || op == kOpDefI || op == kOpDefB) {
            if (op == kOpDef && reg_type(code[i + 1]) == kRegConst) {
                const int r = (int)(code[i + 1] & 0x7FF) + 1;
                if (r > constEnd) constEnd = r;
            }
        } else if (op != kOpDcl) {
            for (uint32_t k = 1; k <= n; k++) {
                const uint32_t p = code[i + k];
                const uint32_t rt = reg_type(p);
                const int r = (int)(p & 0x7FF);
                if (rt == kRegTemp && r > maxTemp) maxTemp = r;
                if (rt == kRegConst && r + 1 > constEnd) constEnd = r + 1;
                if (rt == kRegColorOut && r == 0) writesOc0 = true;
            }
        }
        i += 1 + n;
    }
    const int temp = maxTemp + 1, konst = kMaxConsts - 1;
    if (endAt == 0 || !writesOc0 || temp >= kMaxTemps || constEnd > konst) return out;

    out.reserve(words + 40);
    out.push_back(code[0]);
    const float two2 = 2.2f, zero = 0.0f;
    uint32_t f22 = 0, f0 = 0;
    std::memcpy(&f22, &two2, 4);
    std::memcpy(&f0, &zero, 4);
    out.insert(out.end(), {(5u << 24) | kOpDef, 0xA00F0000u | (uint32_t)konst, f22, f0, f0, f0});
    for (size_t i = 1; i < endAt;) {
        const uint32_t t = code[i];
        const uint32_t op = t & 0xFFFF;
        const uint32_t n = op == kOpComment ? ((t >> 16) & 0x7FFF) : ((t >> 24) & 0xF);
        out.push_back(t);
        for (uint32_t k = 1; k <= n; k++) {
            uint32_t p = code[i + k];
            const bool operand = op != kOpComment && op != kOpDcl && op != kOpDef && op != kOpDefI && op != kOpDefB;
            if (operand && reg_type(p) == kRegColorOut && (p & 0x7FF) == 0) {
                p = with_type(p, kRegTemp);
                p = (p & ~0x7FFu) | (uint32_t)temp;
            }
            out.push_back(p);
        }
        i += 1 + n;
    }
    const uint32_t T = (uint32_t)temp, K = (uint32_t)konst;
    const uint32_t comp[3][2] = {{1u << 16, 0x00u << 16}, {2u << 16, 0x55u << 16}, {4u << 16, 0xAAu << 16}};
    for (const auto &c : comp) out.insert(out.end(), {(2u << 24) | kOpLog, 0x80000000u | c[0] | T, 0x80000000u | c[1] | T});
    out.insert(out.end(), {(3u << 24) | kOpMul, 0x80070000u | T, 0x80E40000u | T, 0xA0000000u | K});
    for (const auto &c : comp) out.insert(out.end(), {(2u << 24) | kOpExp, 0x80000000u | c[0] | T, 0x80000000u | c[1] | T});
    out.insert(out.end(), {(2u << 24) | kOpMov, 0x800F0800u, 0x80E40000u | T});
    out.push_back(kEnd);
    return out;
}

} // namespace mc2vr::hooks::ps_output_decode
