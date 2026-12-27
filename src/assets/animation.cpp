#include "assets/animation.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <string>

#include "assets/ucfx.hpp"
#include "assets/wad.hpp"

namespace mc2vr::assets {

namespace {

using Mat = std::array<double, 16>;

Mat mul(const Mat &a, const Mat &b)
{
    Mat out{};
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++) {
            double t = 0.0;
            for (int k = 0; k < 4; k++)
                t += a[std::size_t(4 * r + k)] * b[std::size_t(4 * k + c)];
            out[std::size_t(4 * r + c)] = t;
        }
    return out;
}

std::array<double, 4> normalised(std::array<double, 4> q)
{
    double l = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (l <= 0)
        return {0, 0, 0, 1};
    for (double &x : q)
        x /= l;
    return q;
}

// The packfile of a `data` chunk: the __data__ section's object bytes, its pointer fixups and the
// objects' classes (docs/reverse_engineering/animation_format.md "Packfile").
struct Packfile {
    const std::uint8_t *body = nullptr;
    std::size_t size = 0;
    std::map<std::uint32_t, std::uint32_t> ptrs;           // pointer field -> target (local, global)
    std::map<std::uint32_t, std::string> classes;          // object -> class name
    std::uint32_t contents = 0;                             // the contents object (the container)

    std::uint32_t u32(std::uint32_t off) const
    {
        if (std::size_t(off) + 4 > size)
            throw FormatError("animation: packfile read past the data section");
        return rd_u32(body + off);
    }
    float f32(std::uint32_t off) const
    {
        if (std::size_t(off) + 4 > size)
            throw FormatError("animation: packfile read past the data section");
        return rd_f32(body + off);
    }
    std::uint32_t ptr(std::uint32_t off) const
    {
        auto it = ptrs.find(off);
        if (it == ptrs.end())
            throw FormatError("animation: null pointer at data+" + std::to_string(off));
        return it->second;
    }
};

Packfile read_packfile(const Bytes &d)
{
    Reader r(d);
    if (r.u32() != 0x57E0E057 || r.u32() != 0x10C0C010)
        throw FormatError("animation: not a Havok packfile");
    r.seek(0x14);
    std::int32_t nsec = r.i32(), contents_sec = r.i32(), contents_off = r.i32();
    struct Section {
        std::string name;
        std::uint32_t start = 0, local = 0, global = 0, virt = 0, exports = 0;
    };
    std::vector<Section> secs;
    for (std::int32_t i = 0; i < nsec; i++) {
        r.seek(0x40 + 0x30 * std::size_t(i));
        const std::uint8_t *n = r.need(20);
        Section s;
        for (int k = 0; k < 20 && n[k] && n[k] != 0xFF; k++)
            s.name += char(n[k]);
        s.start = r.u32();
        s.local = r.u32();
        s.global = r.u32();
        s.virt = r.u32();
        s.exports = r.u32();
        secs.push_back(s);
    }
    auto find = [&](const char *name) -> const Section & {
        for (const Section &s : secs)
            if (s.name == name)
                return s;
        throw FormatError(std::string("animation: packfile without ") + name);
    };
    const Section &cn = find("__classnames__"), &ds = find("__data__");
    if (contents_sec < 0 || contents_sec >= nsec || secs[std::size_t(contents_sec)].name != "__data__")
        throw FormatError("animation: packfile contents not in __data__");
    // class names by their offset in __classnames__: {u32 signature, u8 9, name NUL}
    std::map<std::uint32_t, std::string> names;
    for (std::size_t p = cn.start, e = std::size_t(cn.start) + cn.local; p + 5 < e && p + 5 < d.size();) {
        if (rd_u32(&d[p]) == 0xFFFFFFFF)
            break;
        std::size_t q = p + 5;
        while (q < e && q < d.size() && d[q])
            q++;
        names[std::uint32_t(p + 5 - cn.start)] = std::string(d.begin() + std::ptrdiff_t(p + 5), d.begin() + std::ptrdiff_t(q));
        p = q + 1;
    }
    Packfile pf;
    if (std::size_t(ds.start) + ds.exports > d.size())
        throw FormatError("animation: packfile section past the end");
    pf.body = d.data() + ds.start;
    pf.size = ds.local;
    pf.contents = std::uint32_t(contents_off);
    for (std::uint32_t p = ds.local; p + 8 <= ds.global; p += 8) {
        std::int32_t src = rd_i32(pf.body + p), dst = rd_i32(pf.body + p + 4);
        if (src != -1)
            pf.ptrs[std::uint32_t(src)] = std::uint32_t(dst);
    }
    for (std::uint32_t p = ds.global; p + 12 <= ds.virt; p += 12) {
        std::int32_t src = rd_i32(pf.body + p), dst = rd_i32(pf.body + p + 8);
        if (src != -1)
            pf.ptrs[std::uint32_t(src)] = std::uint32_t(dst);
    }
    for (std::uint32_t p = ds.virt; p + 12 <= ds.exports; p += 12) {
        std::int32_t obj = rd_i32(pf.body + p), name = rd_i32(pf.body + p + 8);
        if (obj != -1)
            if (auto it = names.find(std::uint32_t(name)); it != names.end())
                pf.classes[std::uint32_t(obj)] = it->second;
    }
    return pf;
}

// LSB-first bit fields read from little-endian u16 words (WaveletAnim_UnpackSparse, the delta
// streams).
class Bits {
public:
    Bits(const Bytes &b, std::size_t pos) : b_(b), p_(pos) {}
    std::uint32_t get(int bw)
    {
        if (bw == 0)
            return 0;
        while (n_ < bw) {
            if (p_ + 2 > b_.size())
                throw FormatError("animation: bit stream past the data buffer");
            buf_ |= std::uint64_t(rd_u16(&b_[p_])) << n_;
            p_ += 2;
            n_ += 16;
        }
        std::uint32_t v = std::uint32_t(buf_ & ((std::uint64_t(1) << bw) - 1));
        buf_ >>= bw;
        n_ -= bw;
        return v;
    }

private:
    const Bytes &b_;
    std::size_t p_;
    std::uint64_t buf_ = 0;
    int n_ = 0;
};

// Wavelet_Inverse for blockSize 8: out[j] = sum_k c[k] * M[k][j].
const double WAVELET8[8][8] = {
    {1, 1, 1, 1, 1, 1, 1, 1},
    {-0.5, -0.25, 0, 0.25, 0.5, 0.5, 0.5, 0.5},
    {-0.5, 0.0625, 0.625, 0.1875, -0.25, -0.25, -0.25, -0.25},
    {0, -0.0625, -0.125, -0.1875, -0.25, 0.25, 0.75, 0.75},
    {-0.5, 0.625, -0.25, -0.125, 0, 0, 0, 0},
    {0, -0.125, -0.25, 0.75, -0.25, -0.125, 0, 0},
    {0, 0, 0, -0.125, -0.25, 0.75, -0.25, -0.25},
    {0, 0, 0, 0, 0, -0.125, -0.25, 0.75},
};

}  // namespace

