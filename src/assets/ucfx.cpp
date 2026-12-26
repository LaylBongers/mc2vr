#include "assets/ucfx.hpp"

namespace mc2vr::assets {

const Chunk *Chunk::find(std::string_view t) const
{
    for (const Chunk &k : kids)
        if (k.tag == t)
            return &k;
    return nullptr;
}

const Chunk &Chunk::kid(std::string_view t) const
{
    if (const Chunk *k = find(t))
        return *k;
    throw FormatError("chunk " + tag + ": no " + std::string(t) + " child");
}

Chunk &Chunk::kid(std::string_view t)
{
    return const_cast<Chunk &>(static_cast<const Chunk *>(this)->kid(t));
}

namespace {

struct Entry {
    std::string tag;
    std::uint32_t off, size, left, desc;
};

}  // namespace

std::vector<Chunk> ucfx_read(const std::uint8_t *f, std::size_t size, bool check)
{
    if (size < 0x14 || std::memcmp(f, "UCFX", 4) != 0)
        throw FormatError("not a UCFX file");
    std::uint32_t base = rd_u32(f + 4), z0 = rd_u32(f + 8), z1 = rd_u32(f + 12), n = rd_u32(f + 16);
    if (z0 != 0 || z1 != 0 || std::uint64_t(base) != 0x14 + 20ull * n || base > size)
        throw FormatError("UCFX header");
    std::vector<Entry> ents(n);
    for (std::uint32_t i = 0; i < n; i++) {
        const std::uint8_t *p = f + 0x14 + 20 * i;
        ents[i] = {std::string(reinterpret_cast<const char *>(p), 4), rd_u32(p + 4), rd_u32(p + 8),
                   rd_u32(p + 12), rd_u32(p + 16)};
    }

    // siblings-left check
    struct CheckLeft {
        const std::vector<Entry> &e;
        void operator()(std::uint64_t lo, std::uint64_t hi) const
        {
            std::vector<std::uint64_t> idx;
            std::uint64_t i = lo;
            while (i < hi) {
                if (i >= e.size())
                    throw FormatError("UCFX descendant count");
                idx.push_back(i);
                i += 1 + std::uint64_t(e[i].desc);
            }
            for (std::size_t r = 0; r < idx.size(); r++) {
                const Entry &k = e[idx[r]];
                if (k.left != idx.size() - 1 - r)
                    throw FormatError("UCFX siblings left at entry " + std::to_string(idx[r]));
                if (k.off == 0xFFFFFFFFu)
                    (*this)(idx[r] + 1, idx[r] + 1 + k.desc);
            }
        }
    };
    CheckLeft{ents}(0, n);

    std::uint64_t data_end = base;
    for (const Entry &e : ents)
        if (e.off != 0xFFFFFFFFu)
            data_end += e.size;

    struct Parse {
        const std::vector<Entry> &e;
        const std::uint8_t *f;
        std::size_t size;
        std::uint32_t base;
        std::size_t operator()(std::size_t i, Chunk &out) const
        {
            const Entry &x = e[i];
            if (x.off == 0xFFFFFFFFu) {
                if (x.size != 0)
                    throw FormatError("UCFX group with a size");
                out.tag = x.tag;
                out.group = true;
                std::size_t j = i + 1, end = i + 1 + x.desc;
                while (j < end) {
                    out.kids.emplace_back();
                    j = (*this)(j, out.kids.back());
                }
                if (j != end)
                    throw FormatError("UCFX descendant count");
                return j;
            }
            if (x.desc != 0)
                throw FormatError("UCFX leaf with descendants");
            std::uint64_t s = std::uint64_t(base) + x.off;
            if (s + x.size > size)
                throw FormatError("UCFX leaf past the end");
            out.tag = x.tag;
            out.data.assign(f + s, f + s + x.size);
            return i + 1;
        }
    };
    std::vector<Chunk> roots;
    Parse parse{ents, f, size, base};
    std::size_t i = 0;
    while (i < n) {
        roots.emplace_back();
        i = parse(i, roots.back());
    }
    if (check) {
        if (data_end + 8 != size || std::memcmp(f + data_end, "CSUM", 4) != 0)
            throw FormatError("no CSUM trailer");
        if (rd_u32(f + data_end + 4) != ucfx_csum(f, std::size_t(data_end)))
            throw FormatError("CSUM mismatch");
    }
    return roots;
}

namespace {

void emit(const std::vector<Chunk> &chunks, std::vector<Entry> &ents, Bytes &data)
{
    for (std::size_t r = 0; r < chunks.size(); r++) {
        const Chunk &c = chunks[r];
        std::uint32_t left = std::uint32_t(chunks.size() - 1 - r);
        if (!c.group) {
            ents.push_back({c.tag, std::uint32_t(data.size()), std::uint32_t(c.data.size()), left, 0});
            data.insert(data.end(), c.data.begin(), c.data.end());
        } else {
            std::size_t k = ents.size();
            ents.push_back({c.tag, 0xFFFFFFFFu, 0, left, 0});
            emit(c.kids, ents, data);
            ents[k].desc = std::uint32_t(ents.size() - k - 1);
        }
    }
}

}  // namespace

Bytes ucfx_write(const std::vector<Chunk> &roots)
{
    std::vector<Entry> ents;
    Bytes data;
    emit(roots, ents, data);
    Writer w;
    w.str("UCFX");
    w.u32(std::uint32_t(0x14 + 20 * ents.size()));
    w.u32(0);
    w.u32(0);
    w.u32(std::uint32_t(ents.size()));
    for (const Entry &e : ents) {
        std::string tag = e.tag;
        tag.resize(4, '\0');
        w.str(tag);
        w.u32(e.off);
        w.u32(e.size);
        w.u32(e.left);
        w.u32(e.desc);
    }
    w.bytes(data);
    std::uint32_t crc = ucfx_csum(w.out);
    w.str("CSUM");
    w.u32(crc);
    return std::move(w.out);
}

}  // namespace mc2vr::assets
