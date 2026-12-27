#include "assets/wad.hpp"

#include <regex>

#include <zlib.h>

#include "assets/model.hpp"

namespace mc2vr::assets {

namespace {

Bytes from_hex(std::string_view h)
{
    Bytes out;
    for (std::size_t i = 0; i + 1 < h.size(); i += 2)
        out.push_back(std::uint8_t(std::stoi(std::string(h.substr(i, 2)), nullptr, 16)));
    return out;
}

int seek64(std::FILE *f, std::uint64_t off)
{
#ifdef _WIN32
    return _fseeki64(f, static_cast<__int64>(off), SEEK_SET);
#else
    return fseeko(f, static_cast<off_t>(off), SEEK_SET);
#endif
}

}  // namespace

const Bytes TYPE_SALTS = from_hex(
    "a8d846fa28870e149ad33171e2540a8ff8ab0a3b3ef15e66d0f653f778e9e5395a5422c1541ab8e6874ddfe8c7597320"
    "4e900b60143c27e5612d98dece7ae799556516185dc34756bc8d0bfa5042725b862f613410ca8b9f5c81021620830efe"
    "f247ceacc4307d4dd52948ea7a1511f01463febc5abd08567f8010636adfb9590793567c7103e7ecbb49f61c80864942");

const std::string PTHS_TRAILER =
    "xa37dd45ffe100bfffcc9753aabac325f07cb3fa231144fe2e33ae4783feead2b8a73ff021fac326df0ef9753ab9cdf6"
    "573ddff0312fab0b0ff39779eaff312a4f5de65892ffee33a44569bebf21f66d22e54a22347efd375981188743afd99b"
    "aacc342d88a99321235798725fedcbf43252669dade32415fee89da543bf23d4ex";

// ---- blocks ----------------------------------------------------------------------------------

Bytes block_pack_files(const std::vector<BlockFile> &files)
{
    Writer w;
    w.u32(std::uint32_t(files.size()));
    for (const BlockFile &f : files) {
        w.u32(f.name);
        w.u32(f.type);
        w.u32(0);
        w.u32(std::uint32_t(f.data.size()));
    }
    for (const BlockFile &f : files)
        w.bytes(f.data);
    return std::move(w.out);
}

std::vector<BlockFile> block_files(const Bytes &data)
{
    Reader r(data);
    std::uint32_t n = r.u32();
    std::uint64_t pos = 4 + 16ull * n;
    std::vector<BlockFile> out;
    out.reserve(n);
    for (std::uint32_t k = 0; k < n; k++) {
        BlockFile f;
        f.name = r.u32();
        f.type = r.u32();
        r.u32();   // 0, except in P001+ blocks
        std::uint32_t size = r.u32();
        if (pos + size > data.size())
            throw FormatError("block file past the end");
        f.data.assign(data.begin() + std::ptrdiff_t(pos), data.begin() + std::ptrdiff_t(pos + size));
        pos += size;
        out.push_back(std::move(f));
    }
    if (pos != data.size())
        throw FormatError("block size");
    return out;
}

// ---- sges ------------------------------------------------------------------------------------

namespace {

// Raw deflate, level 9, window 15, memLevel 8, one fixed call sequence (Z_NO_FLUSH over all input,
// then Z_FINISH): with the vendored zlib, the same bytes on every platform.
Bytes deflate_raw(const std::uint8_t *data, std::size_t n)
{
    z_stream z{};
    if (deflateInit2(&z, 9, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) != Z_OK)
        throw Error("deflateInit2 failed");
    Bytes out;
    std::uint8_t buf[0x8000];
    z.next_in = const_cast<Bytef *>(data);
    z.avail_in = uInt(n);
    for (int flush : {Z_NO_FLUSH, Z_FINISH}) {
        int ret;
        do {
            z.next_out = buf;
            z.avail_out = sizeof buf;
            ret = deflate(&z, flush);
            if (ret == Z_STREAM_ERROR) {
                deflateEnd(&z);
                throw Error("deflate failed");
            }
            out.insert(out.end(), buf, buf + (sizeof buf - z.avail_out));
        } while (flush == Z_NO_FLUSH ? (z.avail_in > 0 || z.avail_out == 0) : ret != Z_STREAM_END);
    }
    deflateEnd(&z);
    return out;
}

Bytes inflate_raw(const std::uint8_t *data, std::size_t n)
{
    z_stream z{};
    if (inflateInit2(&z, -15) != Z_OK)
        throw Error("inflateInit2 failed");
    Bytes out;
    std::uint8_t buf[0x10000];
    z.next_in = const_cast<Bytef *>(data);
    z.avail_in = uInt(n);
    int ret;
    do {
        z.next_out = buf;
        z.avail_out = sizeof buf;
        ret = inflate(&z, Z_NO_FLUSH);
        if (ret != Z_OK && ret != Z_STREAM_END) {
            inflateEnd(&z);
            throw FormatError("inflate failed");
        }
        out.insert(out.end(), buf, buf + (sizeof buf - z.avail_out));
        if (ret == Z_OK && z.avail_in == 0 && z.avail_out != 0)
            break;   // truncated stream: take what there is (as zlib.decompress would fail; checked by size)
    } while (ret != Z_STREAM_END);
    inflateEnd(&z);
    return out;
}

}  // namespace

Bytes sges_pack(const Bytes &data)
{
    std::vector<std::pair<std::size_t, std::size_t>> segs;   // (offset, size)
    for (std::size_t i = 0; i < data.size(); i += 0x10000)
        segs.emplace_back(i, std::min<std::size_t>(0x10000, data.size() - i));
    if (segs.empty())
        segs.emplace_back(0, 0);
    std::size_t hdr_end = 16 + 8 * segs.size();
    std::size_t pos = (hdr_end + 15) & ~std::size_t(15);
    Writer table, body;
    body.zeros(pos - hdr_end);
    for (auto [off, size] : segs) {
        const std::uint8_t *s = data.data() + off;
        Bytes z = deflate_raw(s, size);
        Bytes payload;
        std::uint32_t entry_off;
        if (z.size() < size && z.size() < 0x10000) {
            payload = std::move(z);
            entry_off = std::uint32_t(pos | 1);
        } else {
            payload.assign(s, s + size);
            entry_off = std::uint32_t(pos);
        }
        table.u16(std::uint16_t(payload.size() & 0xFFFF));
        table.u16(std::uint16_t(size & 0xFFFF));
        table.u32(entry_off);
        body.bytes(payload);
        std::size_t pad = (16 - payload.size() % 16) % 16;
        body.zeros(pad);
        pos += payload.size() + pad;
    }
    Writer out;
    out.str("sges");
    out.u16(4);
    out.u16(std::uint16_t(segs.size()));
    out.u32(std::uint32_t(data.size()));
    out.u32(std::uint32_t(pos));
    out.bytes(table.out);
    out.bytes(body.out);
    if (out.out.size() != pos)
        throw Error("sges layout");
    out.zeros((SECTOR - out.out.size() % SECTOR) % SECTOR);
    return std::move(out.out);
}

Bytes sges_unpack(const std::uint8_t *raw, std::size_t size)
{
    if (size < 16 || std::memcmp(raw, "sges", 4) != 0)
        throw FormatError("not a sges stream");
    std::uint16_t n = rd_u16(raw + 6);
    std::uint32_t full = rd_u32(raw + 8), total = rd_u32(raw + 12);
    Bytes out;
    out.reserve(full);
    for (std::uint32_t s = 0; s < n; s++) {
        if (16 + 8ull * (s + 1) > size)
            throw FormatError("sges table");
        const std::uint8_t *e = raw + 16 + 8 * s;
        std::size_t zs = rd_u16(e), us = rd_u16(e + 2);
        std::uint32_t off = rd_u32(e + 4);
        if (zs == 0) zs = 0x10000;
        if (us == 0) us = 0x10000;
        std::size_t start = off & ~1u;
        if (start > size)
            throw FormatError("sges segment past the end");
        std::size_t len = std::min(zs, size - start);
        if (off & 1) {
            Bytes seg = inflate_raw(raw + start, len);
            out.insert(out.end(), seg.begin(), seg.end());
        } else {
            out.insert(out.end(), raw + start, raw + start + len);
        }
    }
    if (out.size() != full || total > size)
        throw FormatError("sges size");
    return out;
}

// ---- wad -------------------------------------------------------------------------------------

Bytes wad_write(const std::vector<WadBlock> &blocks, const std::vector<WadAsset> &assets)
{
    struct Indx {
        std::uint32_t w0, w1, w2;
    };
    std::vector<Indx> indx;
    Bytes data;
    std::size_t max_files = 0;
    std::uint32_t sector = HEADER_AREA / SECTOR;
    for (const WadBlock &b : blocks) {
        Bytes unpacked = block_pack_files(b.files);
        Bytes raw = sges_pack(unpacked);
        std::uint32_t n_sect = std::uint32_t(raw.size() / SECTOR);
        // bits 16-30: resident size in 4 KB pages, ceil per Model file (other types count 0)
        std::uint64_t pages = 0;
        for (const BlockFile &f : b.files)
            if (f.type == TYPE_MODEL)
                pages += (f.data.size() + 4095) / 4096;
        if (n_sect >= 0x10000 || pages >= 0x8000)
            throw Error("block too large: " + b.path);
        std::uint32_t usect = std::uint32_t((unpacked.size() + SECTOR - 1) / SECTOR);
        indx.push_back({sector, (b.p_index << 24) | usect, 0x80000000u | std::uint32_t(pages << 16) | n_sect});
        data.insert(data.end(), raw.begin(), raw.end());
        sector += n_sect;
        max_files = std::max(max_files, b.files.size());
    }
    Writer meta;
    std::uint32_t off_indx = SECTOR;
    for (const Indx &e : indx) {
        meta.u32(e.w0);
        meta.u32(e.w1);
        meta.u32(e.w2);
    }
    std::uint32_t off_aset = SECTOR + std::uint32_t(meta.out.size());
    for (const WadAsset &a : assets) {
        meta.u32(a.name);
        for (auto q : a.q) meta.u16(q);
        meta.u32(a.cls);
    }
    std::uint32_t off_pths = SECTOR + std::uint32_t(meta.out.size());
    for (const WadBlock &b : blocks) {
        meta.str(b.path);
        meta.u8(0);
    }
    meta.str(PTHS_TRAILER);
    meta.u8(0);
    if (SECTOR + meta.out.size() > HEADER_AREA)
        throw Error("wad header area full");
    // CSUM: {value, count}: count = the most files in one block; value: ours a CRC of INDX+ASET+PTHS.
    std::uint32_t csum_value = ucfx_csum(meta.out);
    Writer hdr;
    hdr.str("FFCS");
    hdr.u32(2);
    hdr.u32(7);
    auto entry = [&](const char *tag, std::uint32_t a, std::uint32_t b) {
        hdr.str(tag);
        hdr.u32(a);
        hdr.u32(b);
    };
    entry("INDX", off_indx, std::uint32_t(indx.size()));
    entry("DATA", HEADER_AREA, std::uint32_t(TYPE_SALTS.size() / 4));
    entry("CSUM", csum_value, std::uint32_t(max_files));
    entry("ASET", off_aset, std::uint32_t(assets.size()));
    entry("PTHS", off_pths, std::uint32_t(blocks.size()));
    hdr.bytes(TYPE_SALTS);
    Bytes out(HEADER_AREA, 0);
    std::memcpy(out.data(), hdr.out.data(), hdr.out.size());
    std::memcpy(out.data() + SECTOR, meta.out.data(), meta.out.size());
    out.insert(out.end(), data.begin(), data.end());
    return out;
}

// ---- reader ----------------------------------------------------------------------------------

WadReader::WadReader(const std::string &path) : path_(path)
{
    f_ = std::fopen(path.c_str(), "rb");
    if (!f_)
        throw Error("cannot open " + path);
    Bytes h = read_at(0, 0x48 + 0x90);
    if (std::memcmp(h.data(), "FFCS", 4) != 0 || rd_u32(&h[4]) != 2 || rd_u32(&h[8]) != 7)
        throw FormatError(path + ": not a wad (FFCS 2 7)");
    static const char *want[] = {"INDX", "DATA", "CSUM", "ASET", "PTHS"};
    for (int i = 0; i < 5; i++) {
        const std::uint8_t *p = &h[12 + 12 * i];
        chunks_.push_back({std::string(reinterpret_cast<const char *>(p), 4), rd_u32(p + 4), rd_u32(p + 8)});
        if (chunks_.back().tag != want[i])
            throw FormatError(path + ": header chunk order");
    }
    std::uint32_t nsalt = chunk("DATA").b;
    salts_ = read_at(0x48, 4 * std::size_t(nsalt));
    {
        auto [off, n] = std::pair{chunk("INDX").a, chunk("INDX").b};
        Bytes b = read_at(off, 12 * std::size_t(n));
        for (std::uint32_t i = 0; i < n; i++)
            index_.push_back({rd_u32(&b[12 * i]), rd_u32(&b[12 * i + 4]), rd_u32(&b[12 * i + 8])});
    }
    {
        auto [off, n] = std::pair{chunk("ASET").a, chunk("ASET").b};
        Bytes b = read_at(off, 16 * std::size_t(n));
        for (std::uint32_t i = 0; i < n; i++) {
            const std::uint8_t *p = &b[16 * i];
            WadAsset a;
            a.name = rd_u32(p);
            for (int k = 0; k < 4; k++)
                a.q[k] = rd_u16(p + 4 + 2 * k);
            a.cls = rd_u32(p + 12);
            assets_.push_back(a);
        }
    }
    {
        auto [off, n] = std::pair{chunk("PTHS").a, chunk("PTHS").b};
        std::size_t len = std::min<std::uint64_t>(std::uint64_t(n) * 260 + 300, std::uint64_t(chunk("DATA").a) - off);
        Bytes raw = read_at(off, len);
        std::vector<std::string> parts;
        std::string cur;
        for (std::uint8_t c : raw) {
            if (c == 0) {
                parts.push_back(cur);
                cur.clear();
            } else {
                cur.push_back(char(c));
            }
        }
        parts.push_back(cur);
        if (parts.size() <= n)
            throw FormatError(path + ": PTHS");
        paths_.assign(parts.begin(), parts.begin() + n);
        trailer_ = parts[n];
    }
}

WadReader::~WadReader()
{
    if (f_)
        std::fclose(f_);
}

const WadReader::ChunkEntry &WadReader::chunk(std::string_view tag) const
{
    for (const ChunkEntry &c : chunks_)
        if (c.tag == tag)
            return c;
    throw FormatError("no header chunk " + std::string(tag));
}

Bytes WadReader::read_at(std::uint64_t off, std::size_t n) const
{
    Bytes b(n);
    if (seek64(f_, off) != 0)
        throw Error(path_ + ": seek failed");
    std::size_t got = std::fread(b.data(), 1, n, f_);
    b.resize(got);
    return b;
}

Bytes WadReader::block(std::size_t i) const
{
    const auto &[w0, w1, w2] = index_.at(i);
    Bytes raw = read_at(std::uint64_t(w0 & 0x3FFFF) * SECTOR, std::size_t(w2 & 0xFFFF) * SECTOR);
    return sges_unpack(raw.data(), raw.size());
}

std::optional<Bytes> WadReader::find_file(std::uint32_t h, std::uint32_t type) const
{
    for (const WadAsset &a : assets_) {
        if (a.name != h)
            continue;
        for (int k = 3; k >= 0; k--) {
            if (a.q[k] == 0xFFFF)
                continue;
            for (BlockFile &f : block_files(block(a.q[k])))
                if (f.name == h && f.type == type)
                    return std::move(f.data);
        }
    }
    return std::nullopt;
}

std::array<std::optional<Bytes>, 4> WadReader::find_tiers(std::uint32_t h, std::uint32_t type) const
{
    std::array<std::optional<Bytes>, 4> out;
    for (const WadAsset &a : assets_) {
        if (a.name != h)
            continue;
        bool any = false;
        for (int k = 3; k >= 0; k--) {
            if (a.q[std::size_t(k)] == 0xFFFF)
                continue;
            for (BlockFile &f : block_files(block(a.q[std::size_t(k)])))
                if (f.name == h && f.type == type) {
                    out[std::size_t(k)] = std::move(f.data);
                    any = true;
                    break;
                }
        }
        if (any)
            break;
    }
    return out;
}
std::vector<Bytes> WadReader::find_files(std::uint32_t h, std::uint32_t type) const
{
    std::vector<Bytes> out;
    auto tiers = find_tiers(h, type);
    for (int k = 3; k >= 0; k--)
        if (tiers[std::size_t(k)])
            out.push_back(std::move(*tiers[std::size_t(k)]));
    return out;
}

RoundtripResult roundtrip(const std::string &wad_path, const std::string &pattern)
{
    WadReader w(wad_path);
    std::regex rx(pattern, std::regex::icase | std::regex::ECMAScript);
    RoundtripResult res;
    for (std::size_t i = 0; i < w.paths().size(); i++) {
        const std::string &p = w.paths()[i];
        if (!std::regex_search(p, rx))
            continue;
        for (const BlockFile &f : block_files(w.block(i))) {
            if (f.type != TYPE_MODEL)
                continue;
            res.models++;
            Bytes out;
            try {
                out = Model::read(f.data).serialize();
            } catch (const Error &e) {
                std::string tail;
                for (std::size_t k = f.data.size() >= 12 ? f.data.size() - 12 : 0; k < f.data.size(); k++) {
                    char b[4];
                    std::snprintf(b, sizeof b, "%02x", f.data[k]);
                    tail += b;
                }
                res.messages.push_back("  " + p + " " + hex8(f.name) + ": parse failed: " + e.what() + " (tail " + tail +
                                       ", " + std::to_string(f.data.size()) + " B)");
                continue;
            }
            if (out == f.data) {
                res.identical++;
            } else {
                std::size_t k = 0, n = std::min(out.size(), f.data.size());
                while (k < n && out[k] == f.data[k])
                    k++;
                res.messages.push_back("  " + p + " " + hex8(f.name) + ": DIFFERS at " + (k < n ? std::to_string(k) : "the end") +
                                       " (" + std::to_string(f.data.size()) + " vs " + std::to_string(out.size()) + " B)");
            }
        }
    }
    return res;
}

}  // namespace mc2vr::assets