const char *Animation::kind_name() const
{
    switch (kind_) {
    case Kind::Interleaved: return "interleaved";
    case Kind::Delta: return "delta";
    case Kind::Wavelet: return "wavelet";
    }
    return "?";
}

Animation Animation::read(const Bytes &file)
{
    std::vector<Chunk> roots = ucfx_read(file, false);
    for (const Chunk &c : roots)
        if (c.tag == "MANM")
            throw FormatError("animation: a material animation (MANM), not a skeletal clip");
    // read by position, as the engine: info, data, trnm, optional evnt
    if (roots.size() < 3 || roots[1].group || roots[2].group)
        throw FormatError("animation: expected info, data, trnm chunks");
    Animation a;
    {
        Reader t(roots[2].data);
        std::uint16_t n = t.u16();
        a.root_track_ = t.i16();
        t.u32();
        for (std::uint16_t i = 0; i < n; i++)
            a.bones_.push_back(t.u32());
    }
    Packfile pf = read_packfile(roots[1].data);
    // the container's animations array {ptr, count} at +0x08: one animation
    std::uint32_t c = pf.contents;
    if (pf.u32(c + 0x0c) < 1)
        throw FormatError("animation: the container holds no animation");
    std::uint32_t o = pf.ptr(pf.ptr(c + 0x08));
    auto cls = pf.classes.find(o);
    std::string name = cls != pf.classes.end() ? cls->second : std::string();
    std::uint32_t type = pf.u32(o + 0x08);
    a.duration_ = pf.f32(o + 0x0c);
    std::uint32_t ntracks = pf.u32(o + 0x10);
    if (ntracks != a.bones_.size())
        throw FormatError("animation: " + std::to_string(ntracks) + " transform tracks, trnm names " +
                          std::to_string(a.bones_.size()));
    auto buffer = [&](std::uint32_t field) {
        std::uint32_t p = pf.ptr(field), n = pf.u32(field + 4);
        if (std::size_t(p) + n > pf.size)
            throw FormatError("animation: data buffer past the data section");
        a.buffer_.assign(pf.body + p, pf.body + p + n);
        a.buffer_.insert(a.buffer_.end(), 8, 0);
    };
    if (type == 1 && name == "hkaInterleavedSkeletalAnimation") {
        a.kind_ = Kind::Interleaved;
        std::uint32_t p = pf.ptr(o + 0x24), n = pf.u32(o + 0x28);
        if (std::size_t(p) + std::size_t(n) * 48 > pf.size || ntracks == 0)
            throw FormatError("animation: interleaved transforms past the data section");
        a.poses_ = int(n / ntracks);
        for (std::uint32_t i = 0; i < std::uint32_t(a.poses_) * ntracks; i++) {
            const std::uint8_t *e = pf.body + p + 48 * i;
            QsTransform x;
            for (int k = 0; k < 3; k++)
                x.t[std::size_t(k)] = rd_f32(e + 4 * k);
            for (int k = 0; k < 4; k++)
                x.q[std::size_t(k)] = rd_f32(e + 16 + 4 * k);
            for (int k = 0; k < 3; k++)
                x.s[std::size_t(k)] = rd_f32(e + 32 + 4 * k);
            a.transforms_.push_back(x);
        }
        return a;
    }
    bool wavelet = type == 3 && name == "hkaWaveletSkeletalAnimation";
    bool delta = type == 2 && name == "hkaDeltaCompressedSkeletalAnimation";
    if (!wavelet && !delta)
        throw FormatError("animation: unsupported class " + (name.empty() ? std::string("?") : name) + " (type " +
                          std::to_string(type) + ")");
    a.kind_ = wavelet ? Kind::Wavelet : Kind::Delta;
    a.poses_ = int(pf.u32(o + 0x24));
    a.block_size_ = int(pf.u32(o + 0x28));
    std::uint32_t q = pf.u32(o + 0x2c);
    a.bit_width_ = int(q & 0xFF);
    a.preserved_ = int((q >> 8) & 0xFF);
    a.num_dyn_ = pf.u32(o + 0x30);
    a.offset_idx_ = pf.u32(o + 0x34);
    a.scale_idx_ = pf.u32(o + 0x38);
    a.bit_width_idx_ = pf.u32(o + 0x3c);
    if (wavelet) {
        a.mask_idx_ = pf.u32(o + 0x40);
        a.static_idx_ = pf.u32(o + 0x44);
        a.block_index_idx_ = pf.u32(o + 0x48);
        a.quantized_idx_ = pf.u32(o + 0x50);
        buffer(o + 0x58);
        if (a.block_size_ != 8)
            throw FormatError("animation: wavelet block size " + std::to_string(a.block_size_) + " (only 8 is decoded)");
    } else {
        a.quantized_idx_ = pf.u32(o + 0x40);
        a.mask_idx_ = pf.u32(o + 0x48);
        a.static_idx_ = pf.u32(o + 0x50);
        a.total_block_size_ = pf.u32(o + 0x58);
        buffer(o + 0x60);
        if (a.block_size_ <= 0)
            throw FormatError("animation: delta block size 0");
    }
    if (a.preserved_ > a.block_size_)
        throw FormatError("animation: more preserved values than the block size");
    std::size_t need = std::max({std::size_t(a.offset_idx_) + 4 * a.num_dyn_, std::size_t(a.scale_idx_) + 4 * a.num_dyn_,
                                 std::size_t(a.bit_width_idx_) + a.num_dyn_, std::size_t(a.mask_idx_) + 2 * ntracks});
    if (need > a.buffer_.size())
        throw FormatError("animation: quantisation tables past the data buffer");
    return a;
}

