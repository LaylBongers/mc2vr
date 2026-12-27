// Blocks and the wad container (docs/reverse_engineering/wad_format.md): the block payload, the
// "sges" deflate stream, the wad writer laid out as the stock wads, and a reader that finds a file
// through ASET as the engine does.
#pragma once

#include <array>
#include <cstdio>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "assets/common.hpp"

namespace mc2vr::assets {

inline constexpr std::uint32_t SECTOR = 0x8000;
inline constexpr std::uint32_t HEADER_AREA = 0x208000;   // stock: INDX/ASET/PTHS area

// The per-type-class salt table (36 u32) at 0x48 (identical in vz.wad, shell.wad, Loading.wad).
extern const Bytes TYPE_SALTS;
// The 258-byte marker after PTHS in vz.wad and shell.wad (= data/vz.bin); unread by the engine.
extern const std::string PTHS_TRAILER;

struct BlockFile {
    std::uint32_t name = 0, type = 0;
    Bytes data;
};

// Unpacked block: u32 count, {name hash, type hash, 0, size} per file, the files unaligned.
Bytes block_pack_files(const std::vector<BlockFile> &files);
std::vector<BlockFile> block_files(const Bytes &data);

// One "sges" stream: header, segment table, 64 KB raw-deflate segments (level 9), padded to whole
// sectors.
Bytes sges_pack(const Bytes &data);
// Its inverse (the segments inflated).
Bytes sges_unpack(const std::uint8_t *raw, std::size_t size);

struct WadBlock {
    std::string path;             // e.g. blocks\MC2VR\mc2vr_P000_Q3.block
    std::uint32_t p_index = 0;    // the P index (INDX word 1 bits 24+)
    std::vector<BlockFile> files;
};

struct WadAsset {
    std::uint32_t name = 0;
    std::array<std::uint16_t, 4> q{0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF};   // Q0..Q3 block indices or 0xFFFF
    std::uint32_t cls = 0;                                            // type class
};

// The wad: header page {FFCS, 2, 7, INDX, DATA, CSUM, ASET, PTHS, salts}, at 0x8000 INDX, ASET, PTHS
// (+ marker), blocks from 0x208000 on sector boundaries.
Bytes wad_write(const std::vector<WadBlock> &blocks, const std::vector<WadAsset> &assets);

// A wad on disk (ours or stock), read lazily.
class WadReader {
public:
    explicit WadReader(const std::string &path);
    ~WadReader();
    WadReader(const WadReader &) = delete;
    WadReader &operator=(const WadReader &) = delete;

    struct ChunkEntry {
        std::string tag;
        std::uint32_t a = 0, b = 0;
    };
    const std::string &path() const { return path_; }
    const std::vector<ChunkEntry> &chunks() const { return chunks_; }
    const ChunkEntry &chunk(std::string_view tag) const;
    const Bytes &salts() const { return salts_; }
    const std::vector<std::array<std::uint32_t, 3>> &index() const { return index_; }
    const std::vector<WadAsset> &assets() const { return assets_; }
    const std::vector<std::string> &paths() const { return paths_; }
    const std::string &trailer() const { return trailer_; }

    // Block i unpacked (the payload of block_files).
    Bytes block(std::size_t i) const;
    // A file by name hash through ASET, as the engine finds it: the asset's Q3 block (else its best
    // quality), then the file in that block. nullopt if absent.
    std::optional<Bytes> find_file(std::uint32_t name, std::uint32_t type = TYPE_MODEL) const;
    std::optional<Bytes> find_file(std::string_view name, std::uint32_t type = TYPE_MODEL) const
    {
        return find_file(hash_of(name), type);
    }
    // Every quality's file of that name and type, Q3 first, then Q2..Q0 (a split Model: the Q3
    // base file, then the GEOM-only files holding the rest of its meshes).
    std::vector<Bytes> find_files(std::uint32_t name, std::uint32_t type = TYPE_MODEL) const;
    // The same by quality: [q] = the Q<q> file, unset where the asset has none (a texture's tiers
    // hold different mip levels: texture.hpp).
    std::array<std::optional<Bytes>, 4> find_tiers(std::uint32_t name, std::uint32_t type) const;

private:
    Bytes read_at(std::uint64_t off, std::size_t n) const;
    std::string path_;
    std::FILE *f_ = nullptr;
    std::vector<ChunkEntry> chunks_;
    Bytes salts_;
    std::vector<std::array<std::uint32_t, 3>> index_;
    std::vector<WadAsset> assets_;
    std::vector<std::string> paths_;
    std::string trailer_;
};

// Every Model of the blocks whose path matches `regex` (case-insensitive) parsed and re-serialized
// through the data model, byte compared. Mismatches are reported through `report`.
struct RoundtripResult {
    int models = 0, identical = 0;
    std::vector<std::string> messages;
};
RoundtripResult roundtrip(const std::string &wad_path, const std::string &regex);

}  // namespace mc2vr::assets
