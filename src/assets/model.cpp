#include "assets/model.hpp"
#include "assets/toml_writer.hpp"

#include <algorithm>

namespace mc2vr::assets {

// ---- fixed records ---------------------------------------------------------------------------

ModelInfo ModelInfo::read(Reader &r)
{
    ModelInfo m;
    m.version = r.u32();
    for (double &x : m.bbox) x = r.f32();
    m.flags = r.u32();
    m.node_count = r.u32();
    m.material_count = r.u32();
    m.segm_count = r.u32();
    m.slot_count = r.u32();
    m.u30 = r.u32();
    m.lod_set_count = r.u32();
    m.f38 = r.f32();
    m.f3c = r.f32();
    m.u40 = r.u32();
    for (auto &b : m.lod_masks) b = r.u8();
    return m;
}

void ModelInfo::write(Writer &w) const
{
    w.u32(version);
    for (double x : bbox) w.f32(x);
    w.u32(flags);
    w.u32(node_count);
    w.u32(material_count);
    w.u32(segm_count);
    w.u32(slot_count);
    w.u32(u30);
    w.u32(lod_set_count);
    w.f32(f38);
    w.f32(f3c);
    w.u32(u40);
    for (auto b : lod_masks) w.u8(b);
}

HierNode HierNode::read(Reader &r)
{
    HierNode n;
    n.hash = r.u32();
    n.flag = r.i16();
    n.first_child = r.i16();
    n.parent = r.i16();
    n.next_sibling = r.i16();
    n.pad = r.u32();
    for (double &x : n.local) x = r.f32();
    for (double &x : n.inv_bind) x = r.f32();
    for (double &x : n.bbox) x = r.f32();
    return n;
}

void HierNode::write(Writer &w) const
{
    w.u32(hash);
    w.i16(flag);
    w.i16(first_child);
    w.i16(parent);
    w.i16(next_sibling);
    w.u32(pad);
    for (double x : local) w.f32(x);
    for (double x : inv_bind) w.f32(x);
    for (double x : bbox) w.f32(x);
}

PrmgInfo PrmgInfo::read(Reader &r)
{
    PrmgInfo i;
    i.range_count = r.u32();
    i.merged_count = r.u32();
    i.blend_shape_count = r.u32();
    i.vs_key0 = r.u32();
    i.vs_key1 = r.u32();
    for (double &x : i.sphere) x = r.f32();
    for (double &x : i.bbox) x = r.f32();
    return i;
}

void PrmgInfo::write(Writer &w) const
{
    w.u32(range_count);
    w.u32(merged_count);
    w.u32(blend_shape_count);
    w.u32(vs_key0);
    w.u32(vs_key1);
    for (double x : sphere) w.f32(x);
    for (double x : bbox) w.f32(x);
}

PrimRange PrimRange::read(Reader &r)
{
    PrimRange p;
    p.material = r.u32();
    p.start_index = r.u32();
    p.prim_count = r.u16();
    p.min_index = r.u16();
    p.max_index = r.u16();
    p.vertex_count = r.u16();
    return p;
}

void PrimRange::write(Writer &w) const
{
    w.u32(material);
    w.u32(start_index);
    w.u16(prim_count);
    w.u16(min_index);
    w.u16(max_index);
    w.u16(vertex_count);
}

// ---- material flags --------------------------------------------------------------------------

const std::vector<MaterialFlag> MATERIAL_FLAGS = {
    {"alpha_blend", 0x0007, 0x0001},
    {"additive", 0x0007, 0x0002},
    {"subtractive", 0x0007, 0x0003},
    {"reverse_subtractive", 0x0007, 0x0004},
    {"alpha_test", 0x0008, 0x0008},
    {"two_sided", 0x0010, 0x0010},
    {"src_alpha", 0x0060, 0x0020},
    {"src_dest_alpha", 0x0060, 0x0040},
    {"premultiplied", 0x0060, 0x0060},
    {"cast_shadow", 0x0080, 0x0080},
    {"refraction", 0x0100, 0x0100},
    {"hidden", 0x0200, 0x0200},
    {"no_fade_blend", 0x0400, 0x0400},
    {"stencil_mask", 0x0800, 0x0800},
    {"first_person_hidden", 0x1000, 0x1000},   // the mod's own (docs/head_hiding.md)
};

const MaterialFlag *material_flag(std::string_view name)
{
    for (const MaterialFlag &f : MATERIAL_FLAGS)
        if (name == f.name)
            return &f;
    return nullptr;
}

Value material_flags_names(std::uint32_t word)
{
    Value out = Value::array();
    std::uint32_t rest = word;
    for (const MaterialFlag &f : MATERIAL_FLAGS) {
        if ((word & f.mask) == f.value) {
            out.arr.push_back(Value::string(f.name));
            rest &= ~std::uint32_t(f.mask);
        }
    }
    if (rest)
        out.arr.push_back(Value::integer(rest));
    return out;
}

namespace {

std::string hexlower(std::int64_t v)
{
    char b[32];
    std::snprintf(b, sizeof b, "0x%llx", (unsigned long long)v);
    return b;
}

std::string flag_str(const Value &v)   // a flags entry as text, for the canonical compare
{
    return v.is_string() ? v.s : v.is_int() ? std::to_string(v.i) : value_text(v);
}

}  // namespace

std::uint16_t material_flags_word(const Value &flags)
{
    if (!flags.is_array())
        throw ValueError("flags " + value_text(flags) + ": a list of names (and integers for unnamed bits)");
    std::uint32_t word = 0;
    for (const Value &f : flags.arr) {
        std::uint32_t mask, val;
        if (f.is_string()) {
            const MaterialFlag *m = material_flag(f.s);
            if (!m) {
                std::string known;
                for (const MaterialFlag &k : MATERIAL_FLAGS)
                    known += (known.empty() ? "" : ", ") + std::string(k.name);
                throw ValueError("flag " + value_text(f) + " unknown (known: " + known + ")");
            }
            mask = m->mask;
            val = m->value;
            if (word & mask)
                throw ValueError("flags " + value_text(flags) + ": " + value_text(f) + " conflicts with another entry of its field");
        } else if (f.is_int() && f.i > 0 && f.i <= 0xFFFF) {
            mask = val = std::uint32_t(f.i);
            if (word & mask)
                throw ValueError("flags " + value_text(flags) + ": " + hexlower(f.i) + " overlaps another entry");
        } else {
            throw ValueError("flag " + value_text(f) + ": a name or an integer 1..0xffff");
        }
        word |= val;
    }
    Value canon = material_flags_names(word);
    std::vector<std::string> a, b;
    for (const Value &v : canon.arr) a.push_back(flag_str(v));
    for (const Value &v : flags.arr) b.push_back(flag_str(v));
    std::sort(a.begin(), a.end());
    std::sort(b.begin(), b.end());
    if (a != b)
        throw ValueError("flags " + value_text(flags) + ": write it as " + value_text(canon) + " (integers only for unnamed bits)");
    return std::uint16_t(word);
}

// ---- material --------------------------------------------------------------------------------

Material Material::read(Reader &r)
{
    Material m;
    m.name = r.u32();
    for (double &x : m.colours) x = r.f32();
    for (auto &x : m.scalars) x = r.u32();
    for (double &x : m.v40) x = r.f32();
    for (double &x : m.uv) x = r.f32();
    m.flags = r.u16();
    std::uint16_t n = r.u16();
    m.textures.resize(n);
    for (auto &t : m.textures) t = r.u32();
    m.shader = r.u32();
    m.surface = r.u32();
    return m;
}

void Material::write(Writer &w) const
{
    w.u32(name);
    for (double x : colours) w.f32(x);
    for (auto x : scalars) w.u32(x);
    for (double x : v40) w.f32(x);
    for (double x : uv) w.f32(x);
    w.u16(flags);
    w.u16(std::uint16_t(textures.size()));
    for (auto t : textures) w.u32(t);
    w.u32(shader);
    w.u32(surface);
}

Bytes Material::pack() const
{
    Writer w;
    write(w);
    return std::move(w.out);
}

// ---- stream, prmg, mesh ----------------------------------------------------------------------

Stream Stream::read(const Chunk &c)
{
    Stream s;
    for (const Chunk &k : c.kids)
        s.kid_tags.push_back(k.tag);
    const Bytes &info = c.kid("info").data;
    Reader r(info);
    s.n_elems = r.u32();
    s.stride = r.u32();
    s.count = r.u32();
    if (info.size() != 12)
        throw FormatError("STRM info size");
    const Bytes &decl = c.kid("decl").data;
    Reader d(decl);
    for (std::size_t i = 0; i < decl.size() / 8; i++) {
        VertexElement e;
        e.stream = d.u16();
        e.offset = d.u16();
        e.type = d.u8();
        e.method = d.u8();
        e.usage = d.u8();
        e.usage_index = d.u8();
        s.decl.push_back(e);
    }
    s.data = c.kid("data").data;
    if (s.data.size() != std::uint64_t(s.stride) * s.count || s.decl.size() != s.n_elems || decl.size() % 8)
        throw FormatError("STRM sizes");
    return s;
}

Chunk Stream::chunk() const
{
    std::vector<Chunk> kids;
    for (const std::string &t : kid_tags) {
        Writer w;
        if (t == "info") {
            w.u32(n_elems);
            w.u32(stride);
            w.u32(count);
        } else if (t == "decl") {
            for (const VertexElement &e : decl) {
                w.u16(e.stream);
                w.u16(e.offset);
                w.u8(e.type);
                w.u8(e.method);
                w.u8(e.usage);
                w.u8(e.usage_index);
            }
        } else if (t == "data") {
            w.out = data;
        } else {
            throw FormatError("STRM child " + t);
        }
        kids.push_back(Chunk::leaf(t, std::move(w.out)));
    }
    return Chunk::node("STRM", std::move(kids));
}

Prmg Prmg::read(const Chunk &c)
{
    Prmg p;
    bool have_info = false;
    for (const Chunk &k : c.kids) {
        if (k.tag == "INFO") {
            if (k.data.size() != PrmgInfo::SIZE)
                throw FormatError("PRMG INFO size");
            Reader r(k.data);
            p.info = PrmgInfo::read(r);
            have_info = true;
            p.items.push_back({"INFO", std::nullopt});
        } else if (k.tag == "STRM") {
            p.stream = Stream::read(k);
            p.items.push_back({"STRM", std::nullopt});
        } else if (k.tag == "AREA" || k.tag == "IBUF") {
            if (k.kids.size() != 2 || k.kids[0].tag != "info" || k.kids[1].tag != "data")
                throw FormatError(k.tag + " children");
            Reader r(k.kid("info").data);
            CountedData cd{r.u32(), k.kid("data").data};
            if (cd.data.size() != 2ull * cd.n)
                throw FormatError(k.tag + " size");
            (k.tag == "AREA" ? p.area : p.ibuf) = std::move(cd);
            p.items.push_back({k.tag, std::nullopt});
        } else if (k.tag == "PRMT") {
            if (!have_info || k.data.size() != 16ull * (p.info.range_count + p.info.merged_count))
                throw FormatError("PRMT size");
            Reader r(k.data);
            for (std::uint32_t j = 0; j < p.info.range_count; j++)
                p.ranges.push_back(PrimRange::read(r));
            for (std::uint32_t j = 0; j < p.info.merged_count; j++)
                p.merged.push_back(PrimRange::read(r));
            p.items.push_back({"PRMT", std::nullopt});
        } else {
            p.items.push_back({k.tag, k});
        }
    }
    return p;
}

Chunk Prmg::chunk() const
{
    std::vector<Chunk> kids;
    for (const Item &it : items) {
        if (it.raw) {
            kids.push_back(*it.raw);
        } else if (it.tag == "INFO") {
            Writer w;
            info.write(w);
            kids.push_back(Chunk::leaf("INFO", std::move(w.out)));
        } else if (it.tag == "STRM") {
            kids.push_back(stream.chunk());
        } else if (it.tag == "AREA" || it.tag == "IBUF") {
            const CountedData &cd = it.tag == "AREA" ? area : ibuf;
            Writer w;
            w.u32(cd.n);
            kids.push_back(Chunk::node(it.tag, {Chunk::leaf("info", std::move(w.out)), Chunk::leaf("data", cd.data)}));
        } else if (it.tag == "PRMT") {
            Writer w;
            for (const PrimRange &r : ranges) r.write(w);
            for (const PrimRange &r : merged) r.write(w);
            kids.push_back(Chunk::leaf("PRMT", std::move(w.out)));
        }
    }
    return Chunk::node("PRMG", std::move(kids));
}

std::vector<const Prmg *> Mesh::prmgs() const
{
    std::vector<const Prmg *> out;
    for (const Item &it : items)
        if (it.prmg)
            out.push_back(&*it.prmg);
    return out;
}

std::vector<Prmg *> Mesh::prmgs()
{
    std::vector<Prmg *> out;
    for (Item &it : items)
        if (it.prmg)
            out.push_back(&*it.prmg);
    return out;
}

Mesh Mesh::read(const Chunk &c)
{
    Mesh m;
    for (const Chunk &k : c.kids) {
        if (k.tag == "INFO")
            m.items.push_back({"INFO", std::nullopt, std::nullopt});
        else if (k.tag == "PRMG")
            m.items.push_back({"PRMG", Prmg::read(k), std::nullopt});
        else
            m.items.push_back({k.tag, std::nullopt, k});
    }
    Reader r(c.kid("INFO").data);
    if (r.u32() != m.prmgs().size())
        throw FormatError("MESH INFO count");
    return m;
}

Chunk Mesh::chunk() const
{
    std::vector<Chunk> kids;
    for (const Item &it : items) {
        if (it.raw) {
            kids.push_back(*it.raw);
        } else if (it.prmg) {
            kids.push_back(it.prmg->chunk());
        } else {   // INFO
            Writer w;
            w.u32(std::uint32_t(prmgs().size()));
            kids.push_back(Chunk::leaf("INFO", std::move(w.out)));
        }
    }
    return Chunk::node("MESH", std::move(kids));
}

// ---- model -----------------------------------------------------------------------------------

Model Model::read(const Bytes &data)
{
    Model m;
    for (Chunk &c : ucfx_read(data)) {
        const std::string t = c.tag;
        if (t == "INFO") {
            if (c.data.size() != ModelInfo::SIZE)
                throw FormatError("Model INFO size");
            Reader r(c.data);
            m.info = ModelInfo::read(r);
            m.items.push_back({t, std::nullopt});
        } else if (t == "HIER") {
            if (c.data.size() % HierNode::SIZE)
                throw FormatError("HIER size");
            Reader r(c.data);
            while (r.pos() < c.data.size())
                m.nodes.push_back(HierNode::read(r));
            m.items.push_back({t, std::nullopt});
        } else if (t == "MTRL") {
            Reader r(c.data);
            while (r.pos() < c.data.size())
                m.materials.push_back(Material::read(r));
            m.items.push_back({t, std::nullopt});
        } else if (t == "SEGM") {
            Reader r(c.data);
            while (r.pos() < c.data.size()) {
                Segm s;
                s.node = r.u16();
                s.slot = r.u8();
                s.lod_mask = r.u8();
                m.segm.push_back(s);
            }
            m.items.push_back({t, std::nullopt});
        } else if (t == "GEOM") {
            for (Chunk &k : c.kids) {
                if (k.tag == "INDX") {
                    Reader r(k.data);
                    for (std::size_t i = 0; i < k.data.size() / 2; i++)
                        m.slots.push_back(r.u16());
                    m.geom_items.push_back({"INDX", std::nullopt, std::nullopt});
                } else if (k.tag == "INFO") {
                    m.geom_items.push_back({"INFO", std::nullopt, std::nullopt});
                } else if (k.tag == "MESH") {
                    m.geom_items.push_back({"MESH", Mesh::read(k), std::nullopt});
                } else {
                    m.geom_items.push_back({k.tag, std::nullopt, std::move(k)});
                }
            }
            m.items.push_back({t, std::nullopt});
        } else {
            m.items.push_back({t, std::move(c)});
        }
    }
    return m;
}

std::vector<const Mesh *> Model::meshes() const
{
    std::vector<const Mesh *> out;
    for (const GeomItem &g : geom_items)
        if (g.mesh)
            out.push_back(&*g.mesh);
    return out;
}

std::vector<Chunk> Model::chunks() const
{
    std::vector<Chunk> out;
    for (const Item &it : items) {
        const std::string &t = it.tag;
        if (it.raw) {
            out.push_back(*it.raw);
        } else if (t == "INFO") {
            Writer w;
            info.write(w);
            out.push_back(Chunk::leaf(t, std::move(w.out)));
        } else if (t == "HIER") {
            Writer w;
            for (const HierNode &n : nodes) n.write(w);
            out.push_back(Chunk::leaf(t, std::move(w.out)));
        } else if (t == "MTRL") {
            Writer w;
            for (const Material &x : materials) x.write(w);
            out.push_back(Chunk::leaf(t, std::move(w.out)));
        } else if (t == "SEGM") {
            Writer w;
            for (const Segm &s : segm) {
                w.u16(s.node);
                w.u8(s.slot);
                w.u8(s.lod_mask);
            }
            out.push_back(Chunk::leaf(t, std::move(w.out)));
        } else if (t == "GEOM") {
            std::vector<Chunk> kids;
            std::uint32_t n_mesh = 0;
            for (const GeomItem &g : geom_items)
                if (g.tag != "INFO" && g.tag != "INDX")
                    n_mesh++;
            for (const GeomItem &g : geom_items) {
                if (g.raw) {
                    kids.push_back(*g.raw);
                } else if (g.mesh) {
                    kids.push_back(g.mesh->chunk());
                } else if (g.tag == "INFO") {
                    Writer w;
                    w.u32(n_mesh);
                    kids.push_back(Chunk::leaf("INFO", std::move(w.out)));
                } else {   // INDX
                    Writer w;
                    for (auto s : slots) w.u16(s);
                    kids.push_back(Chunk::leaf("INDX", std::move(w.out)));
                }
            }
            out.push_back(Chunk::node("GEOM", std::move(kids)));
        }
    }
    return out;
}

}  // namespace mc2vr::assets
