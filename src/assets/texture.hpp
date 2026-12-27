// The engine's `texture` files (type F011157A; docs/reverse_engineering/texture_format.md): a
// UCFX {NAME, INFO, BODY} in the asset's Q3 block holding the small mips, the larger mips in the
// Q2..Q0 blocks' BODY-only files. Read-only (the editor's viewport), plus a software DXT decoder.
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "assets/common.hpp"

namespace mc2vr::assets {

class WadReader;

// INFO's format word: a FourCC (DXT1, DXT3, DXT5) or a D3DFORMAT number.
inline constexpr std::uint32_t TEX_DXT1 = 0x31545844, TEX_DXT3 = 0x33545844, TEX_DXT5 = 0x35545844;
inline constexpr std::uint32_t TEX_A8R8G8B8 = 21;   // D3DFMT_A8R8G8B8: B, G, R, A bytes

// INFO, 0x22 bytes.
struct TextureInfo {
    std::uint16_t width = 0, height = 0, depth = 0, levels = 0;
    std::uint16_t sampler_flags = 0;   // TextureView samplerFlags (docs/reverse_engineering/texture_filtering.md)
    std::uint16_t type = 0;            // 1 = 2D, 2 = cube (6 faces)
    std::uint16_t u0c = 0;             // 1 world textures, 2 most UI images (meaning unread)
    std::uint32_t format = 0;
    float lod_bias = 0;                // 0, -1, -2, -3, -12; the fonts 1
    std::uint32_t size = 0;            // every level of every face
    std::array<std::uint16_t, 4> tier_levels{};   // [q]: the levels the Q<q> file holds (bit n = level n); 0xFFFF = all
    static constexpr std::size_t SIZE = 0x22;
};

struct Texture {
    std::string name;
    TextureInfo info;
    // Level 0 (the largest) first; a cube's face 0 only. Levels a tier didn't supply are absent:
    // `mips` holds the largest contiguous run ending at the smallest level, `first_level` its first.
    std::vector<Bytes> mips;
    int first_level = 0;
    int width(std::size_t mip) const { return std::max(1, info.width >> (first_level + int(mip))); }
    int height(std::size_t mip) const { return std::max(1, info.height >> (first_level + int(mip))); }
};

bool texture_compressed(std::uint32_t format);
// The bytes of one level of a 2D image (DXT: 4x4 blocks of 8 / 16 bytes; A8R8G8B8: 4 per pixel);
// 0 for a format it doesn't know.
std::size_t texture_level_size(std::uint32_t format, int width, int height);

// A texture from its tier files ([q] = the Q<q> file: WadReader::find_tiers). FormatError if the
// Q3 file isn't a texture or a tier's BODY doesn't match its levels.
Texture read_texture(const std::array<std::optional<Bytes>, 4> &tiers);
// A texture by name hash from a wad; nullopt if the wad doesn't hold it.
std::optional<Texture> find_texture(const WadReader &wad, std::uint32_t name);

// One level decoded to RGBA8 (rows top first); empty for a format it doesn't know.
std::vector<std::uint8_t> texture_rgba(std::uint32_t format, int width, int height, const Bytes &level);

}  // namespace mc2vr::assets
