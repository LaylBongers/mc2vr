#include "assets/common.hpp"

#include <zlib.h>

namespace mc2vr::assets {

std::uint32_t name_hash(std::string_view bytes)
{
    std::uint32_t h = 0x811C9DC5u;
    for (unsigned char c : bytes) {
        // c | 0x20, sign-extended as the engine's signed char
        std::uint32_t v = std::uint32_t(std::int32_t(std::int8_t(c | 0x20)));
        h = (h ^ v) * 0x01000193u;
    }
    return (h ^ 0x2Au) * 0x01000193u;
}

bool is_hex8(std::string_view s)
{
    if (s.size() != 8)
        return false;
    for (char c : s)
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')))
            return false;
    return true;
}

std::uint32_t hash_of(std::string_view name)
{
    if (is_hex8(name))
        return std::uint32_t(std::stoul(std::string(name), nullptr, 16));
    return name_hash(name);
}

std::string hex8(std::uint32_t v)
{
    static const char *digits = "0123456789ABCDEF";
    std::string s(8, '0');
    for (int i = 7; i >= 0; i--, v >>= 4)
        s[i] = digits[v & 15];
    return s;
}

std::string latin1_to_utf8(std::string_view s)
{
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        if (c < 0x80) {
            out.push_back(char(c));
        } else {
            out.push_back(char(0xC0 | (c >> 6)));
            out.push_back(char(0x80 | (c & 0x3F)));
        }
    }
    return out;
}

std::string latin1_lower(std::string_view s)
{
    std::string out(s);
    for (char &ch : out) {
        unsigned char c = static_cast<unsigned char>(ch);
        if ((c >= 'A' && c <= 'Z') || (c >= 0xC0 && c <= 0xDE && c != 0xD7))
            ch = char(c + 0x20);
    }
    return out;
}

std::string ascii_lower(std::string_view s)
{
    std::string out(s);
    for (char &c : out)
        if (c >= 'A' && c <= 'Z')
            c = char(c + 0x20);
    return out;
}

std::uint32_t ucfx_csum(const std::uint8_t *data, std::size_t size)
{
    // zlib's crc32 inverts in and out; starting from ~0 and inverting the result leaves the raw CRC.
    uLong crc = 0xFFFFFFFFul;
    while (size > 0) {
        uInt n = size > 0x40000000u ? 0x40000000u : uInt(size);
        crc = ::crc32(crc, data, n);
        data += n;
        size -= n;
    }
    return std::uint32_t(crc ^ 0xFFFFFFFFul);
}

}  // namespace mc2vr::assets
