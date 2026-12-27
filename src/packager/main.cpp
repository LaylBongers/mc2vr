// mc2vr_packager: build the mod's own wad, mc2vr.wad, from assets/ (docs/mod_assets.md,
// docs/asset_library.md). The mc2vr_wad target runs it (docs/build.md "Asset packager").
//
// Usage: mc2vr_packager [--assets <dir>] <command> ...
//   build [-o build/data/mc2vr.wad] [--game-data <GAME_DIR>/data] [--glb-dir D] [--model-dir D] [--script-dir D]
//   sources | script-sources | list
//   resolve <asset> --game-data <dir> [--exe <exe>]
//   verify <wad> [-q]
//   roundtrip <wad> <block-regex>
//   materials <wad> <model>
//   suggest-head <wad> <model>...
//   check-scripts --game-data <dir> --luac <mc2vr_luac.exe>
//   fit-seats --game-data <dir> [--tilt DEG] [--exe EXE] [--glb-dir D] [--write [--force]]
//   fit-weapons --game-data <dir> [--write [--force]]
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <fstream>
#include <iostream>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include <unistd.h>

#include "assets/assets.hpp"
#include "assets/heads.hpp"
#include "assets/inherit.hpp"
#include "assets/layer.hpp"
#include "assets/models.hpp"
#include "assets/package.hpp"
#include "assets/scripts.hpp"
#include "assets/templates.hpp"
#include "assets/toml_writer.hpp"
#include "assets/wad.hpp"
#include "assets/bootstrap.hpp"
#include "assets/seat_fit.hpp"
#include "assets/weapon_fit.hpp"

using namespace mc2vr::assets;

namespace {

const char *USAGE =
    "usage: mc2vr_packager [--assets DIR] <command> ...\n"
    "  build [-o OUT] [--game-data DIR] [--glb-dir DIR] [--model-dir DIR] [--script-dir DIR]\n"
    "  sources | script-sources | list\n"
    "  resolve <asset> [--game-data DIR] [--exe EXE]\n"
    "  verify <wad> [-q]\n"
    "  roundtrip <wad> <block-regex>\n"
    "  materials <wad> <model>\n"
    "  suggest-head <wad> <model>...\n"
    "  check-scripts --game-data DIR --luac MC2VR_LUAC_EXE\n"
    "  format [--check]                 asset files in the canonical form (docs/editor.md)\n"
    "  fit-seats --game-data DIR [--tilt DEG] [--exe EXE] [--glb-dir DIR] [--write [--force]]\n"
    "                                   the driver seats' steering wheels and hips -> assets/{models,templates}/vehicles/ (docs/vehicle_first_person.md)\n"
    "  fit-weapons --game-data DIR [--write [--force]]\n"
    "                                   every slot gun's VrWeapon row -> assets/templates/weapons/ (docs/weapons.md)\n";

struct UsageError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// Options of one command: --name value / --name=value / short aliases; positionals in order.
struct Args {
    std::map<std::string, std::string> opts;
    std::vector<std::string> pos;
    std::optional<std::string> get(const std::string &k) const
    {
        auto it = opts.find(k);
        return it == opts.end() ? std::nullopt : std::optional<std::string>(it->second);
    }
};

Args parse(const std::vector<std::string> &argv, const std::map<std::string, std::string> &aliases,
           const std::vector<std::string> &flags)
{
    Args a;
    for (std::size_t i = 0; i < argv.size(); i++) {
        std::string s = argv[i];
        if (s.size() > 1 && s[0] == '-') {
            std::string val;
            bool has_val = false;
            if (auto eq = s.find('='); eq != std::string::npos && s.rfind("--", 0) == 0) {
                val = s.substr(eq + 1);
                s = s.substr(0, eq);
                has_val = true;
            }
            auto al = aliases.find(s);
            if (al == aliases.end())
                throw UsageError("unrecognized argument: " + s);
            std::string key = al->second;
            if (std::find(flags.begin(), flags.end(), key) != flags.end()) {
                a.opts[key] = "1";
                continue;
            }
            if (!has_val) {
                if (i + 1 >= argv.size())
                    throw UsageError("argument " + s + ": expected one argument");
                val = argv[++i];
            }
            a.opts[key] = val;
        } else {
            a.pos.push_back(s);
        }
    }
    return a;
}

void write_atomic(const fs::path &path, const Bytes &data)
{
    if (path.has_parent_path())
        fs::create_directories(path.parent_path());
    fs::path tmp = path;
    tmp += ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out)
            throw Error("cannot write " + tmp.string());
        out.write(reinterpret_cast<const char *>(data.data()), std::streamsize(data.size()));
        if (!out)
            throw Error("cannot write " + tmp.string());
    }
    fs::rename(tmp, path);
}

