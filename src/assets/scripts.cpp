#include "assets/scripts.hpp"

#include <set>

#include "assets/toml_writer.hpp"
#include "assets/ucfx.hpp"

namespace mc2vr::assets {

namespace lua {

namespace {

const std::uint8_t HEADER[12] = {0x1b, 'L', 'u', 'a', 'Q', 0x00, 0x01, 0x04, 0x04, 0x04, 0x04, 0x00};

std::optional<std::string> read_string(Reader &r)
{
    std::int32_t n = r.i32();
    if (n == 0)
        return std::nullopt;
    if (n < 0)
        throw FormatError("Lua string length");
    const std::uint8_t *p = r.need(std::size_t(n));
    return std::string(reinterpret_cast<const char *>(p), std::size_t(n) - 1);
}

std::size_t count(Reader &r)
{
    std::int32_t n = r.i32();
    if (n < 0)
        throw FormatError("Lua count");
    return std::size_t(n);
}

Proto parse_function(Reader &r)
{
    Proto p;
    p.source = read_string(r);
    p.line = r.i32();
    p.last_line = r.i32();
    p.nups = r.u8();
    p.params = r.u8();
    p.vararg = r.u8();
    p.max_stack = r.u8();
    for (std::size_t n = count(r), i = 0; i < n; i++)
        p.code.push_back(r.u32());
    for (std::size_t n = count(r), i = 0; i < n; i++) {
        Const c;
        std::uint8_t t = r.u8();
        if (t == 0) {
            c.kind = Const::Kind::Nil;
        } else if (t == 1) {
            c.kind = Const::Kind::Bool;
            c.b = r.u8() != 0;
        } else if (t == 3) {
            c.kind = Const::Kind::Number;
            c.n = r.f32();
        } else if (t == 4) {
            auto s = read_string(r);
            if (s) {
                c.kind = Const::Kind::String;
                c.s = *s;
            }
        } else {
            throw FormatError("Lua constant type " + std::to_string(t));
        }
        p.consts.push_back(std::move(c));
    }
    for (std::size_t n = count(r), i = 0; i < n; i++)
        p.protos.push_back(parse_function(r));
    for (std::size_t n = count(r), i = 0; i < n; i++)   // line info
        r.i32();
    for (std::size_t n = count(r), i = 0; i < n; i++) {   // locals
        Local l;
        l.name = read_string(r).value_or("");
        l.start_pc = r.i32();
        l.end_pc = r.i32();
        p.locals.push_back(std::move(l));
    }
    for (std::size_t n = count(r), i = 0; i < n; i++)   // upvalue names
        p.upvalues.push_back(read_string(r).value_or(""));
    return p;
}

}  // namespace

std::pair<Proto, std::size_t> parse_chunk(const Bytes &data, std::size_t off)
{
    if (off + 12 > data.size() || std::memcmp(data.data() + off, HEADER, 12) != 0)
        throw ScriptError("not a Mercenaries 2 LuaQ header at " + std::to_string(off));
    Reader r(data, off + 12);
    Proto p = parse_function(r);
    return {std::move(p), r.pos()};
}

}  // namespace lua

namespace {

constexpr int OP_LOADK = 1, OP_GETGLOBAL = 5, OP_SETGLOBAL = 7;
constexpr std::uint8_t INFO_VERSION = 5;

bool is_ws(unsigned char c)
{
    return c == ' ' || (c >= '\t' && c <= '\r');
}

// ^\s*--\s*mc2vr\s*<word>\s*$ (word: "{", "}", "stock")
bool marker(const std::string &line, const char *word)
{
    std::size_t i = 0, n = line.size();
    while (i < n && is_ws(static_cast<unsigned char>(line[i]))) i++;
    if (line.compare(i, 2, "--") != 0) return false;
    i += 2;
    while (i < n && is_ws(static_cast<unsigned char>(line[i]))) i++;
    if (line.compare(i, 5, "mc2vr") != 0) return false;
    i += 5;
    while (i < n && is_ws(static_cast<unsigned char>(line[i]))) i++;
    const std::size_t len = std::char_traits<char>::length(word);
    if (line.compare(i, len, word) != 0) return false;
    i += len;
    while (i < n && is_ws(static_cast<unsigned char>(line[i]))) i++;
    return i == n;
}

// str.splitlines(keepends=True)
std::vector<std::string> split_lines(const std::string &text)
{
    std::vector<std::string> out;
    std::size_t s = 0, i = 0;
    while (i < text.size()) {
        unsigned char c = static_cast<unsigned char>(text[i]);
        bool br = c == '\n' || c == '\r' || c == '\v' || c == '\f' || (c >= 0x1c && c <= 0x1e) || c == 0x85;
        if (!br) {
            i++;
            continue;
        }
        if (c == '\r' && i + 1 < text.size() && text[i + 1] == '\n')
            i++;
        i++;
        out.push_back(text.substr(s, i - s));
        s = i;
    }
    if (s < text.size())
        out.push_back(text.substr(s));
    return out;
}

struct Call {
    std::string fn, module;
};

void calls(const lua::Proto &p, std::vector<Call> &acc)
{
    auto str_const = [&](std::uint32_t k) -> const std::string * {
        if (k < p.consts.size() && p.consts[k].kind == lua::Const::Kind::String)
            return &p.consts[k].s;
        return nullptr;
    };
    for (std::size_t pc = 0; pc < p.code.size(); pc++) {
        std::uint32_t ins = p.code[pc];
        int op = int(ins & 0x3f), a = int((ins >> 6) & 0xff);
        std::uint32_t bx = ins >> 14;
        const std::string *fn = op == OP_GETGLOBAL ? str_const(bx) : nullptr;
        if (fn && (*fn == "import" || *fn == "inherit" || *fn == "dynamic_import") && pc + 1 < p.code.size()) {
            std::uint32_t i2 = p.code[pc + 1];
            int op2 = int(i2 & 0x3f), a2 = int((i2 >> 6) & 0xff);
            const std::string *mod = str_const(i2 >> 14);
            if (op2 == OP_LOADK && a2 == a + 1 && mod)
                acc.push_back({*fn, *mod});
        }
    }
    for (const lua::Proto &s : p.protos)
        calls(s, acc);
}

}  // namespace

// A replace region's stock line, `-- <stock code>` (indentation before the
// `--`, one space after it optional), uncommented; a blank line stays blank.
static std::string uncomment_stock(const std::string &line, const std::string &where)
{
    std::size_t i = 0, n = line.size();
    while (i < n && is_ws(static_cast<unsigned char>(line[i]))) i++;
    if (i == n) return line;
    if (line.compare(i, 2, "--") != 0)
        throw ScriptError(where + ": a stock line in a replace region isn't commented out (`-- ...`)");
    std::size_t j = i + 2;
    if (j < n && line[j] == ' ') j++;
    return line.substr(0, i) + line.substr(j);
}

std::string strip_vr(const std::string &text, const std::string &path)
{
    std::string out;
    enum { kOutside, kNew, kStock } state = kOutside;
    std::size_t start = 0, n = 0;
    for (const std::string &line : split_lines(text)) {
        n++;
        const std::string where = path + ":" + std::to_string(n);
        if (marker(line, "{")) {
            if (state != kOutside)
                throw ScriptError(where + ": nested `-- mc2vr {` (open since line " + std::to_string(start) + ")");
            state = kNew;
            start = n;
        } else if (marker(line, "stock")) {
            if (state != kNew)
                throw ScriptError(where + ": `-- mc2vr stock` outside a region or twice in one");
            state = kStock;
        } else if (marker(line, "}")) {
            if (state == kOutside)
                throw ScriptError(where + ": `-- mc2vr }` without an open region");
            state = kOutside;
        } else if (state == kOutside) {
            out += line;
        } else if (state == kStock) {
            out += uncomment_stock(line, where);
        }
    }
    if (state != kOutside)
        throw ScriptError(path + ": `-- mc2vr {` at line " + std::to_string(start) + " is never closed");
    return out;
}

bool has_vr(const std::string &text)
{
    for (const std::string &line : split_lines(text))
        if (marker(line, "{"))
            return true;
    return false;
}

std::pair<Bytes, std::optional<Bytes>> info_deps(const std::string &name, const Bytes &chunk)
{
    auto [main, end] = lua::parse_chunk(chunk, 0);
    if (end != chunk.size())
        throw ScriptError(name + ": trailing bytes after the chunk");
    if (!main.source || *main.source != name)
        throw ScriptError(name + ": chunk named " +
                          (main.source ? toml_string(latin1_to_utf8(*main.source)) : std::string("(none)")) +
                          " (compile with the module name)");
    std::vector<Call> cs;
    calls(main, cs);
    std::set<std::uint32_t> targets;   // module names as the engine matches them: by name hash
    for (const Call &c : cs)
        targets.insert(name_hash(c.module));
    std::set<std::string> globals_set;
    for (std::uint32_t ins : main.code) {
        if (int(ins & 0x3f) != OP_SETGLOBAL)
            continue;
        std::uint32_t bx = ins >> 14;
        if (bx >= main.consts.size() || main.consts[bx].kind != lua::Const::Kind::String)
            throw ScriptError(name + ": SETGLOBAL of a non-string constant");
        const std::string &g = main.consts[bx].s;
        if (!targets.count(name_hash(g)))
            globals_set.insert(g);
    }
    std::vector<std::uint32_t> deps;
    int inherits = 0;
    for (const Call &c : cs) {
        if (c.fn != "dynamic_import")
            deps.push_back(name_hash(c.module));
        if (c.fn == "inherit")
            inherits++;
    }
    if (globals_set.size() > 0xFFFF || inherits > 0xFF || deps.size() > 0xFF)
        throw ScriptError(name + ": INFO/DEPS field overflow");
    Writer info;
    info.u8(INFO_VERSION);
    info.u16(std::uint16_t(name.size()));
    info.str(name);
    info.u8(0);
    info.u16(std::uint16_t(globals_set.size()));
    info.u8(std::uint8_t(inherits));
    std::optional<Bytes> dep;
    if (!deps.empty()) {
        Writer d;
        d.u8(std::uint8_t(deps.size()));
        for (std::uint32_t h : deps)
            d.u32(h);
        dep = std::move(d.out);
    }
    return {std::move(info.out), std::move(dep)};
}

Bytes script_file(const std::string &name, const Bytes &chunk)
{
    auto [info, deps] = info_deps(name, chunk);
    std::vector<Chunk> roots;
    roots.push_back(Chunk::leaf("INFO", std::move(info)));
    if (deps)
        roots.push_back(Chunk::leaf("DEPS", std::move(*deps)));
    roots.push_back(Chunk::leaf("BINN", chunk));
    return ucfx_write(roots);
}

std::map<std::string, Bytes> read_script_file(const Bytes &data)
{
    std::map<std::string, Bytes> out;
    for (Chunk &c : ucfx_read(data))
        out[c.tag] = std::move(c.data);
    return out;
}

}  // namespace mc2vr::assets