std::vector<double> Animation::dofs(int frame) const
{
    const Bytes &b = buffer_;
    auto f32 = [&](std::size_t off) {
        if (off + 4 > b.size())
            throw FormatError("animation: read past the data buffer");
        return double(rd_f32(&b[off]));
    };
    int bs = block_size_, blk = frame / bs, at = frame % bs;
    std::vector<double> out(num_dyn_);
    if (kind_ == Kind::Wavelet) {
        std::size_t bi = std::size_t(block_index_idx_) + 4 * std::size_t(blk);
        if (bi + 4 > b.size())
            throw FormatError("animation: block index past the data buffer");
        std::size_t data = std::size_t(quantized_idx_) + rd_u32(&b[bi]);
        int n = bs - preserved_;
        for (std::uint32_t i = 0; i < num_dyn_; i++) {
            double off = f32(offset_idx_ + 4 * i), scale = f32(scale_idx_ + 4 * i);
            int bw = b[bit_width_idx_ + i];
            double range = std::ldexp(1.0, bw);
            long zero = scale != 0 ? long(std::nearbyint(-off * range / scale)) : 0;
            if (zero == long(range))
                zero--;
            double c[8] = {};
            for (int k = 0; k < preserved_; k++)
                c[k] = f32(data + 4 * std::size_t(k));
            std::size_t mask = data + 4 * std::size_t(preserved_), nbytes = std::size_t(n + 7) >> 3;
            if (mask + nbytes > b.size())
                throw FormatError("animation: zero mask past the data buffer");
            Bits bits(b, mask + nbytes);
            std::size_t nonzero = 0;
            for (int k = 0; k < n; k++) {
                long qv;
                if (b[mask + std::size_t(k >> 3)] & (1 << (k & 7))) {
                    qv = zero;
                } else {
                    qv = long(bits.get(bw));
                    nonzero++;
                }
                c[preserved_ + k] = (double(qv) + 0.5) * scale / range + off;
            }
            double v = 0;
            for (int k = 0; k < 8; k++)
                v += c[k] * WAVELET8[k][at];
            out[i] = v;
            data += (32 * std::size_t(preserved_) + std::size_t(n) + std::size_t(bw) * nonzero + 7) >> 3;
        }
        return out;
    }
    // delta: a dense stream per DOF, then a running sum
    int n = std::min(bs, poses_ - blk * bs);
    std::size_t data = std::size_t(quantized_idx_) + std::size_t(total_block_size_) * std::size_t(blk);
    for (std::uint32_t i = 0; i < num_dyn_; i++) {
        double off = f32(offset_idx_ + 4 * i), scale = f32(scale_idx_ + 4 * i);
        int bw = b[bit_width_idx_ + i];
        double range = std::ldexp(1.0, bw);
        double sum = 0;
        for (int k = 0; k < preserved_ && k <= at; k++)
            sum += f32(data + 4 * std::size_t(k));
        Bits bits(b, data + 4 * std::size_t(preserved_));
        for (int k = preserved_; k <= at && k < n; k++)
            sum += (double(bits.get(bw)) + 0.5) * scale / range + off;
        out[i] = sum;
        data += (std::size_t(n - preserved_) * std::size_t(bw) + 7) / 8 + 4 * std::size_t(preserved_);
    }
    return out;
}

