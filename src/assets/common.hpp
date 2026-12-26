// The asset library's basics: byte buffers, little-endian access, errors, name hashes
// (docs/asset_library.md). Every on-disk field is a fixed-width type, little-endian, independent of
// the host's word size (native Linux, win64).
#pragma once

#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace mc2vr::assets {

using Bytes = std::vector<std::uint8_t>;

// Errors: one hierarchy, the message carries the context (file, key path).
struct Error : std::runtime_error {
    using std::runtime_error::runtime_error;
};
struct FormatError : Error {   // malformed engine data
    using Error::Error;
};
struct ValueError : Error {    // a value of the wrong shape (flags, a field's value)
    using Error::Error;
};

// ---- little-endian access ------------------------------------------------------------------

inline std::uint8_t rd_u8(const std::uint8_t *p) { return p[0]; }
inline std::uint16_t rd_u16(const std::uint8_t *p) { return std::uint16_t(p[0] | (p[1] << 8)); }
inline std::uint32_t rd_u32(const std::uint8_t *p)
{
    return std::uint32_t(p[0]) | (std::uint32_t(p[1]) << 8) | (std::uint32_t(p[2]) << 16) |
           (std::uint32_t(p[3]) << 24);
}
inline std::int16_t rd_i16(const std::uint8_t *p) { return std::int16_t(rd_u16(p)); }
inline std::int32_t rd_i32(const std::uint8_t *p) { return std::int32_t(rd_u32(p)); }
inline float rd_f32(const std::uint8_t *p)
{
    std::uint32_t u = rd_u32(p);
    float f;
    std::memcpy(&f, &u, 4);
    return f;
}

inline void wr_u16(std::uint8_t *p, std::uint16_t v) { p[0] = std::uint8_t(v); p[1] = std::uint8_t(v >> 8); }
inline void wr_u32(std::uint8_t *p, std::uint32_t v)
{
    p[0] = std::uint8_t(v); p[1] = std::uint8_t(v >> 8); p[2] = std::uint8_t(v >> 16); p[3] = std::uint8_t(v >> 24);
}

// Bounds-checked reader over a byte range (throws FormatError past the end).
class Reader {
public:
    Reader(const std::uint8_t *data, std::size_t size, std::size_t pos = 0) : d_(data), n_(size), p_(pos) {}
    explicit Reader(const Bytes &b, std::size_t pos = 0) : Reader(b.data(), b.size(), pos) {}
    std::size_t pos() const { return p_; }
    std::size_t size() const { return n_; }
    void seek(std::size_t p) { p_ = p; }
    const std::uint8_t *need(std::size_t k)
    {
        if (p_ > n_ || n_ - p_ < k)
            throw FormatError("read past the end (" + std::to_string(p_) + " + " + std::to_string(k) + " > " +
                              std::to_string(n_) + ")");
        const std::uint8_t *r = d_ + p_;
        p_ += k;
        return r;
    }
    std::uint8_t u8() { return *need(1); }
    std::uint16_t u16() { return rd_u16(need(2)); }
    std::int16_t i16() { return rd_i16(need(2)); }
    std::uint32_t u32() { return rd_u32(need(4)); }
    std::int32_t i32() { return rd_i32(need(4)); }
    double f32() { return rd_f32(need(4)); }   // floats are carried as double (exact), packed back as float
    Bytes bytes(std::size_t k)
    {
        const std::uint8_t *s = need(k);
        return Bytes(s, s + k);
    }

private:
    const std::uint8_t *d_;
    std::size_t n_, p_;
};

// Appending writer.
class Writer {
public:
    Bytes out;
    void u8(std::uint8_t v) { out.push_back(v); }
    void u16(std::uint16_t v) { out.push_back(std::uint8_t(v)); out.push_back(std::uint8_t(v >> 8)); }
    void i16(std::int16_t v) { u16(std::uint16_t(v)); }
    void u32(std::uint32_t v)
    {
        for (int i = 0; i < 4; i++)
            out.push_back(std::uint8_t(v >> (8 * i)));
    }
    void i32(std::int32_t v) { u32(std::uint32_t(v)); }
    // A double packed as float32 (one rounding, to nearest).
    void f32(double v)
    {
        float f = float(v);
        std::uint32_t u;
        std::memcpy(&u, &f, 4);
        u32(u);
    }
    void bytes(const Bytes &b) { out.insert(out.end(), b.begin(), b.end()); }
    void bytes(const void *p, std::size_t n)
    {
        auto *c = static_cast<const std::uint8_t *>(p);
        out.insert(out.end(), c, c + n);
    }
    void str(std::string_view s) { bytes(s.data(), s.size()); }
    void zeros(std::size_t n) { out.insert(out.end(), n, 0); }
};

// ---- floats -----------------------------------------------------------------------------------

// IEEE binary16 (the vertex streams' and AREA's half floats) from a double, rounded once to nearest,
// ties to even (not through float32: no double rounding); -0.0 keeps its sign. ValueError if the
// value is not finite or rounds beyond the largest half (65504).
std::uint16_t half_from_double(double x);
double half_to_double(std::uint16_t h);
inline double half_round(double x) { return half_to_double(half_from_double(x)); }

// A float32 value (the engine's) as the shortest decimal that reads back as the same float32, held
// as a double: how the asset files and dumps show stock float32 fields.
double f32_decimal(double x);

// ---- names -----------------------------------------------------------------------------------

// The engine's Lti_LazyNameHash: fold-case FNV-1a with a final mix (tools/tdb_dump.py name_hash).
std::uint32_t name_hash(std::string_view bytes);
// A name hash from a name, or from 8 hex digits (a hash whose name is unknown).
std::uint32_t hash_of(std::string_view name);
bool is_hex8(std::string_view s);
// "%08X".
std::string hex8(std::uint32_t v);
// Latin-1 bytes (engine strings) as UTF-8, for display and the UTF-8 asset files.
std::string latin1_to_utf8(std::string_view s);
// ASCII lower case (asset names are ASCII).
std::string ascii_lower(std::string_view s);

// The UCFX trailer checksum: CRC-32 (reflected 0xEDB88320), init 0, no final xor.
std::uint32_t ucfx_csum(const std::uint8_t *data, std::size_t size);
inline std::uint32_t ucfx_csum(const Bytes &b) { return ucfx_csum(b.data(), b.size()); }

inline const std::uint32_t TYPE_MODEL = 0x5B724250;     // name_hash("Model")
inline const std::uint32_t TYPE_TEXTURE = 0xF011157A;   // name_hash("texture")
inline const std::uint32_t ASSET_CLASS_MODEL = 19;      // ASET type class of a Model

}  // namespace mc2vr::assets
