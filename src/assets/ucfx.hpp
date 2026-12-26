// UCFX chunk trees (docs/reverse_engineering/tdb_format.md "UCFX", asset_pipeline.md): the
// container of Models, textures, scripts and the template database. formats.py's Chunk,
// ucfx_read, ucfx_write.
#pragma once

#include <string>
#include <vector>

#include "assets/common.hpp"

namespace mc2vr::assets {

// A UCFX entry: a leaf with data, or a group with kids (offset -1, size 0 on disk).
struct Chunk {
    std::string tag;   // 4 bytes, latin-1
    bool group = false;
    Bytes data;
    std::vector<Chunk> kids;

    static Chunk leaf(std::string tag, Bytes data)
    {
        Chunk c;
        c.tag = std::move(tag);
        c.data = std::move(data);
        return c;
    }
    static Chunk node(std::string tag, std::vector<Chunk> kids)
    {
        Chunk c;
        c.tag = std::move(tag);
        c.group = true;
        c.kids = std::move(kids);
        return c;
    }
    // The first child of that tag (FormatError if none).
    const Chunk &kid(std::string_view tag) const;
    Chunk &kid(std::string_view tag);
    const Chunk *find(std::string_view tag) const;
};

// Header {"UCFX", data base, 0, 0, entry count}, 20-byte entries {tag, offset from the base, size,
// siblings left, descendant count}, the data, then {"CSUM", crc}. Returns the root list. `check`:
// require and verify the CSUM trailer.
std::vector<Chunk> ucfx_read(const std::uint8_t *data, std::size_t size, bool check = true);
inline std::vector<Chunk> ucfx_read(const Bytes &b, bool check = true) { return ucfx_read(b.data(), b.size(), check); }

// Inverse of ucfx_read: entries depth-first, leaf data back to back in entry order (no
// alignment, as the stock files), then the CSUM trailer.
Bytes ucfx_write(const std::vector<Chunk> &roots);

}  // namespace mc2vr::assets
