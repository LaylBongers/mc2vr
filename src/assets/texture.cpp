#include "assets/texture.hpp"

#include <algorithm>
#include <cstring>

#include "assets/ucfx.hpp"
#include "assets/wad.hpp"

namespace mc2vr::assets {

bool texture_compressed(std::uint32_t format)
{
    return format == TEX_DXT1 || format == TEX_DXT3 || format == TEX_DXT5;
}

std::size_t texture_level_size(std::uint32_t format, int width, int height)
{
    std::size_t bw = std::size_t(std::max(1, (width + 3) / 4)), bh = std::size_t(std::max(1, (height + 3) / 4));
    switch (format) {
    case TEX_DXT1: return bw * bh * 8;
    case TEX_DXT3:
    case TEX_DXT5: return bw * bh * 16;
    case TEX_A8R8G8B8: return std::size_t(std::max(1, width)) * std::size_t(std::max(1, height)) * 4;
    default: return 0;
    }
}

namespace {

TextureInfo read_info(const Bytes &d)
{
    if (d.size() < TextureInfo::SIZE)
        throw FormatError("texture INFO: " + std::to_string(d.size()) + " bytes");
    Reader r(d);
    TextureInfo i;
    i.width = r.u16();
    i.height = r.u16();
    i.depth = r.u16();
    i.levels = r.u16();
    i.sampler_flags = r.u16();
    i.type = r.u16();
    i.u0c = r.u16();
    i.format = r.u32();
    std::uint32_t bias = r.u32();
    std::memcpy(&i.lod_bias, &bias, 4);
    i.size = r.u32();
    for (std::uint16_t &m : i.tier_levels)
        m = r.u16();
    return i;
}

const Bytes &body_of(const std::vector<Chunk> &roots)
{
    for (const Chunk &c : roots)
        if (c.tag == "BODY")
            return c.data;
    throw FormatError("texture without BODY");
}

}  // namespace

Texture read_texture(const std::array<std::optional<Bytes>, 4> &tiers)
{
    if (!tiers[3])
        throw FormatError("texture without its Q3 file");
    std::vector<Chunk> head = ucfx_read(*tiers[3], false);
    Texture t;
    const Chunk *info = nullptr;
    for (const Chunk &c : head) {
        if (c.tag == "NAME")
            t.name.assign(c.data.begin(), std::find(c.data.begin(), c.data.end(), std::uint8_t(0)));
        else if (c.tag == "INFO")
            info = &c;
    }
    if (!info)
        throw FormatError("texture without INFO");
    t.info = read_info(info->data);
    const TextureInfo &in = t.info;
    int levels = std::clamp(int(in.levels), 1, 16);
    int faces = in.type == 2 ? 6 : 1;
    std::vector<std::optional<Bytes>> level(static_cast<std::size_t>(levels));
    for (int q = 3; q >= 0; q--) {
        std::uint16_t mask = in.tier_levels[std::size_t(q)];
        if (!mask || !tiers[std::size_t(q)])
            continue;
        std::vector<Chunk> tier = q == 3 ? std::vector<Chunk>{} : ucfx_read(*tiers[std::size_t(q)], false);
        const Bytes &body = body_of(q == 3 ? head : tier);
        // the tier's levels, largest first; a cube's faces one after another (face order unverified)
        std::vector<int> held;
        std::size_t face_size = 0;
        for (int l = 0; l < levels; l++)
            if (mask == 0xFFFF || (mask >> l) & 1) {
                held.push_back(l);
                face_size += texture_level_size(in.format, std::max(1, in.width >> l), std::max(1, in.height >> l));
            }
        if (!face_size)
            throw FormatError("texture format " + hex8(in.format) + " not known");
        if (face_size * std::size_t(faces) != body.size())
            throw FormatError("texture " + t.name + ": Q" + std::to_string(q) + " BODY holds " +
                              std::to_string(body.size()) + " bytes, its levels " + std::to_string(face_size * std::size_t(faces)));
        std::size_t at = 0;
        for (int l : held) {
            std::size_t n = texture_level_size(in.format, std::max(1, in.width >> l), std::max(1, in.height >> l));
            level[std::size_t(l)] = Bytes(body.begin() + long(at), body.begin() + long(at + n));
            at += n;
        }
    }
    // the contiguous run of levels ending at the smallest
    int first = levels;
    while (first > 0 && level[std::size_t(first - 1)])
        first--;
    if (first == levels)
        throw FormatError("texture " + t.name + ": its smallest level is missing");
    t.first_level = first;
    for (int l = first; l < levels; l++)
        t.mips.push_back(std::move(*level[std::size_t(l)]));
    return t;
}

std::optional<Texture> find_texture(const WadReader &wad, std::uint32_t name)
{
    auto tiers = wad.find_tiers(name, TYPE_TEXTURE);
    if (!tiers[3])
        return std::nullopt;
    return read_texture(tiers);
}

namespace {

// a DXT colour block (8 bytes) into 16 RGBA pixels; `dxt1`: its 3-colour mode (c0 <= c1) has a
// transparent black
void colour_block(const std::uint8_t *b, bool dxt1, std::uint8_t out[16][4])
{
    std::uint16_t c0 = rd_u16(b), c1 = rd_u16(b + 2);
    std::uint8_t pal[4][4];
    auto rgb = [](std::uint16_t c, std::uint8_t *p) {
        p[0] = std::uint8_t(((c >> 11) & 31) * 255 / 31);
        p[1] = std::uint8_t(((c >> 5) & 63) * 255 / 63);
        p[2] = std::uint8_t((c & 31) * 255 / 31);
        p[3] = 255;
    };
    rgb(c0, pal[0]);
    rgb(c1, pal[1]);
    for (int k = 0; k < 3; k++) {
        if (c0 > c1 || !dxt1) {
            pal[2][k] = std::uint8_t((2 * pal[0][k] + pal[1][k]) / 3);
            pal[3][k] = std::uint8_t((pal[0][k] + 2 * pal[1][k]) / 3);
        } else {
            pal[2][k] = std::uint8_t((pal[0][k] + pal[1][k]) / 2);
            pal[3][k] = 0;
        }
    }
    pal[2][3] = 255;
    pal[3][3] = c0 > c1 || !dxt1 ? 255 : 0;
    std::uint32_t bits = rd_u32(b + 4);
    for (int p = 0; p < 16; p++)
        std::memcpy(out[p], pal[(bits >> (2 * p)) & 3], 4);
}

}  // namespace

std::vector<std::uint8_t> texture_rgba(std::uint32_t format, int width, int height, const Bytes &level)
{
    if (level.size() < texture_level_size(format, width, height) || !texture_level_size(format, width, height))
        return {};
    std::vector<std::uint8_t> out(std::size_t(width) * std::size_t(height) * 4);
    if (format == TEX_A8R8G8B8) {
        for (std::size_t p = 0; p < out.size(); p += 4) {
            out[p] = level[p + 2];
            out[p + 1] = level[p + 1];
            out[p + 2] = level[p];
            out[p + 3] = level[p + 3];
        }
        return out;
    }
    std::size_t block = format == TEX_DXT1 ? 8 : 16;
    int bw = std::max(1, (width + 3) / 4), bh = std::max(1, (height + 3) / 4);
    for (int by = 0; by < bh; by++)
        for (int bx = 0; bx < bw; bx++) {
            const std::uint8_t *b = &level[(std::size_t(by) * std::size_t(bw) + std::size_t(bx)) * block];
            std::uint8_t px[16][4];
            colour_block(format == TEX_DXT1 ? b : b + 8, format == TEX_DXT1, px);
            if (format == TEX_DXT3) {
                for (int p = 0; p < 16; p++)
                    px[p][3] = std::uint8_t(((b[p / 2] >> (4 * (p & 1))) & 15) * 17);
            } else if (format == TEX_DXT5) {
                std::uint8_t a[8] = {b[0], b[1]};
                for (int k = 2; k < 8; k++)
                    a[k] = a[0] > a[1] ? std::uint8_t(((8 - k) * a[0] + (k - 1) * a[1]) / 7)
                           : k < 6     ? std::uint8_t(((6 - k) * a[0] + (k - 1) * a[1]) / 5)
                           : k == 6    ? 0
                                       : 255;
                std::uint64_t bits = 0;
                for (int k = 0; k < 6; k++)
                    bits |= std::uint64_t(b[2 + k]) << (8 * k);
                for (int p = 0; p < 16; p++)
                    px[p][3] = a[(bits >> (3 * p)) & 7];
            }
            for (int p = 0; p < 16; p++) {
                int x = bx * 4 + (p & 3), y = by * 4 + (p >> 2);
                if (x < width && y < height)
                    std::memcpy(&out[(std::size_t(y) * std::size_t(width) + std::size_t(x)) * 4], px[p], 4);
            }
        }
    return out;
}

}  // namespace mc2vr::assets
