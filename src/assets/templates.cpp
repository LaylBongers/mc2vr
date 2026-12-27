#include "assets/templates.hpp"

#include <algorithm>
#include <cmath>

#include "assets/toml_writer.hpp"
#include "assets/wad.hpp"

namespace mc2vr::assets {

namespace {

const char *MANAGED = "Name";
const char *OPAQUE_NAME = "NetCategoryInfo";   // 2-byte rows its schm offsets don't describe
constexpr std::size_t OPAQUE_ROW_SIZE = 2;
constexpr std::uint64_t NEW_IDS[2] = {NEW_TEMPLATE_IDS[0], NEW_TEMPLATE_IDS[1]};

bool is_opaque_name(const std::string &n) { return n == MANAGED || n == OPAQUE_NAME; }

// struct format of a schm field type: code and size (8 = inline string; 10 vec3, 11 pose: floats).
struct Fmt {
    char code;
    int size;
};
std::optional<Fmt> fmt_of(std::uint32_t t)
{
    switch (t) {
    case 1: return Fmt{'b', 1};
    case 2: return Fmt{'B', 1};
    case 3: return Fmt{'h', 2};
    case 4: return Fmt{'H', 2};
    case 5: return Fmt{'i', 4};
    case 6: return Fmt{'I', 4};
    case 7: return Fmt{'f', 4};
    case 9: return Fmt{'I', 4};
    default: return std::nullopt;
    }
}
int list_len(std::uint32_t t) { return t == 10 ? 3 : t == 11 ? 8 : 0; }

Fmt fmt_req(std::uint32_t t)
{
    auto f = fmt_of(t);
    if (!f)
        throw ValueError("schm field type " + std::to_string(t) + " has no struct format");
    return *f;
}

// The unsigned word of a bitfield's type (FMT[t].upper()).
Fmt fmt_upper(std::uint32_t t)
{
    Fmt f = fmt_req(t);
    switch (f.code) {
    case 'b': case 'B': return {'B', 1};
    case 'h': case 'H': return {'H', 2};
    case 'i': case 'I': return {'I', 4};
    default: throw ValueError("bad char in struct format");
    }
}

std::uint64_t get_uint(const Bytes &row, std::size_t off, int size)
{
    if (off + std::size_t(size) > row.size())
        throw ValueError("unpack_from requires a buffer of at least " + std::to_string(off + std::size_t(size)) + " bytes");
    std::uint64_t v = 0;
    for (int k = 0; k < size; k++)
        v |= std::uint64_t(row[off + std::size_t(k)]) << (8 * k);
    return v;
}

void put_uint(Bytes &row, std::size_t off, int size, std::uint64_t v)
{
    if (off + std::size_t(size) > row.size())
        throw ValueError("pack_into requires a buffer of at least " + std::to_string(off + std::size_t(size)) + " bytes");
    for (int k = 0; k < size; k++)
        row[off + std::size_t(k)] = std::uint8_t(v >> (8 * k));
}

void put_f32(Bytes &row, std::size_t off, double v)
{
    float f = float(v);
    std::uint32_t u;
    std::memcpy(&u, &f, 4);
    put_uint(row, off, 4, u);
}

void put_int(Bytes &row, std::size_t off, Fmt f, long long v)
{
    long long lo, hi;
    switch (f.code) {
    case 'b': lo = -128; hi = 127; break;
    case 'B': lo = 0; hi = 255; break;
    case 'h': lo = -32768; hi = 32767; break;
    case 'H': lo = 0; hi = 65535; break;
    case 'i': lo = -2147483648LL; hi = 2147483647LL; break;
    case 'I': lo = 0; hi = 4294967295LL; break;
    default: throw ValueError("required argument is not a float");
    }
    if (v < lo || v > hi)
        throw ValueError(std::string("'") + f.code + "' format requires " + std::to_string(lo) + " <= number <= " +
                         std::to_string(hi));
    put_uint(row, off, f.size, std::uint64_t(v));
}

Bytes ljust(Bytes b, std::size_t n)
{
    if (b.size() < n)
        b.resize(n, 0);
    return b;
}

}  // namespace

// ---- Comp ------------------------------------------------------------------------------------

std::vector<Bytes> Comp::rows(std::uint32_t tid) const
{
    std::vector<Bytes> out;
    for (const Group &g : groups)
        if (std::find(g.ids.begin(), g.ids.end(), tid) != g.ids.end())
            out.push_back(g.row);
    return out;
}

void Comp::set_rows(std::uint32_t tid, const std::vector<Bytes> &new_rows)
{
    std::vector<Group> gs;
    for (const Group &g : groups) {
        Group n;
        for (std::uint32_t i : g.ids)
            if (i != tid)
                n.ids.push_back(i);
        n.row = g.row;
        if (!n.ids.empty())
            gs.push_back(std::move(n));
    }
    if (!new_rows.empty() && !gs.empty() && gs.back().row.size() < row_size && !opaque)
        gs.back().row = ljust(gs.back().row, row_size);   // no longer last: full size
    for (const Bytes &r : new_rows)
        gs.push_back({{tid}, r});
    groups = std::move(gs);
    dirty = true;
}

std::vector<std::pair<std::uint32_t, Value>> Comp::decode(const Bytes &in) const
{
    Bytes row = ljust(in, row_size);
    std::vector<std::pair<std::uint32_t, Value>> out;
    auto set = [&](std::uint32_t h, Value v) {
        for (auto &kv : out)
            if (kv.first == h) {
                kv.second = std::move(v);
                return;
            }
        out.emplace_back(h, std::move(v));
    };
    for (const Field &f : fields) {
        std::uint32_t t = f.type, off = f.offset;
        if (f.width()) {
            Fmt u = fmt_upper(t);
            std::uint64_t word = get_uint(row, f.byte(), u.size);
            std::uint64_t width = f.width(), bit = f.bit();
            set(f.hash, Value::integer(std::int64_t((word >> bit) & ((1ull << width) - 1))));
        } else if (int n = list_len(t)) {
            Value l = Value::array();
            for (int k = 0; k < n; k++) {
                std::uint32_t u = std::uint32_t(get_uint(row, off + 4 * std::size_t(k), 4));
                float x;
                std::memcpy(&x, &u, 4);
                l.arr.push_back(Value::real(f32_decimal(x)));
            }
            set(f.hash, std::move(l));
        } else if (t == 7) {
            std::uint32_t u = std::uint32_t(get_uint(row, off, 4));
            float x;
            std::memcpy(&x, &u, 4);
            set(f.hash, Value::real(f32_decimal(x)));
        } else if (t == 6 || t == 9) {
            set(f.hash, Value::string(hex8(std::uint32_t(get_uint(row, off, 4)))));
        } else {
            Fmt fm = fmt_req(t);
            std::uint64_t raw = get_uint(row, off, fm.size);
            std::int64_t v;
            switch (fm.code) {
            case 'b': v = std::int8_t(raw); break;
            case 'h': v = std::int16_t(raw); break;
            case 'i': v = std::int32_t(raw); break;
            default: v = std::int64_t(raw); break;
            }
            set(f.hash, Value::integer(v));
        }
    }
    return out;
}

const Comp::Field *Comp::field(std::uint32_t h) const
{
    for (auto it = fields.rbegin(); it != fields.rend(); ++it)   // the last of a hash (as decode keeps it)
        if (it->hash == h)
            return &*it;
    return nullptr;
}

std::uint32_t Comp::field_hash(std::string_view key) const
{
    return link() && key == LINK_CHILD_NAME ? LINK_CHILD : hash_of(key);
}

std::string Comp::field_name(std::uint32_t h, const std::map<std::uint32_t, std::string> &names) const
{
    if (link() && h == LINK_CHILD)
        return LINK_CHILD_NAME;
    if (mod)
        if (const ComponentDef::Field *f = mod->field_by_hash(h))
            return f->name;
    auto it = names.find(h);
    return it != names.end() ? it->second : hex8(h);
}

void Comp::put(Bytes &row, std::uint32_t h, const Value &vin) const
{
    const Field *fd = field(h);
    if (!fd)
        throw ValueError(name + ": no field " + hex8(h));
    std::uint32_t t = fd->type, off = fd->offset;
    Value v = vin;
    if (mod)   // ours: checked against the definition (an enum's name -> its value)
        if (const ComponentDef::Field *df = mod->field_by_hash(h))
            v = mod->check(*df, v);
    if (v.is_bool())
        v = Value::integer(v.b);
    if (fd->width()) {
        if (!v.is_int())
            throw ValueError(value_text(v) + ": an integer");
        std::uint32_t width = fd->width(), bit = fd->bit(), byte = fd->byte();
        Fmt u = fmt_upper(t);
        if (!(v.i >= 0 && (width >= 63 || v.i < (1LL << width))))
            throw ValueError(std::to_string(v.i) + " doesn't fit " + std::to_string(width) + " bit(s)");
        std::uint64_t word = get_uint(row, byte, u.size);
        std::uint64_t mask = ((1ull << width) - 1) << bit;
        std::uint64_t nw = (word & ~mask) | (std::uint64_t(v.i) << bit);
        if (u.size < 8 && (nw >> (8 * u.size)))
            throw ValueError(std::to_string(v.i) + " doesn't fit its " + std::to_string(u.size) + "-byte field");
        put_uint(row, byte, u.size, nw);
    } else if (int n = list_len(t)) {
        bool ok = v.is_array() && int(v.arr.size()) == n;
        if (ok)
            for (const Value &x : v.arr)
                ok = ok && x.is_number();
        if (!ok)
            throw ValueError(value_text(vin) + ": " + std::to_string(n) + " numbers (" +
                             (t == 10 ? "vec3" : "pose: pos3, serial, quat4") + ")");
        for (int k = 0; k < n; k++)
            put_f32(row, off + 4 * std::size_t(k), v.arr[std::size_t(k)].number());
    } else if (t == 7) {
        if (!v.is_number())
            throw ValueError(value_text(vin) + ": a number");
        put_f32(row, off, v.number());
    } else if ((t == 5 || t == 6 || t == 9) && v.is_string()) {
        put_uint(row, off, 4, hash_of(v.s));   // a name (hashed) or 8 hex digits
    } else if (v.is_int()) {
        put_int(row, off, fmt_req(t), v.i);
    } else {
        throw ValueError(value_text(vin) + ": a number" + ((t == 5 || t == 6 || t == 9) ? ", a name or 8 hex digits" : ""));
    }
}

// ---- World -----------------------------------------------------------------------------------

namespace {

Comp parse_comp(const Chunk &chunk, std::size_t root)
{
    Comp c;
    c.root = root;
    const Bytes &info = chunk.kid("info").data;
    auto nul = std::find(info.begin(), info.end(), 0);
    if (nul == info.end())
        throw FormatError("COMP info name");
    c.name.assign(info.begin(), nul);
    Reader ri(info, std::size_t(nul - info.begin()) + 1);
    c.hash = ri.u32();
    c.version = ri.u32();
    c.nrows = ri.u32();
    c.flags = ri.u32();
    const Bytes &s = chunk.kid("schm").data;
    Reader rs(s);
    std::uint32_t nf = rs.u32();
    c.row_size = rs.u32();
    for (std::uint32_t k = 0; k < nf; k++) {
        Comp::Field f{rs.u32(), rs.u32(), rs.u32(), rs.u32()};
        c.fields.push_back(f);
    }
    c.opaque = is_opaque_name(c.name);
    const Bytes &d = chunk.kid("data").data;
    std::vector<Comp::Field> ordered = c.fields;
    std::stable_sort(ordered.begin(), ordered.end(), [](const Comp::Field &a, const Comp::Field &b) { return a.offset < b.offset; });
    std::size_t p = 0;
    while (p < d.size()) {
        Reader r(d, p);
        std::uint32_t n = r.u32();
        Comp::Group g;
        for (std::uint32_t k = 0; k < n; k++)
            g.ids.push_back(r.u32());
        p = r.pos();
        std::size_t e;
        if (c.name == MANAGED) {   // fields back to back in offset order, strings NUL-terminated
            e = p;
            for (const Comp::Field &f : ordered) {
                if (f.type == 8) {
                    auto z = std::find(d.begin() + std::ptrdiff_t(e), d.end(), 0);
                    if (z == d.end())
                        throw FormatError("Name row string");
                    e = std::size_t(z - d.begin()) + 1;
                } else {
                    e += std::size_t(fmt_req(f.type).size);
                }
            }
        } else if (c.name == OPAQUE_NAME) {
            e = p + OPAQUE_ROW_SIZE;
        } else {
            e = std::min<std::size_t>(p + c.row_size, d.size());   // PointLocation's one row is short
        }
        if (e > d.size())
            throw FormatError("COMP " + c.name + " row past the end");
        g.row.assign(d.begin() + std::ptrdiff_t(p), d.begin() + std::ptrdiff_t(e));
        c.groups.push_back(std::move(g));
        p = e;
    }
    if (c.groups.size() != c.nrows)
        throw FormatError("COMP " + c.name + ": row count");
    return c;
}

}  // namespace

World::World(const Bytes &data, const std::vector<ComponentDef> &mod_components) : roots(ucfx_read(data))
{
    for (std::size_t i = 0; i < roots.size(); i++) {
        if (roots[i].tag != "COMP")
            continue;
        Comp c = parse_comp(roots[i], i);
        if (const ComponentDef *d = find_def(mod_components, c.name))
            c.mod = std::make_shared<const ComponentDef>(*d);
        if (Comp *old = comp(c.name))
            *old = std::move(c);
        else
            comps.push_back(std::move(c));
    }
    for (const Chunk &ch : roots) {
        if (ch.tag != "enum")
            continue;
        // u32 count, then {name, u32 hash, u32 value count, {name, u32 hash, i32 value}...}
        const Bytes &e = ch.data;
        std::size_t p = 0;
        auto cstr = [&]() {
            auto z = std::find(e.begin() + std::ptrdiff_t(p), e.end(), 0);
            if (z == e.end())
                throw FormatError("enum: name");
            std::string s(e.begin() + std::ptrdiff_t(p), z);
            p = std::size_t(z - e.begin()) + 1;
            return s;
        };
        auto u32 = [&]() {
            if (p + 4 > e.size())
                throw FormatError("enum: truncated");
            std::uint32_t v = rd_u32(&e[p]);
            p += 4;
            return v;
        };
        for (std::uint32_t n = u32(), i = 0; i < n; i++) {
            EnumType t;
            t.name = cstr();
            t.hash = u32();
            for (std::uint32_t m = u32(), j = 0; j < m; j++) {
                EnumType::Item it;
                it.name = cstr();
                it.hash = u32();
                it.value = std::int32_t(u32());
                t.values.push_back(std::move(it));
            }
            enums.push_back(std::move(t));
        }
    }
    const Bytes &flgt = root("flgt").data;
    Reader rf(flgt);
    std::uint32_t n = rf.u32();
    std::size_t p = 4;
    for (std::uint32_t i = 0; i < n; i++) {
        auto z = std::find(flgt.begin() + std::ptrdiff_t(p + 4), flgt.end(), 0);
        if (z == flgt.end())
            throw FormatError("flgt");
        std::string nm(flgt.begin() + std::ptrdiff_t(p + 4), z);
        if (!bits.count(nm))
            bits_order.push_back(nm);
        bits[nm] = int(i);
        p = std::size_t(z - flgt.begin()) + 1;
    }
    const Bytes &f = root("flgs").data;
    Reader rg(f);
    std::uint32_t nf = rg.u32();
    for (std::uint32_t i = 0; i < nf; i++) {
        std::size_t o = 4 + 36 * std::size_t(i);
        if (o + 36 > f.size())
            throw FormatError("flgs");
        std::uint32_t id = rd_u32(&f[o]);
        if (!flgs.count(id))
            flgs_order.push_back(id);
        flgs[id] = Bytes(f.begin() + std::ptrdiff_t(o + 4), f.begin() + std::ptrdiff_t(o + 36));
    }
    add_mod_components(mod_components);
    const Bytes &u = root("UNIQ").data;
    Reader ru(u);
    std::uint32_t nu = ru.u32();
    for (std::uint32_t i = 0; i < nu; i++)
        uniq.push_back(ru.u32());
    const Comp *name = comp(MANAGED);
    if (!name)
        throw FormatError("no Name component");
    {
        std::vector<Comp::Field> ordered = name->fields;
        std::stable_sort(ordered.begin(), ordered.end(), [](const Comp::Field &a, const Comp::Field &b) { return a.offset < b.offset; });
        if (ordered.empty() || ordered[0].type != 8)
            throw FormatError("Name's first field isn't a string");
    }
    for (const Comp::Group &g : name->groups) {
        auto z = std::find(g.row.begin(), g.row.end(), 0);
        if (z == g.row.end())
            throw FormatError("Name row");
        std::string text = latin1_to_utf8(std::string(g.row.begin(), z));
        for (std::uint32_t i : g.ids)
            names[text].push_back(i);
    }
    for (const Comp &c : comps) {
        std::set<std::uint32_t> seen;
        for (const Comp::Group &g : c.groups) {
            bool overlap = std::any_of(g.ids.begin(), g.ids.end(), [&](std::uint32_t i) { return seen.count(i) > 0; });
            if ((c.flags & 1) || overlap) {
                multi.insert(c.name);
                break;
            }
            seen.insert(g.ids.begin(), g.ids.end());
        }
    }
}

// The COMP info version of our components' chunks: any nonzero value (the carrier registers no
// expected version, so the loader takes the by-name reader path; docs/mod_assets.md "VR components").
constexpr std::uint32_t MOD_COMPONENT_VERSION = 1;

void World::add_mod_components(const std::vector<ComponentDef> &defs)
{
    std::size_t at = 0;   // after the last COMP
    for (std::size_t i = 0; i < roots.size(); i++)
        if (roots[i].tag == "COMP")
            at = i + 1;
    for (const ComponentDef &t : defs) {
        if (!comp(t.name)) {
            Comp c;
            c.root = at;
            c.name = t.name;
            c.hash = name_hash(t.name);
            c.version = MOD_COMPONENT_VERSION;
            c.row_size = t.row_size();
            c.mod = std::make_shared<const ComponentDef>(t);
            Writer schm;
            schm.u32(std::uint32_t(t.fields.size()));
            schm.u32(c.row_size);
            for (std::size_t k = 0; k < t.fields.size(); k++) {   // the defined fields in order, 4 bytes each
                const ComponentDef::Field &f = t.fields[k];
                c.fields.push_back({f.schm_type(), name_hash(f.name), 0, std::uint32_t(4 * k)});
                schm.u32(f.schm_type());
                schm.u32(name_hash(f.name));
                schm.u32(0);
                schm.u32(std::uint32_t(4 * k));
            }
            c.dirty = true;   // info and data written by serialize
            roots.insert(roots.begin() + std::ptrdiff_t(at),
                         Chunk::node("COMP", {Chunk::leaf("info", {}), Chunk::leaf("schm", std::move(schm.out)),
                                              Chunk::leaf("data", {})}));
            for (Comp &o : comps)
                if (o.root >= at)
                    o.root++;
            comps.push_back(std::move(c));
            at++;
        }
    }
    Bytes &flgt = root("flgt").data;   // after the inserts (they move the roots)
    for (const ComponentDef &d : defs) {
        const std::string &t = d.name;
        // flgt: {u32 count, {u32 hash, name}...}, then a u32 the loader doesn't read (stock
        // E9DABB4A, kept last); the new type's bit = its index
        if (!bits.count(t)) {
            std::uint32_t n = rd_u32(flgt.data());
            std::size_t end = 4;
            for (std::uint32_t k = 0; k < n; k++)
                end = std::size_t(std::find(flgt.begin() + std::ptrdiff_t(end + 4), flgt.end(), 0) - flgt.begin()) + 1;
            Writer w;
            w.u32(name_hash(t));
            w.str(t);
            w.u8(0);
            flgt.insert(flgt.begin() + std::ptrdiff_t(end), w.out.begin(), w.out.end());
            for (int k = 0; k < 4; k++)
                flgt[std::size_t(k)] = std::uint8_t((n + 1) >> (8 * k));
            bits[t] = int(n);
            bits_order.push_back(t);
        }
    }
}

const Comp *World::comp(const std::string &n) const
{
    for (const Comp &c : comps)
        if (c.name == n)
            return &c;
    return nullptr;
}

Comp *World::comp(const std::string &n)
{
    return const_cast<Comp *>(static_cast<const World *>(this)->comp(n));
}

Chunk &World::root(const std::string &tag)
{
    for (Chunk &c : roots)
        if (c.tag == tag)
            return c;
    throw FormatError("world: no " + tag + " chunk");
}

std::uint32_t World::template_id(const std::string &name) const
{
    auto it = names.find(name);
    std::size_t n = it == names.end() ? 0 : it->second.size();
    if (n != 1)
        throw InheritError(std::to_string(n) + " templates are named " + toml_string(name) + " (one wanted)");
    return it->second[0];
}

const EnumType *World::enum_type(std::string_view name) const
{
    for (const EnumType &t : enums)
        if (t.name == name)
            return &t;
    return nullptr;
}

bool World::has_flag(std::uint32_t tid, const std::string &c) const
{
    int b = bits.at(c);
    auto it = flgs.find(tid);
    return it != flgs.end() && ((it->second.at(std::size_t(b / 8)) >> (b % 8)) & 1);
}

void World::set_flag(std::uint32_t tid, const std::string &c, bool on)
{
    auto it = flgs.find(tid);
    if (it == flgs.end())
        throw TemplateError("template " + hex8(tid) + " has no flgs entry");
    int b = bits.at(c);
    if (on)
        it->second.at(std::size_t(b / 8)) |= std::uint8_t(1 << (b % 8));
    else
        it->second.at(std::size_t(b / 8)) &= std::uint8_t(~(1 << (b % 8)));
    flgs_dirty = true;
}

void World::add_template(std::uint32_t tid)
{
    uniq.push_back(tid);
    std::sort(uniq.begin(), uniq.end());
    flgs[tid] = Bytes(32, 0);
    flgs_order.push_back(tid);
    std::sort(flgs_order.begin(), flgs_order.end());
    uniq_dirty = flgs_dirty = true;
}

Bytes World::serialize()
{
    for (Comp &c : comps) {
        if (!c.dirty)
            continue;
        Writer d;
        for (const Comp::Group &g : c.groups) {
            d.u32(std::uint32_t(g.ids.size()));
            for (std::uint32_t i : g.ids)
                d.u32(i);
            d.bytes(g.row);
        }
        Chunk &ch = roots[c.root];
        ch.kid("data").data = std::move(d.out);
        Writer info;
        info.str(c.name);
        info.u8(0);
        info.u32(c.hash);
        info.u32(c.version);
        info.u32(std::uint32_t(c.groups.size()));
        info.u32(c.flags);
        ch.kid("info").data = std::move(info.out);
    }
    if (flgs_dirty) {
        Writer w;
        w.u32(std::uint32_t(flgs_order.size()));
        for (std::uint32_t i : flgs_order) {
            w.u32(i);
            w.bytes(flgs.at(i));
        }
        root("flgs").data = std::move(w.out);
    }
    if (uniq_dirty) {
        Writer w;
        w.u32(std::uint32_t(uniq.size()));
        for (std::uint32_t i : uniq)
            w.u32(i);
        root("UNIQ").data = std::move(w.out);
    }
    return ucfx_write(roots);
}

Bytes stock_world(const fs::path &game_data)
{
    WadReader w((game_data / "vz.wad").string());
    auto data = w.find_file(WORLD, TYPE_TDB);
    if (!data)
        throw TemplateError("no `world` TDB in vz.wad");
    return *data;
}

// ---- schema ----------------------------------------------------------------------------------

std::pair<Key, std::string> TemplateSchema::field(const std::string &comp, const std::string &key, const Value *value) const
{
    const Comp &c = *w_.comp(comp);
    std::uint32_t h = c.field_hash(key);
    if (!c.field(h))
        throw InheritError(comp + " has no field " + toml_string(key));
    if (value && value->is_table())
        throw InheritError(comp + "." + key + ": a field, not a table");
    if (value && c.link() && h == LINK_CHILD) {
        if (!value->is_string() || value->s.empty())
            throw InheritError(comp + "." + key + ": a template: its Name or id (8 hex digits)");
    } else if (value) {
        try {
            Bytes row(c.row_size, 0);
            c.put(row, h, *value);
        } catch (const ValueError &err) {
            throw InheritError(comp + "." + key + ": " + err.what());
        }
    }
    return {Key::of_hash(h), key};
}

std::pair<Key, std::string> TemplateSchema::canon(const Path &path, const std::string &key, const Value *value) const
{
    if (path.empty()) {
        if (!w_.comp(key) && !w_.bits.count(key))
            throw InheritError(toml_string(key) + " isn't a component of the template database");
        if (is_opaque_name(key))
            throw InheritError(key + ": not editable (" + (key == MANAGED ? "the file name is the Name" : "raw rows") + ")");
        if (w_.multi.count(key)) {
            bool ok = !value || value->is_array();
            if (ok && value)
                for (const Value &x : value->arr)
                    ok = ok && x.is_table();
            if (!ok)
                throw InheritError(key + " has several rows per template: an array of rows ([[" + key + "]])");
        } else if (value && !value->is_table()) {
            throw InheritError(key + ": a table ([" + key + "])");
        }
        return {Key::of(key), key};
    }
    const std::string &comp = path[0].str;
    if (!w_.comp(comp))
        throw InheritError(comp + " has no fields (an empty [" + comp + "] gives the template the component)");
    if (w_.multi.count(comp)) {
        if (path.size() == 1)   // a row by position (only `remove` names one: refused)
            return {Key::of(key), key};
        if (path.size() == 2)
            return field(comp, key, value);
    } else if (path.size() == 1) {
        if (value && value->is_table())
            throw InheritError(comp + " has one row per template: [" + comp + "] holds its fields (" +
                               toml_string(key) + " isn't one)");
        return field(comp, key, value);
    }
    throw InheritError(fmt_path(path) + "." + key + ": too deep");
}

std::optional<std::string> TemplateSchema::removable(const Path &path) const
{
    if (path.size() == 1)
        return std::nullopt;
    if (path.size() == 2 && w_.multi.count(path[0].str))
        return "rows aren't removed one by one: set [[" + path[0].str + "]], restating the rows to keep (resolve prints them)";
    return "a field can't be removed (every row holds every field: set it)";
}

bool TemplateSchema::rows(const Path &path) const
{
    return path.size() == 1 && w_.multi.count(path[0].str);
}

Table TemplateSchema::row_table(const Comp &c, const std::optional<Bytes> &row, const SourceRef &src) const
{
    Table rt(src, row);
    if (row && !c.opaque)
        for (auto &[h, v] : c.decode(*row))
            rt.set_leaf(Key::of_hash(h), c.field_name(h, field_names_), v, src);
    return rt;
}

Table TemplateSchema::stock(const std::string &name, const Asset &) const
{
    std::uint32_t tid = w_.template_id(name);
    SourceRef src = make_source("stock " + name + " (" + hex8(tid) + ")", true);
    Table t(src);
    for (const Comp &c : w_.comps) {
        std::vector<Bytes> rows = c.rows(tid);
        bool flagged = w_.bits.count(c.name) && w_.has_flag(tid, c.name);
        if (rows.empty() && !flagged)
            continue;
        if (w_.multi.count(c.name)) {
            Table ct(src, std::nullopt, true);
            for (std::size_t k = 0; k < rows.size(); k++)
                ct.set_table(Key::of(std::to_string(k)), std::to_string(k), row_table(c, rows[k], src));
            t.set_table(Key::of(c.name), c.name, std::move(ct));
        } else {
            t.set_table(Key::of(c.name), c.name,
                        row_table(c, rows.empty() ? std::nullopt : std::optional<Bytes>(rows[0]), src));
        }
    }
    for (const std::string &cname : w_.bits_order)
        if (!w_.comp(cname) && w_.has_flag(tid, cname))
            t.set_table(Key::of(cname), cname, Table(src));
    return t;
}

std::optional<std::string> TemplateSchema::describe(const std::vector<std::string> &header, const Table &table) const
{
    if (header.empty() || !is_opaque_name(header[0]) || !table.base)
        return std::nullopt;
    if (header[0] == MANAGED) {
        auto z = std::find(table.base->begin(), table.base->end(), 0);
        std::string text = latin1_to_utf8(std::string(table.base->begin(), z));
        return toml_string(text) + ": not editable (a derived template's is its file name)";
    }
    return "raw row, " + std::to_string(table.base->size()) + " B: not editable";
}

// ---- writing ---------------------------------------------------------------------------------

std::vector<Bytes> encode_rows(const Comp &c, const Table *ct, bool multi, const std::string *new_name,
                               const TemplateRef &template_ref)
{
    if (!ct)
        return {};
    std::vector<const Table *> tables;
    if (multi) {
        for (const Entry &e : ct->items)
            if (e.is_table())
                tables.push_back(e.table.get());
    } else if (ct->base || !ct->items.empty() || c.mod) {
        tables.push_back(ct);   // ours: the component itself is a row (its fields' defaults)
    }
    std::vector<Bytes> out;
    for (const Table *rt : tables) {
        if (c.opaque) {
            if (!rt->base)
                throw TemplateError(c.name + ": rows can't be created");
            Bytes row = *rt->base;
            if (c.name == MANAGED && new_name) {
                auto z = std::find(row.begin(), row.end(), 0);
                Bytes r2(new_name->begin(), new_name->end());
                r2.insert(r2.end(), z, row.end());
                row = std::move(r2);
            }
            out.push_back(std::move(row));
            continue;
        }
        Bytes row = rt->base ? *rt->base : Bytes(c.row_size, 0);
        if (!rt->base && c.mod)   // a new row of ours: the defined defaults (the carrier's readers default alike)
            for (const ComponentDef::Field &f : c.mod->fields) {
                const Comp::Field *sf = c.field(name_hash(f.name));
                for (int b = 0; sf && b < 4; b++)
                    row[sf->byte() + std::size_t(b)] = std::uint8_t(f.default_bits() >> (8 * b));
            }
        for (const Entry &e : rt->items) {
            if (e.is_table() || (e.source && e.source->stock))
                continue;
            row = ljust(std::move(row), c.row_size);
            if (c.link() && e.key.hash == LINK_CHILD && e.value.is_string())
                c.put(row, e.key.hash, Value::integer(template_ref(e.value.s)));
            else
                c.put(row, e.key.hash, e.value);
        }
        out.push_back(std::move(row));
    }
    return out;
}

namespace {

std::uint32_t template_id(const Asset &a)
{
    const Value *v = a.get("id");
    std::optional<std::uint64_t> id;
    if (v && v->is_string() && v->s.size() == 8) {
        std::string s = v->s;
        bool ok = !s.empty();
        for (char c : s)
            ok = ok && std::isxdigit(static_cast<unsigned char>(c));
        if (ok)
            id = std::stoull(s, nullptr, 16);
    } else if (v && v->is_int() && v->i >= 0) {
        id = std::uint64_t(v->i);
    }
    if (!id || !(NEW_IDS[0] <= *id && *id < NEW_IDS[1]))
        throw TemplateError(a.file + ": a new template (derived or from scratch) needs `id` = 8 hex digits in " + hex8(std::uint32_t(NEW_IDS[0])) +
                            ".." + hex8(std::uint32_t(NEW_IDS[1] - 1)) + " (negative ids, above every stock one)");
    return std::uint32_t(*id);
}

}  // namespace

std::uint32_t template_ref(const World &sw, const Assets &assets, const std::string &s)
{
    if (is_hex8(s))
        return hash_of(s);
    auto it = sw.names.find(s);
    if (it == sw.names.end()) {
        if (const Asset *d = assets.find(s, "template"))
            return template_id(*d);   // our new template (TemplateError without a valid id)
        throw ValueError("no template named " + toml_string(s));
    }
    if (it->second.size() != 1)
        throw ValueError(std::to_string(it->second.size()) + " templates are named " + toml_string(s) +
                         ": name it by id (8 hex digits)");
    return it->second[0];
}

namespace {

// A new template's Name row: the Name component's fields back to back in offset order, the string
// = `name` (NUL-terminated), the others zero (the 1-byte field after it: 0 on every stock template
// but the faction-like ones).
Bytes name_row(const Comp &c, const std::string &name)
{
    std::vector<Comp::Field> ordered = c.fields;
    std::stable_sort(ordered.begin(), ordered.end(), [](const Comp::Field &a, const Comp::Field &b) { return a.offset < b.offset; });
    Bytes row;
    for (const Comp::Field &f : ordered) {
        if (f.type == 8) {
            row.insert(row.end(), name.begin(), name.end());
            row.push_back(0);
        } else {
            row.resize(row.size() + std::size_t(fmt_req(f.type).size), 0);
        }
    }
    return row;
}

TemplateReport write_template(World &out, const World &sw, const TemplateSchema &schema, const Asset &a, const Assets &assets)
{
    const std::string &at = a.file;
    Table t = resolve(a, schema, assets);
    std::optional<std::string> new_name;
    std::uint32_t tid;
    const Value *inh = a.get("inherits");
    if (inh && inh->is_string() && inh->s == a.name) {
        if (a.get("id"))
            throw TemplateError(at + ": no `id`: an in-place override keeps the stock template's");
        tid = sw.template_id(a.name);
    } else {
        if (sw.names.count(a.name))
            throw TemplateError(at + ": " + a.name + " is a stock template: a new template needs a new Name (to override it, inherits = \"" +
                                a.name + "\")");
        tid = template_id(a);
        if (std::find(out.uniq.begin(), out.uniq.end(), tid) != out.uniq.end())
            throw TemplateError(at + ": id " + hex8(tid) + " is taken");
        out.add_template(tid);
        new_name = a.name;
    }
    TemplateReport rep{&a, tid, {}, 0};
    TemplateRef ref = [&](const std::string &s) { return template_ref(sw, assets, s); };
    for (Comp &c : out.comps) {
        std::vector<Bytes> rows;
        try {
            rows = encode_rows(c, t.table(Key::of(c.name)), sw.multi.count(c.name) > 0, new_name ? &*new_name : nullptr, ref);
        } catch (const ValueError &err) {
            throw TemplateError(at + ": [" + c.name + "]: " + err.what());
        }
        if (new_name && c.name == MANAGED && rows.empty())
            rows = {name_row(c, *new_name)};   // from scratch (or derived from one): no inherited Name row to rename
        if (rows != c.rows(tid)) {
            c.set_rows(tid, rows);
            rep.comps.push_back(c.name);
        }
    }
    for (const std::string &cname : out.bits_order) {
        bool want = t.contains(Key::of(cname));
        if (out.has_flag(tid, cname) != want) {
            out.set_flag(tid, cname, want);
            rep.flags++;
        }
    }
    return rep;
}

}  // namespace

Bytes build_world(const Bytes &stock, const std::vector<const Asset *> &templates, const Assets &assets,
                  std::vector<TemplateReport> *report, const std::map<std::uint32_t, std::string> &field_names)
{
    if (World(stock, {}).serialize() != stock)
        throw TemplateError("the stock world doesn't round-trip");
    const std::vector<ComponentDef> defs = component_defs(assets);
    World sw(stock, defs);
    World out(stock, defs);
    TemplateSchema schema(sw, field_names);
    std::vector<const Asset *> order;
    auto is_override = [](const Asset *a) {
        const Value *inh = a->get("inherits");
        return inh && inh->is_string() && inh->s == a->name;
    };
    for (const Asset *a : templates)
        if (is_override(a))
            order.push_back(a);
    for (const Asset *a : templates)
        if (!is_override(a))
            order.push_back(a);
    for (const Asset *a : order) {
        try {
            TemplateReport r = write_template(out, sw, schema, *a, assets);
            if (report)
                report->push_back(r);
        } catch (const InheritError &err) {
            throw TemplateError(err.what());
        }
    }
    return out.serialize();
}

}  // namespace mc2vr::assets