std::string resolved(const fs::path &p)
{
    std::error_code ec;
    fs::path r = fs::weakly_canonical(fs::absolute(p), ec);
    return (ec ? fs::absolute(p) : r).string();
}

std::optional<fs::path> opt_path(const Args &a, const std::string &k)
{
    auto v = a.get(k);
    if (!v || v->empty())
        return std::nullopt;
    return fs::path(*v);
}

const fs::path REPO = MC2VR_REPO_DIR;

int cmd_build(const fs::path &assets_dir, const Args &a)
{
    Assets man(assets_dir);
    BuildOptions opt;
    opt.glb_dir = a.get("glb-dir").value_or((REPO / "build/assets").string());
    opt.script_dir = a.get("script-dir").value_or((REPO / "build/assets").string());
    opt.game_data = opt_path(a, "game-data");
    std::string model_dir = a.get("model-dir").value_or((REPO / "build/assets").string());
    std::string out_path = a.get("out").value_or((REPO / "build/data/mc2vr.wad").string());
    BuildOutput out = build_package(man, opt);
    for (const auto &m : out.messages)
        std::cout << m << "\n";
    for (const auto &[name, data] : out.files)
        write_atomic(fs::path(model_dir) / name, data);
    write_atomic(out_path, out.wad);
    std::cout << out.summary(out_path, model_dir) << "\n";
    return 0;
}

void print_fragment(const Assets &man, const Asset &f, const std::optional<fs::path> &game_data)
{
    std::string users;
    for (const Asset *u : man.included_by(f.name))
        users += (users.empty() ? "" : ", ") + u->file;
    std::string target = fragment_target(f.kind());
    std::cout << "# " << f.file << ": kind = " << toml_string(f.kind()) << " (merges into " << target
              << "s); included by: " << (users.empty() ? "nothing" : users) << "\n";
    std::unique_ptr<World> world;
    std::unique_ptr<Schema> schema;
    if (target == "model") {
        schema = std::make_unique<ModelSchema>(std::nullopt);
    } else if (game_data) {
        world = std::make_unique<World>(stock_world(*game_data), component_defs(man));
        schema = std::make_unique<TemplateSchema>(*world);
    } else {
        throw AssetError("resolve: pass --game-data <GAME_DIR>/data (a template_fragment's schema)");
    }
    std::cout << dump(layer(content(f, schema.get()), make_source(f.file), *schema)) << "\n";
}

