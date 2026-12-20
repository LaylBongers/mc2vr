#include "poser/files.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace mc2vr::poser {

bool read_file(const std::wstring &path, std::vector<uint8_t> &out)
{
    FILE *f = _wfopen(path.c_str(), L"rb");
    if (!f) return false;
    out.clear();
    uint8_t buf[1 << 16];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) out.insert(out.end(), buf, buf + n);
    fclose(f);
    return true;
}

namespace {

template <typename T> T rd(const std::vector<uint8_t> &b, size_t off)
{
    T v;
    memcpy(&v, b.data() + off, sizeof(T));
    return v;
}

bool fail(std::string *err, const char *what)
{
    if (err) *err = what;
    return false;
}

} // namespace

bool load_weights(const std::wstring &path, std::vector<Tensor> &out, std::string *err)
{
    std::vector<uint8_t> b;
    if (!read_file(path, b)) return fail(err, "cannot read file");
    if (b.size() < 32 || memcmp(b.data(), "MC2EGOWT", 8) != 0) return fail(err, "bad magic");
    if (rd<uint32_t>(b, 8) != 1) return fail(err, "unsupported version");
    const uint32_t count = rd<uint32_t>(b, 12), table = rd<uint32_t>(b, 16);
    if (count == 0 || count > 1024 || (uint64_t)table + 104ull * count > b.size()) return fail(err, "bad table");
    out.clear();
    for (uint32_t i = 0; i < count; i++) {
        const size_t e = table + 104ull * i;
        Tensor t;
        char name[65] = {};
        memcpy(name, b.data() + e, 64);
        t.name = name;
        const uint32_t ndim = rd<uint32_t>(b, e + 64);
        if (ndim == 0 || ndim > 4) return fail(err, "bad tensor rank");
        uint64_t numel = 1;
        for (uint32_t d = 0; d < ndim; d++) {
            t.shape.push_back(rd<uint32_t>(b, e + 68 + 4 * d));
            numel *= t.shape.back();
        }
        const uint64_t off = rd<uint64_t>(b, e + 88), n = rd<uint64_t>(b, e + 96);
        if (n != numel || off + n * 4 > b.size()) return fail(err, "bad tensor extent");
        t.data.resize(n);
        memcpy(t.data.data(), b.data() + off, n * 4);
        out.push_back(std::move(t));
    }
    return true;
}

bool load_rest(const std::wstring &path, Rest &r, std::string *err)
{
    std::vector<uint8_t> b;
    if (!read_file(path, b)) return fail(err, "cannot read file");
    if (b.size() < 8 || memcmp(b.data(), "MC2SMPLJ", 8) != 0) return fail(err, "bad magic");
    if (b.size() != 480 || rd<uint32_t>(b, 8) != 2 || rd<uint32_t>(b, 12) != 22) {
        return fail(err, "unsupported version (re-run tools/egoposer_export.py)");
    }
    for (int i = 0; i < 22; i++) {
        r.parent[i] = rd<int32_t>(b, 16 + 4 * i);
        if (i == 0 ? r.parent[i] != -1 : (r.parent[i] < 0 || r.parent[i] >= i)) return fail(err, "bad parents");
        r.joint[i] = {rd<float>(b, 104 + 12 * i), rd<float>(b, 108 + 12 * i), rd<float>(b, 112 + 12 * i)};
    }
    r.eye_mid = {rd<float>(b, 368), rd<float>(b, 372), rd<float>(b, 376)};
    r.sole_y = rd<float>(b, 380);
    r.eye_height = r.eye_mid.y - r.sole_y;
    r.head_height = r.joint[15].y - r.sole_y;
    r.o_head = r.joint[15] - r.eye_mid;
    for (int h = 0; h < 2; h++) {
        for (int i = 0; i < 9; i++) r.grip_rot[h].m[i / 3][i % 3] = rd<float>(b, 384 + 36 * h + 4 * i);
        r.grip_offset[h] = {rd<float>(b, 456 + 12 * h), rd<float>(b, 460 + 12 * h), rd<float>(b, 464 + 12 * h)};
        // A rotation (orthonormal, det +1) to float precision.
        const M3 &c = r.grip_rot[h];
        const M3 e = c * transpose(c);
        for (int i = 0; i < 3; i++)
            for (int j = 0; j < 3; j++)
                if (std::fabs(e.m[i][j] - (i == j ? 1.0 : 0.0)) > 1e-5) return fail(err, "grip rotation not orthonormal");
        if (dot(cross(c.col(0), c.col(1)), c.col(2)) < 0) return fail(err, "grip rotation is a reflection");
    }
    if (!(r.eye_height > 1.0 && r.eye_height < 2.5)) return fail(err, "implausible eye height");
    return true;
}

} // namespace mc2vr::poser
