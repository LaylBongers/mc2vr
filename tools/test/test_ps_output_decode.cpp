// Native test for src/carrier/hooks/ps_output_decode.cpp (pure token work).
// Patches every pixel shader in a shader container and writes each result to
// <out dir>/<offset hex>.bin; tools/test/check_ps_output_decode.py then emulates
// original and patch (tools/shader_equiv.py) and checks rgb^2.2 / same alpha.
// Build + run (one line):
//   g++ -std=c++17 -I src/carrier tools/test/test_ps_output_decode.cpp src/carrier/hooks/ps_output_decode.cpp -o /tmp/test_ps_output_decode && /tmp/test_ps_output_decode <game>/data/shader3.bin /tmp/ps_decode_out
#include <cstdio>
#include <cstring>
#include <vector>

#include "hooks/ps_output_decode.hpp"

int main(int argc, char **argv)
{
    if (argc < 3) {
        std::fprintf(stderr, "usage: %s <shader3.bin> <out dir>\n", argv[0]);
        return 2;
    }
    FILE *f = std::fopen(argv[1], "rb");
    if (!f) return 2;
    std::vector<unsigned char> c;
    unsigned char buf[65536];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) c.insert(c.end(), buf, buf + n);
    std::fclose(f);
    uint32_t count;
    std::memcpy(&count, c.data(), 4);
    int patched = 0, refused = 0;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t e[4];
        std::memcpy(e, c.data() + 4 + 16 * i, 16);
        if (e[3] != 0) continue;  // pixel shaders only
        std::vector<uint32_t> code(e[2] / 4);
        std::memcpy(code.data(), c.data() + e[1], code.size() * 4);
        const std::vector<uint32_t> p = mc2vr::hooks::ps_output_decode::patch(code.data(), code.size());
        if (p.empty()) {
            refused++;
            continue;
        }
        char path[512];
        std::snprintf(path, sizeof path, "%s/%x.bin", argv[2], e[1]);
        FILE *o = std::fopen(path, "wb");
        if (!o) return 2;
        std::fwrite(p.data(), 4, p.size(), o);
        std::fclose(o);
        patched++;
    }
    std::printf("patched %d, refused %d\n", patched, refused);
    return 0;
}