int cmd_resolve(const fs::path &assets_dir, const Args &a)
{
    if (a.pos.size() != 1)
        throw UsageError("resolve: one asset");
    Assets man(assets_dir);
    auto game_data = opt_path(a, "game-data");
    man.check_fragments(game_data);
    std::string want = a.pos[0];
    if (want.size() > 5 && want.compare(want.size() - 5, 5, ".toml") == 0)
        want.resize(want.size() - 5);
    if (const Asset *f = man.find_fragment(want)) {
        print_fragment(man, *f, game_data);
        return 0;
    }
    std::vector<const Asset *> found;
    for (const Asset &x : man.assets())
        if (want == x.name || want == x.file.substr(0, x.file.size() - 5))
            found.push_back(&x);
    if (found.size() != 1)
        throw AssetError("resolve " + toml_string(a.pos[0]) + ": " + std::to_string(found.size()) +
                         " assets match (a name or <category>/<name>)");
    const Asset &x = *found[0];
    if (x.kind() != "model" && x.kind() != "template")
        throw AssetError(x.file + ": a " + x.kind() + " doesn't inherit");
    if (!game_data)
        throw AssetError("resolve: pass --game-data <GAME_DIR>/data (the stock parents)");
    fs::path exe = a.get("exe") ? fs::path(*a.get("exe")) : game_data->parent_path() / "Mercenaries2.exe";
    auto names = exe_names(exe);
    std::unique_ptr<World> world;
    std::unique_ptr<Schema> schema;
    if (x.kind() == "model") {
        schema = std::make_unique<ModelSchema>(game_data, names);
    } else {
        world = std::make_unique<World>(stock_world(*game_data), component_defs(man));
        schema = std::make_unique<TemplateSchema>(*world, names);
    }
    Table t = resolve(x, *schema, man);
    const Value *inh = x.get("inherits");
    std::string head = "# " + x.file + " resolved: kind = " + toml_string(x.kind()) +
                       ", inherits = " + (inh ? value_text(*inh) : "(none)");
    if (const Value *inc = x.get("include"); inc && !(inc->is_array() && inc->arr.empty()))
        head += ", include = " + value_text(*inc);
    if (const Value *rm = x.get("remove"); rm && !(rm->is_array() && rm->arr.empty()))
        head += ", remove = " + value_text(*rm);
    std::cout << head << "\n" << dump(t, x.kind() == "template" ? schema.get() : nullptr) << "\n";
    return 0;
}

int cmd_list(const fs::path &assets_dir)
{
    Assets man(assets_dir);
    for (const std::string &n : man.model_names())
        std::cout << hex8(hash_of(n)) << " " << n << "\n";
    for (const Asset *o : man.overrides()) {
        std::string inc;
        if (const Value *v = o->get("include"); v && v->is_array() && !v->arr.empty()) {
            inc = ", include ";
            for (std::size_t i = 0; i < v->arr.size(); i++)
                inc += (i ? ", " : "") + (v->arr[i].is_string() ? v->arr[i].s : value_text(v->arr[i]));
        }
        const Value *inh = o->get("inherits");
        std::cout << hex8(hash_of(o->name)) << " " << o->name << " (model, inherits "
                  << (inh ? (inh->is_string() ? inh->s : value_text(*inh)) : "(none)") << inc << ")\n";
    }
    for (const Asset *t : man.templates()) {
        const Value *inh = t->get("inherits");
        const Value *id = t->get("id");
        std::string idt = ", id " + (id ? (id->is_string() ? id->s : value_text(*id)) : "(none)");
        std::string how = !inh ? "from scratch" + idt
                          : inh->is_string() && inh->s == t->name ? "override"
                                                                   : "derived from " + (inh->is_string() ? inh->s : value_text(*inh)) + idt;
        std::cout << hex8(WORLD) << " world: template " << t->name << " (" << how << "; " << t->file << ")\n";
    }
    return 0;
}

int cmd_verify(const fs::path &assets_dir, const Args &a)
{
    if (a.pos.size() != 1)
        throw UsageError("verify: one wad");
    std::map<std::uint32_t, std::string> names;
    if (fs::is_regular_file(assets_dir / "package.toml"))
        for (const std::string &n : Assets(assets_dir).model_names())
            names[hash_of(n)] = n;
    for (const std::string &l : verify_wad(a.pos[0], names, a.get("quiet").has_value()))
        std::cout << l << "\n";
    return 0;
}

Model load_model(const WadReader &w, const std::string &name)
{
    auto f = w.find_file(name);
    if (!f)
        throw Error("no Model " + name + " in " + w.path());
    return Model::read(*f);
}