std::vector<QsTransform> Animation::recompose(const std::vector<double> &dyn) const
{
    const Bytes &b = buffer_;
    std::size_t d = 0, s = static_idx_;
    auto next = [&](bool dynamic) {
        if (dynamic) {
            if (d >= dyn.size())
                throw FormatError("animation: track mask wants more dynamic values than the clip has");
            return dyn[d++];
        }
        if (s + 4 > b.size())
            throw FormatError("animation: static values past the data buffer");
        double v = rd_f32(&b[s]);
        s += 4;
        return v;
    };
    std::vector<QsTransform> out(bones_.size());
    for (std::size_t t = 0; t < bones_.size(); t++) {
        std::uint16_t m = rd_u16(&b[mask_idx_ + 2 * t]);
        unsigned dm = m >> 6;
        QsTransform &x = out[t];
        if ((m & 3) != 2) {
            x.t[0] = next(dm & 4);
            x.t[1] = next(dm & 2);
            x.t[2] = next(dm & 1);
        }
        if ((m & 0xc) != 8) {
            x.q[0] = next(dm & 0x40);
            x.q[1] = next(dm & 0x20);
            x.q[2] = next(dm & 0x10);
            x.q[3] = next(dm & 8);
            if (std::abs(x.q[3]) == 2.0) {   // the marker: w from x, y, z
                double ss = std::min(1.0, x.q[0] * x.q[0] + x.q[1] * x.q[1] + x.q[2] * x.q[2]);
                x.q[3] = std::copysign(std::sqrt(1 - ss), x.q[3]);
            }
        }
        if ((m & 0x30) != 0x20) {
            x.s[0] = next(dm & 0x200);
            x.s[1] = next(dm & 0x100);
            x.s[2] = next(dm & 0x80);
        }
        x.q = normalised(x.q);
    }
    return out;
}