template <std::size_t N>
std::string float_list(const std::array<double, N> &v)
{
    std::string out = "[";
    for (std::size_t i = 0; i < N; i++)
        out += (i ? ", " : "") + toml_float(v[i]);
    return out + "]";
}

int cmd_materials(const Args &a)
{
    if (a.pos.size() != 2)
        throw UsageError("materials: <wad> <model>");
    const std::string &model = a.pos[1];
    WadReader w(a.pos[0]);
    Model m = load_model(w, model);
    std::cout << "# A rigid_model's materials (rename the key, set blender_material). To edit one of " << model << "'s\n"
              << "# materials in place: models/" << model << ".toml, kind = \"model\", [materials.<stock key>] with only\n"
              << "# the fields that change (resolve shows the rest).\n\n";
    for (const Material &x : m.materials) {
        std::string tex, flags, scalars;
        for (std::size_t i = 0; i < x.textures.size(); i++)
            tex += (i ? ", \"" : "\"") + hex8(x.textures[i]) + "\"";
        Value names = material_flags_names(x.flags);
        for (std::size_t i = 0; i < names.arr.size(); i++) {
            const Value &f = names.arr[i];
            char b[32];
            std::snprintf(b, sizeof b, "0x%llx", (long long)f.i);
            flags += (i ? ", " : "") + (f.is_string() ? "\"" + f.s + "\"" : std::string(b));
        }
        for (std::size_t i = 0; i < 4; i++) {
            char b[32];
            std::snprintf(b, sizeof b, "0x%x", x.scalars[i]);
            scalars += (i ? ", " : "") + std::string(b);
        }
        std::string text = "[materials.my_material]   # in models/<my_model>.toml; the key is the engine name: rename; stock material " +
                           hex8(x.name) + " of model " + model + "\n" + "blender_material = \"my_blender_material\"\n" +
                           "shader = \"" + hex8(x.shader) + "\"\nsurface = \"" + hex8(x.surface) + "\"\nflags = [" + flags +
                           "]\n" + "textures = [" + tex + "]\ncolours = " + float_list(x.colours) + "\nscalars = [" + scalars +
                           "]\n" + "v40 = " + float_list(x.v40) + "\nuv = " + float_list(x.uv) + "\n# or: copy_stock = \"" +
                           hex8(x.name) + "\", from_model = \"" + model + "\"\n";
        std::string clean;
        for (char c : text)
            if (c != '\'')
                clean.push_back(c);
        std::cout << clean << "\n";
    }
    return 0;
}

Bytes read_bytes(const fs::path &path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
        throw Error("cannot read " + path.string());
    return Bytes(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

std::string const_repr(const lua::Const &c)
{
    switch (c.kind) {
    case lua::Const::Kind::Nil: return "nil";
    case lua::Const::Kind::Bool: return c.b ? "true" : "false";
    case lua::Const::Kind::Number: return toml_float(c.n);
    case lua::Const::Kind::String: return "\"" + latin1_to_utf8(c.s) + "\"";
    }
    return "?";
}

bool same_const(const lua::Const &x, const lua::Const &y)
{
    if (x.kind != y.kind)
        return false;
    switch (x.kind) {
    case lua::Const::Kind::Nil: return true;
    case lua::Const::Kind::Bool: return x.b == y.b;
    case lua::Const::Kind::Number: {   // as the chunk stores it: float bits
        float a = float(x.n), b = float(y.n);
        return std::memcmp(&a, &b, sizeof a) == 0;
    }
    case lua::Const::Kind::String: return x.s == y.s;
    }
    return false;
}

// The first difference of two prototypes (tools/lua_dis.py compare --names): shape, code, constants,
// the source name, local names and pc ranges, upvalue names, then the nested prototypes; empty if
// equal. Not compared: line numbers (the sources are formatted for reading).
std::vector<std::string> compare_protos(const lua::Proto &a, const lua::Proto &b, const std::string &path)
{
    auto num = [&](const char *what, int x, int y) -> std::vector<std::string> {
        if (x == y) return {};
        return {path + ": " + what + " " + std::to_string(x) + " != " + std::to_string(y)};
    };
    for (auto d : {num("params", a.params, b.params), num("vararg", a.vararg, b.vararg),
                   num("nups", a.nups, b.nups), num("max_stack", a.max_stack, b.max_stack)})
        if (!d.empty()) return d;
    for (std::size_t pc = 0; pc < std::min(a.code.size(), b.code.size()); pc++)
        if (a.code[pc] != b.code[pc])
            return {path + ": code differs at pc " + std::to_string(pc) + ": " + hex8(a.code[pc]) + " != " +
                    hex8(b.code[pc])};
    if (auto d = num("code length", int(a.code.size()), int(b.code.size())); !d.empty()) return d;
    if (auto d = num("constant count", int(a.consts.size()), int(b.consts.size())); !d.empty()) return d;
    for (std::size_t i = 0; i < a.consts.size(); i++)
        if (!same_const(a.consts[i], b.consts[i]))
            return {path + ": constant " + std::to_string(i) + ": " + const_repr(a.consts[i]) + " != " +
                    const_repr(b.consts[i])};
    if (auto d = num("prototype count", int(a.protos.size()), int(b.protos.size())); !d.empty()) return d;
    if (a.source != b.source)
        return {path + ": source " + a.source.value_or("(none)") + " != " + b.source.value_or("(none)")};
    auto local = [](const lua::Local &l) {
        return latin1_to_utf8(l.name) + " (pc " + std::to_string(l.start_pc) + "-" + std::to_string(l.end_pc) + ")";
    };
    for (std::size_t i = 0; i < std::min(a.locals.size(), b.locals.size()); i++)
        if (a.locals[i].name != b.locals[i].name || a.locals[i].start_pc != b.locals[i].start_pc ||
            a.locals[i].end_pc != b.locals[i].end_pc)
            return {path + ": local " + std::to_string(i) + ": " + local(a.locals[i]) + " != " + local(b.locals[i])};
    if (auto d = num("local count", int(a.locals.size()), int(b.locals.size())); !d.empty()) return d;
    for (std::size_t i = 0; i < std::min(a.upvalues.size(), b.upvalues.size()); i++)
        if (a.upvalues[i] != b.upvalues[i])
            return {path + ": upvalue " + std::to_string(i) + ": " + latin1_to_utf8(a.upvalues[i]) + " != " +
                    latin1_to_utf8(b.upvalues[i])};
    if (auto d = num("upvalue name count", int(a.upvalues.size()), int(b.upvalues.size())); !d.empty()) return d;
    for (std::size_t i = 0; i < a.protos.size(); i++)
        if (auto d = compare_protos(a.protos[i], b.protos[i],
                                    path + "/" + std::to_string(i) + " (line " + std::to_string(a.protos[i].line) + ")");
            !d.empty())
            return d;
    return {};
}

#ifdef _WIN32
std::string shell_quote(const std::string &s) { return "\"" + s + "\""; }
const char *const LUAC_PREFIX = "";   // mc2vr_luac.exe runs natively
const char *const WINE_DRIVE = "";
#else
std::string shell_quote(const std::string &s)
{
    std::string q = "'";
    for (char c : s)
        q += c == '\'' ? std::string("'\\''") : std::string(1, c);
    return q + "'";
}
const char *const LUAC_PREFIX = "WINEDEBUG=-all wine ";
const char *const WINE_DRIVE = "Z:";
#endif

// Every asset file (package.toml, assets, fragments) rewritten in the canonical form the editor
// writes; --check: only list the files that aren't (exit 1 if any).
int cmd_format(const fs::path &assets_dir, const Args &a)
{
    Assets man(assets_dir);
    bool check = a.get("check").has_value();
    int changed = 0;
    for (const fs::path &f : man.files()) {
        std::ifstream in(f, std::ios::binary);
        std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        Value data = parse_toml(text, f.string());
        if (write_toml(data) == text)
            continue;
        changed++;
        std::cout << (check ? "not canonical: " : "formatted: ") << fs::relative(f, assets_dir).generic_string() << "\n";
        if (!check)
            save_toml(f, data);
    }
    return check && changed ? 1 : 0;
}

// Stripped of their VR regions, our scripts compile to the stock modules (compare_protos), and the
// INFO/DEPS we generate equal the stock file's (docs/mod_scripts.md). Runs mc2vr_luac.exe (under Wine
// on Linux, WINEPREFIX from the environment). Exit 1 on a mismatch.
int cmd_check_scripts(const fs::path &assets_dir, const Args &a)
{
    auto game_data = opt_path(a, "game-data");
    auto luac = opt_path(a, "luac");
    if (!game_data || !luac)
        throw UsageError("check-scripts: --game-data <GAME_DIR>/data --luac <mc2vr_luac.exe>");
    WadReader wad((*game_data / "vz.wad").string());
    fs::path tmp = fs::temp_directory_path() / ("mc2vr_check_scripts." + std::to_string(::getpid()));
    fs::create_directories(tmp);
    struct Cleanup {
        fs::path p;
        ~Cleanup() { std::error_code ec; fs::remove_all(p, ec); }
    } cleanup{tmp};
    int failed = 0;
    for (const auto &[name, src] : Assets(assets_dir).scripts()) {
        Bytes raw = read_bytes(src);
        std::string text(raw.begin(), raw.end());   // latin-1 bytes
        std::string stripped_text = strip_vr(text, src.string());
        fs::path stripped = tmp / (name + ".lua"), out = tmp / (name + ".luac"), log = tmp / (name + ".log");
        write_atomic(stripped, Bytes(stripped_text.begin(), stripped_text.end()));
        std::string cmd = LUAC_PREFIX + shell_quote(fs::absolute(*luac).string()) + " " +
                          shell_quote(WINE_DRIVE + stripped.string()) + " " + shell_quote(WINE_DRIVE + out.string()) + " " +
                          shell_quote(name) + " >" + shell_quote(log.string()) + " 2>&1";
        if (std::system(cmd.c_str()) != 0 || !fs::exists(out)) {
            Bytes l = fs::exists(log) ? read_bytes(log) : Bytes{};
            std::cout << name << ": compile failed: " << std::string(l.begin(), l.end()) << "\n";
            failed++;
            continue;
        }
        std::optional<Bytes> stock_file = wad.find_file(name, TYPE_SCRIPT);
        if (!stock_file) {
            std::cout << name << ": no stock script of that name in vz.wad (a new module: nothing to check)\n";
            continue;
        }
        auto stock = read_script_file(*stock_file);
        Bytes ours_chunk = read_bytes(out);
        auto diff = compare_protos(lua::parse_chunk(ours_chunk).first, lua::parse_chunk(stock["BINN"]).first, "main");
        auto mine = read_script_file(script_file(name, ours_chunk));
        std::string meta;
        for (const char *t : {"INFO", "DEPS"})
            if (mine.count(t) != stock.count(t) || (mine.count(t) && mine[t] != stock[t]))
                meta += (meta.empty() ? "" : ", ") + std::string(t);
        if (!diff.empty() || !meta.empty()) {
            failed++;
            std::cout << name << ": DIFFERS" << (meta.empty() ? "" : " (INFO/DEPS: " + meta + ")") << "\n";
            for (const std::string &l : diff)
                std::cout << "  " << l << "\n";
        } else {
            std::cout << name << ": identical to stock (code, constants, local and upvalue names"
                      << (has_vr(text) ? "; VR regions stripped" : "") << "), INFO/DEPS identical\n";
        }
    }
    return failed ? 1 : 0;
}

// The steering wheels and seat hips from every car's driver animation (docs/vehicle_first_person.md
// "Generated placements"), a bootstrap generator: the report; --write fills in what the files lack
// (--force: overwrites the derived values; docs/mod_assets.md "Bootstrap generators").
// A bootstrap generator's tally: per file what was (or would be) added / forced, then the totals.
void print_tally(const bootstrap::Tally &t, bool write)
{
    std::cout << "\n# Files\n";
    for (const std::string &l : t.lines)
        std::cout << l << "\n";
    std::cout << t.summary(write) << "\n";
}

int cmd_fit_seats(const fs::path &assets_dir, const Args &a)
{
    auto game_data = opt_path(a, "game-data");
    if (!game_data)
        throw UsageError("fit-seats: --game-data <GAME_DIR>/data");
    seat_fit::Options opt;
    opt.game_data = *game_data;
    opt.glb_dir = a.get("glb-dir").value_or((REPO / "build/assets").string());
    if (auto t = a.get("tilt")) {
        char *end = nullptr;
        opt.tilt_deg = std::strtod(t->c_str(), &end);
        if (end == t->c_str() || *end)
            throw UsageError("fit-seats: --tilt: degrees");
    }
    fs::path exe = a.get("exe") ? fs::path(*a.get("exe")) : game_data->parent_path() / "Mercenaries2.exe";
    if (fs::is_regular_file(exe))
        opt.field_names = exe_names(exe);
    opt.names.read(REPO / "docs/reverse_engineering/data/names.txt");   // docs/reverse_engineering/asset_names.md
    Assets man(assets_dir);
    seat_fit::Result r = seat_fit::fit_seats(man, opt);
    std::cout << seat_fit::report(r);
    print_tally(bootstrap::apply(assets_dir, r.edits, a.get("force").has_value(), a.get("write").has_value()),
                a.get("write").has_value());
    if (a.get("write")) {
        // the seats needing hand placement, as a note (docs/vehicle_first_person.md "Generated placements")
        const fs::path note = REPO / "docs/vehicle_seat_hips.md";
        std::string text = "# Vehicle seats needing hand placement\n\nWritten by `mc2vr_packager fit-seats --write` "
                           "(`src/assets/seat_fit.cpp`; rewritten on every run): the first-person seats without hips "
                           "(none derived, none placed by hand in the model's file) or whose seat templates lack a VrSeat, "
                           "and the seats whose templates' clips disagree. Context: "
                           "[vehicle_first_person.md](vehicle_first_person.md#generated-placements).\n\n" +
                           seat_fit::hand_placement_note(r);
        std::ifstream in(note, std::ios::binary);
        const std::string old((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (old != text) {
            std::ofstream(note, std::ios::binary) << text;
            std::cout << "wrote " << note.string() << "\n";
        }
    }
    return 0;
}

// The guns' VrWeapon rows (docs/weapons.md "Two-handed grip"), a bootstrap generator: the report;
// --write fills in what the files lack (--force: overwrites the derived values).
int cmd_fit_weapons(const fs::path &assets_dir, const Args &a)
{
    auto game_data = opt_path(a, "game-data");
    if (!game_data)
        throw UsageError("fit-weapons: --game-data <GAME_DIR>/data");
    Assets man(assets_dir);
    weapon_fit::Result r = weapon_fit::fit_weapons(man, *game_data);
    std::cout << weapon_fit::report(r);
    print_tally(bootstrap::apply(assets_dir, r.edits, a.get("force").has_value(), a.get("write").has_value()),
                a.get("write").has_value());
    return 0;
}

int run(std::vector<std::string> argv)
{
    fs::path assets_dir = REPO / "assets";
    std::size_t i = 0;
    while (i < argv.size() && argv[i].rfind("--assets", 0) == 0) {
        if (argv[i] == "--assets") {
            if (i + 1 >= argv.size())
                throw UsageError("argument --assets: expected one argument");
            assets_dir = argv[i + 1];
            i += 2;
        } else if (argv[i].rfind("--assets=", 0) == 0) {
            assets_dir = argv[i].substr(9);
            i++;
        } else {
            break;
        }
    }
    if (i < argv.size() && (argv[i] == "-h" || argv[i] == "--help")) {
        std::cout << USAGE;
        return 0;
    }
    if (i >= argv.size())
        throw UsageError("a command is required");
    std::string cmd = argv[i];
    std::vector<std::string> rest(argv.begin() + std::ptrdiff_t(i) + 1, argv.end());
    if (cmd == "build") {
        return cmd_build(assets_dir, parse(rest, {{"-o", "out"}, {"--out", "out"}, {"--glb-dir", "glb-dir"},
                                                  {"--model-dir", "model-dir"}, {"--script-dir", "script-dir"},
                                                  {"--game-data", "game-data"}},
                                           {}));
    }
    if (cmd == "sources") {
        for (const fs::path &s : Assets(assets_dir).sources())
            std::cout << resolved(s) << "\n";
        return 0;
    }
    if (cmd == "script-sources") {
        for (const auto &[name, src] : Assets(assets_dir).scripts())
            std::cout << name << "|" << resolved(src) << "\n";
        return 0;
    }
    if (cmd == "list")
        return cmd_list(assets_dir);
    if (cmd == "resolve")
        return cmd_resolve(assets_dir, parse(rest, {{"--game-data", "game-data"}, {"--exe", "exe"}}, {}));
    if (cmd == "verify")
        return cmd_verify(assets_dir, parse(rest, {{"-q", "quiet"}, {"--quiet", "quiet"}}, {"quiet"}));
    if (cmd == "roundtrip") {
        Args a = parse(rest, {}, {});
        if (a.pos.size() != 2)
            throw UsageError("roundtrip: <wad> <block-regex>");
        RoundtripResult r = roundtrip(a.pos[0], a.pos[1]);
        for (const auto &m : r.messages)
            std::cout << m << "\n";
        std::cout << r.models << " models, " << r.identical << " byte-identical\n";
        return r.models == r.identical ? 0 : 1;
    }
    if (cmd == "materials")
        return cmd_materials(parse(rest, {}, {}));
    if (cmd == "suggest-head") {
        Args a = parse(rest, {}, {});
        if (a.pos.size() < 2)
            throw UsageError("suggest-head: <wad> <model>...");
        WadReader w(a.pos[0]);
        for (std::size_t k = 1; k < a.pos.size(); k++)
            std::cout << (k > 1 ? "\n\n" : "") << heads::report(load_model(w, a.pos[k]), a.pos[k]);
        std::cout << "\n";
        return 0;
    }
    if (cmd == "format")
        return cmd_format(assets_dir, parse(rest, {{"--check", "check"}}, {"check"}));
    if (cmd == "check-scripts")
        return cmd_check_scripts(assets_dir, parse(rest, {{"--game-data", "game-data"}, {"--luac", "luac"}}, {}));
    if (cmd == "fit-seats")
        return cmd_fit_seats(assets_dir, parse(rest, {{"--game-data", "game-data"}, {"--tilt", "tilt"}, {"--exe", "exe"}, {"--glb-dir", "glb-dir"},
                                                       {"--write", "write"}, {"--force", "force"}},
                                                {"write", "force"}));
    if (cmd == "fit-weapons")
        return cmd_fit_weapons(assets_dir, parse(rest, {{"--game-data", "game-data"}, {"--write", "write"}, {"--force", "force"}},
                                                         {"write", "force"}));
    throw UsageError("unknown command " + cmd);
}

}  // namespace

int main(int argc, char **argv)
{
    try {
        return run(std::vector<std::string>(argv + 1, argv + argc));
    } catch (const UsageError &e) {
        std::cerr << USAGE << "mc2vr_packager: error: " << e.what() << "\n";
        return 2;
    } catch (const std::exception &e) {
        std::cout.flush();
        std::cerr << "mc2vr_packager: error: " << e.what() << "\n";
        return 1;
    }
}