std::vector<QsTransform> Animation::interleaved(int frame) const
{
    auto first = transforms_.begin() + std::ptrdiff_t(std::size_t(frame) * bones_.size());
    return std::vector<QsTransform>(first, first + std::ptrdiff_t(bones_.size()));
}

std::vector<QsTransform> Animation::frame(int f) const
{
    if (poses_ <= 0)
        throw FormatError("animation: no poses");
    f = std::clamp(f, 0, poses_ - 1);
    if (kind_ == Kind::Interleaved) {
        std::vector<QsTransform> x = interleaved(f);
        for (QsTransform &t : x)
            t.q = normalised(t.q);
        return x;
    }
    return recompose(dofs(f));
}

std::vector<QsTransform> Animation::sample(double t) const
{
    if (poses_ <= 1 || duration_ <= 0)
        return frame(0);
    double f = (poses_ - 1) * std::clamp(t, 0.0, duration_) / duration_;
    int fr = int(std::floor(f));
    double delta = f - fr;
    if (fr > poses_ - 2) {
        fr = poses_ - 2;
        delta = 1;
    }
    if (kind_ == Kind::Interleaved) {
        std::vector<QsTransform> a = interleaved(fr), b = interleaved(fr + 1);
        for (std::size_t i = 0; i < a.size(); i++) {
            for (int k = 0; k < 3; k++) {
                a[i].t[std::size_t(k)] += (b[i].t[std::size_t(k)] - a[i].t[std::size_t(k)]) * delta;
                a[i].s[std::size_t(k)] += (b[i].s[std::size_t(k)] - a[i].s[std::size_t(k)]) * delta;
            }
            double dot = 0;
            for (int k = 0; k < 4; k++)
                dot += a[i].q[std::size_t(k)] * b[i].q[std::size_t(k)];
            double sign = dot < 0 ? -1 : 1;   // the shorter way
            for (int k = 0; k < 4; k++)
                a[i].q[std::size_t(k)] += (sign * b[i].q[std::size_t(k)] - a[i].q[std::size_t(k)]) * delta;
            a[i].q = normalised(a[i].q);
        }
        return a;
    }
    std::vector<double> a = dofs(fr), b = dofs(fr + 1);
    for (std::size_t i = 0; i < a.size(); i++)
        a[i] += (b[i] - a[i]) * delta;
    return recompose(a);
}

std::array<double, 16> qs_matrix(const QsTransform &x)
{
    auto [qx, qy, qz, qw] = normalised(x.q);
    // row-vector rotation: row i is the image of axis i
    return {1 - 2 * (qy * qy + qz * qz), 2 * (qx * qy + qz * qw), 2 * (qx * qz - qy * qw), 0,
            2 * (qx * qy - qz * qw), 1 - 2 * (qx * qx + qz * qz), 2 * (qy * qz + qx * qw), 0,
            2 * (qx * qz + qy * qw), 2 * (qy * qz - qx * qw), 1 - 2 * (qx * qx + qy * qy), 0,
            x.t[0], x.t[1], x.t[2], 1};
}

std::vector<PreviewNode> pose_nodes(const std::vector<PreviewNode> &nodes, const Animation &clip,
                                    const std::vector<QsTransform> &tracks)
{
    std::map<std::uint32_t, std::size_t> node_of;   // the first node of a hash
    for (std::size_t i = 0; i < nodes.size(); i++)
        node_of.emplace(nodes[i].hash, i);
    std::vector<PreviewNode> out = nodes;
    for (std::size_t t = 0; t < tracks.size() && t < clip.bones().size(); t++)
        if (auto it = node_of.find(clip.bones()[t]); it != node_of.end())
            out[it->second].local = qs_matrix(tracks[t]);
    for (std::size_t i = 0; i < out.size(); i++) {
        int p = out[i].parent;
        out[i].rest = p >= 0 && std::size_t(p) < i ? mul(out[i].local, out[std::size_t(p)].rest) : out[i].local;
    }
    return out;
}

std::vector<StockAnimation> stock_animations(const WadReader &wad)
{
    std::vector<StockAnimation> out;
    for (const WadAsset &a : wad.assets()) {
        if (a.cls != ASSET_CLASS_ANIMATION)
            continue;
        for (int q = 3; q >= 0; q--)
            if (std::uint16_t b = a.q[std::size_t(q)]; b != 0xFFFF) {
                out.push_back({a.name, b < wad.paths().size() ? wad.paths()[b] : std::string()});
                break;
            }
    }
    return out;
}

}  // namespace mc2vr::assets
