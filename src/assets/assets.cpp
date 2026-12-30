#include "assets/assets.hpp"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <set>
#include <sstream>

#include <toml.hpp>   // toml++

#include "assets/components.hpp"
#include "assets/gltf.hpp"
#include "assets/inherit.hpp"
#include "assets/models.hpp"
#include "assets/templates.hpp"
#include "assets/wad.hpp"
#include "assets/toml_writer.hpp"

namespace mc2vr::assets {

// ---- File names ------------------------------------------------------------------------------

std::string file_stem_of(const std::string &name)
{
    static const char HEX[] = "0123456789ABCDEF";
    std::string out;
    for (char ch : name) {
        unsigned char c = static_cast<unsigned char>(ch);
        if (c < 0x20 || c == 0x7F || std::string_view("%/\\:*?\"<>|").find(ch) != std::string_view::npos) {
            out += '%';
            out += HEX[c >> 4];
            out += HEX[c & 15];
        } else {
            out += ch;
        }
    }
    return out;
}

std::string name_of_stem(const std::string &stem)
{
    auto hex = [](char c) {
        return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
    };
    std::string out;
    for (std::size_t i = 0; i < stem.size(); i++) {
        if (stem[i] == '%' && i + 2 < stem.size() && hex(stem[i + 1]) >= 0 && hex(stem[i + 2]) >= 0) {
            out += char(hex(stem[i + 1]) * 16 + hex(stem[i + 2]));
            i += 2;
        } else {
            out += stem[i];
        }
    }
    return out;
}

// ---- TOML ------------------------------------------------------------------------------------

namespace {

// toml++ (vendor/tomlplusplus): tables are sorted maps, so a Value's tables come out sorted by key
// (bytes): key order in a file carries no meaning.
// Floats through <charconv> (TOML_FLOAT_CHARCONV=1): locale-independent, correctly rounded.
Value convert(const toml::node &v, const std::string &where)
{
    switch (v.type()) {
    case toml::node_type::boolean: return Value::boolean(*v.value<bool>());
    case toml::node_type::integer: return Value::integer(*v.value<std::int64_t>());
    case toml::node_type::floating_point: return Value::real(*v.value<double>());
    case toml::node_type::string: return Value::string(*v.value<std::string>());
    case toml::node_type::array: {
        Value out = Value::array();
        for (const toml::node &x : *v.as_array())
            out.arr.push_back(convert(x, where));
        return out;
    }
    case toml::node_type::table: {
        Value out = Value::make_table();
        for (const auto &[k, x] : *v.as_table())
            out.table.emplace_back(std::string(k.str()), convert(x, where));
        return out;
    }
    default:
        throw AssetError(where + ": dates and times aren't asset values");
    }
}

Value parse_text(std::string_view text, const std::string &name)
{
    try {
        toml::table t = toml::parse(text, name);
        return convert(t, name);
    } catch (const toml::parse_error &err) {
        const auto &b = err.source().begin;
        throw AssetError(name + ": " + std::string(err.description()) + " (at line " + std::to_string(b.line) +
                         ", column " + std::to_string(b.column) + ")");
    }
}

}  // namespace

Value load_toml(const fs::path &path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
        throw AssetError("cannot read " + path.string());
    std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return parse_text(content, path.string());
}

Value parse_toml(const std::string &text, const std::string &name)
{
    return parse_text(text, name);
}

// ---- kinds -----------------------------------------------------------------------------------

const std::vector<Category> CATEGORIES = {
    {"components", {"component"}},
    {"models", {"rigid_model", "model"}},
    {"rigs", {}},
    {"templates", {"template"}},
    {"scripts", {"script"}},
};
const std::vector<KindInfo> KINDS = {
    {"rigid_model", false, false, ""},
    {"model", true, false, ""},
    {"template", true, true, ""},
    {"model_fragment", false, false, "model"},
    {"template_fragment", false, false, "template"},
    {"script", false, false, ""},
    {"component", false, false, ""},
};

const KindInfo *kind_info(const std::string &kind)
{
    for (const KindInfo &k : KINDS)
        if (k.name == kind)
            return &k;
    return nullptr;
}

bool inherits(const std::string &kind)
{
    const KindInfo *k = kind_info(kind);
    return k && k->inherits;
}

std::string fragment_target(const std::string &kind)
{
    const KindInfo *k = kind_info(kind);
    return k ? k->fragment_of : std::string();
}

namespace {

const char *INHERIT_FIELDS[] = {"inherits", "include", "remove"};

std::string strip_toml(const std::string &p)
{
    return p.size() >= 5 && p.compare(p.size() - 5, 5, ".toml") == 0 ? p.substr(0, p.size() - 5) : p;
}

std::string list_repr(const std::vector<std::string> &v)
{
    std::string out = "[";
    for (std::size_t i = 0; i < v.size(); i++)
        out += (i ? ", " : "") + toml_string(v[i]);
    return out + "]";
}

std::string join_quoted(const std::vector<std::string> &v, const std::string &sep, const char *q)
{
    std::string out;
    for (std::size_t i = 0; i < v.size(); i++)
        out += (i ? sep : "") + q + v[i] + q;
    return out;
}

}  // namespace

std::string Asset::kind() const
{
    const Value *k = data.get("kind");
    return k && k->is_string() ? k->s : std::string();
}

std::string where(const Asset &a, const std::string &sub)
{
    return a.file + (sub.empty() ? "" : " [" + sub + "]");
}

std::uint32_t hash_value(const Value &v)
{
    if (v.is_int())
        return std::uint32_t(v.i);
    if (v.is_string())
        return hash_of(v.s);
    throw AssetError(value_text(v) + ": a name or 8 hex digits");
}

// ---- Assets ----------------------------------------------------------------------------------

namespace {

// The .toml files under root/rel, '/'-separated relative to root: a directory's own files by name,
// then its subdirectories by name, each the same way (hidden ones skipped).
void collect(const fs::path &root, const std::string &rel, std::vector<std::string> &out)
{
    std::vector<std::string> files, dirs;
    std::error_code ec;
    fs::path dir = root / rel;
    if (!fs::is_directory(dir, ec))
        return;
    for (const auto &e : fs::directory_iterator(dir, ec)) {
        std::string fn = e.path().filename().string();
        if (fn.empty() || fn[0] == '.')
            continue;
        if (e.is_directory(ec))
            dirs.push_back(fn);
        else if (fn.size() > 5 && fn.compare(fn.size() - 5, 5, ".toml") == 0)
            files.push_back(fn);
    }
    std::sort(files.begin(), files.end());
    std::sort(dirs.begin(), dirs.end());
    for (const std::string &f : files)
        out.push_back(rel + "/" + f);
    for (const std::string &d : dirs)
        collect(root, rel + "/" + d, out);
}

}  // namespace

Assets::Assets(const fs::path &root) : dir_(root)
{
    fs::path package = dir_ / "package.toml";
    if (!fs::is_regular_file(package))
        throw AssetError(package.string() + " missing: " + dir_.string() + " is not an assets directory");
    Value pkg = load_toml(package);
    std::vector<std::string> extra;
    for (const auto &[k, v] : pkg.table)
        if (k != "block")
            extra.push_back(k);
    std::sort(extra.begin(), extra.end());
    if (!extra.empty())
        throw AssetError(package.string() + ": unknown field(s) " + list_repr(extra) + " (known: block)");
    const Value *b = pkg.get("block");
    block_ = b ? (b->is_string() ? b->s : throw AssetError(package.string() + ": block: a string")) : DEFAULT_BLOCK;

    for (const Category &cat : CATEGORIES) {
        std::vector<std::string> files;
        collect(dir_, cat.dir, files);
        for (const std::string &rel : files)
            insert(cat, rel, load_toml(dir_ / rel));
    }
}

std::vector<std::string> category_kinds(const Category &cat)
{
    std::vector<std::string> kinds = cat.kinds;
    kinds.push_back("model_fragment");
    kinds.push_back("template_fragment");
    return kinds;
}

const Asset &Assets::insert(const Category &cat, const std::string &rel, Value data)
{
    std::string stem = name_of_stem(fs::path(rel).stem().string());
    std::vector<std::string> kinds = category_kinds(cat);
    Asset a;
    a.data = std::move(data);
    a.file = rel;
    a.dir = (dir_ / rel).parent_path();
    const Value *kv = a.data.get("kind");
    std::string kind = kv && kv->is_string() ? kv->s : "";
    if (!kv || !kv->is_string() || std::find(kinds.begin(), kinds.end(), kind) == kinds.end()) {
        std::string holds;
        for (std::size_t i = 0; i < kinds.size(); i++)
            holds += (i ? " / " : "") + toml_string(kinds[i]);
        std::string all;
        for (std::size_t i = 0; i < KINDS.size(); i++)
            all += (i ? ", " : "") + KINDS[i].name;
        throw AssetError(rel + ": kind " + (kv ? value_text(*kv) : "(none)") + ": " + cat.dir + "/ holds " + holds +
                         " (kinds: " + all + ")");
    }
    if (a.data.has("name") || (a.data.has("id") && kind != "template"))
        throw AssetError(rel + ": no `" + (a.data.has("name") ? "name" : "id") +
                         "` field: the file name is the engine name");
    if (!fragment_target(kind).empty()) {
        std::vector<std::string> bad;
        for (const char *k : {"inherits", "include", "remove", "id", "wad"})
            if (a.data.has(k))
                bad.push_back(k);
        if (!bad.empty())
            throw AssetError(rel + ": a fragment has no " + join_quoted(bad, ", ", "`") + " (its includer's)");
        a.name = strip_toml(rel);
        if (const Asset *old = find_fragment(a.name))
            return const_cast<Asset &>(*old) = std::move(a);
        fragments_.push_back(std::move(a));
        return fragments_.back();
    }
    if (!inherits(kind)) {
        std::vector<std::string> bad;
        for (const char *k : INHERIT_FIELDS)
            if (a.data.has(k))
                bad.push_back(k);
        if (!bad.empty())
            throw AssetError(rel + ": " + kind + " doesn't inherit (no " + join_quoted(bad, ", ", "`") + ")");
    }
    for (const Asset &o : assets_)
        if (o.name == stem || (kind != "template" && o.kind() != "template" && hash_of(o.name) == hash_of(stem)))
            throw AssetError(rel + ": the name " + stem + " is taken by " + o.file + " (one engine name, one asset)");
    a.name = stem;
    if (kind == "component")
        component_def(a);   // a malformed definition is refused at discovery
    assets_.push_back(std::move(a));
    return assets_.back();
}

const Asset &Assets::add(const std::string &file, Value data)
{
    std::size_t slash = file.find('/');
    std::string dir = slash == std::string::npos ? std::string() : file.substr(0, slash);
    const Category *cat = nullptr;
    for (const Category &c : CATEGORIES)
        if (dir == c.dir)
            cat = &c;
    std::string stem = fs::path(file).filename().string();
    bool toml = stem.size() > 5 && stem.compare(stem.size() - 5, 5, ".toml") == 0;
    stem = toml ? stem.substr(0, stem.size() - 5) : stem;
    bool clean = file.find("//") == std::string::npos && file.find("/.") == std::string::npos;
    if (!cat || !toml || stem.empty() || !clean)
        throw AssetError(file + ": an asset file is <category>/[<folder>/...]<name>.toml, the category one of "
                                "components, models, rigs, templates, scripts");
    std::error_code ec;
    if (by_file(file) || fs::exists(dir_ / file, ec))
        throw AssetError(file + " exists already");
    if (!fragment_target(data.get("kind") && data.get("kind")->is_string() ? data.get("kind")->s : "").empty() &&
        find_fragment(strip_toml(file)))
        throw AssetError(file + ": the fragment " + strip_toml(file) + " exists already");
    return insert(*cat, file, std::move(data));
}

bool Assets::remove(const std::string &file)
{
    for (auto *list : {&assets_, &fragments_})
        for (auto it = list->begin(); it != list->end(); ++it)
            if (it->file == file) {
                list->erase(it);
                return true;
            }
    return false;
}

const Asset *Assets::find_fragment(const std::string &path) const
{
    for (const Asset &f : fragments_)
        if (f.name == path)
            return &f;
    return nullptr;
}

const Asset *Assets::by_file(const std::string &file) const
{
    for (const auto *list : {&assets_, &fragments_})
        for (const Asset &a : *list)
            if (a.file == file)
                return &a;
    return nullptr;
}

void Assets::set_data(const std::string &file, Value data)
{
    Asset *a = const_cast<Asset *>(by_file(file));
    if (!a)
        throw AssetError(file + ": not an asset file of " + dir_.string());
    const Value *kv = data.get("kind");
    if (!kv || !kv->is_string() || kv->s != a->kind())
        throw AssetError(file + ": kind " + (kv ? value_text(*kv) : "(none)") + ": the file's kind is '" + a->kind() +
                         "' (an edit can't change it)");
    a->data = std::move(data);
}

std::vector<fs::path> Assets::files() const
{
    std::vector<fs::path> out = {dir_ / "package.toml"};
    for (const Asset &a : assets_)
        out.push_back(dir_ / a.file);
    for (const Asset &f : fragments_)
        out.push_back(dir_ / f.file);
    return out;
}

namespace {

const std::string &source_of(const Asset &a)
{
    const Value *s = a.get("source");
    if (!s || !s->is_string())
        throw AssetError(a.file + ": `source` missing (the source file, relative to this file)");
    return s->s;
}

}  // namespace

std::vector<fs::path> Assets::sources() const
{
    std::vector<fs::path> out;
    for (const Asset &a : assets_) {
        if (a.kind() != "rigid_model")
            continue;
        fs::path p = a.dir / source_of(a);
        if (std::find(out.begin(), out.end(), p) == out.end())
            out.push_back(p);
    }
    return out;
}

std::vector<std::pair<std::string, fs::path>> Assets::scripts() const
{
    std::vector<std::pair<std::string, fs::path>> out;
    for (const Asset &a : assets_)
        if (a.kind() == "script")
            out.emplace_back(ascii_lower(a.name), a.dir / source_of(a));
    return out;
}

std::vector<const Asset *> Assets::overrides() const
{
    std::vector<const Asset *> out;
    for (const Asset &a : assets_)
        if (a.kind() == "model")
            out.push_back(&a);
    return out;
}

std::vector<const Asset *> Assets::templates() const
{
    std::vector<const Asset *> out;
    for (const Asset &a : assets_)
        if (a.kind() == "template")
            out.push_back(&a);
    return out;
}

const Asset *Assets::find(const std::string &name, const std::string &kind) const
{
    for (const Asset &a : assets_)
        if (a.kind() == kind && same_name(kind, a.name, name))
            return &a;
    return nullptr;
}

bool same_name(const std::string &kind, const std::string &a, const std::string &b)
{
    return kind == "template" ? a == b : hash_of(a) == hash_of(b);
}

const Asset &Assets::fragment(const std::string &path_in, const std::string &kind, const std::string &at) const
{
    std::string path = strip_toml(path_in);
    const Asset *f = find_fragment(path);
    if (!f)
        throw AssetError(at + ": include " + toml_string(path) + ": no fragment " + path + ".toml");
    if (fragment_target(f->kind()) != kind)
        throw AssetError(at + ": include " + toml_string(path) + ": a " + f->kind() + ", not a " + kind + "_fragment");
    return *f;
}

std::vector<const Asset *> Assets::included_by(const std::string &path) const
{
    std::vector<const Asset *> out;
    for (const Asset &a : assets_) {
        const Value *inc = a.get("include");
        if (!inc || !inc->is_array())
            continue;
        for (const Value &p : inc->arr)
            if (p.is_string() && strip_toml(p.s) == path) {
                out.push_back(&a);
                break;
            }
    }
    return out;
}

void Assets::check_fragments(const std::optional<fs::path> &game_data) const
{
    std::unique_ptr<World> world;
    std::unique_ptr<TemplateSchema> tschema;
    for (const Asset &f : fragments_) {
        std::string target = fragment_target(f.kind());
        std::unique_ptr<ModelSchema> mschema;
        const Schema *schema;
        if (target == "model") {
            mschema = std::make_unique<ModelSchema>(std::nullopt);
            schema = mschema.get();
        } else if (game_data) {
            if (!tschema) {
                world = std::make_unique<World>(stock_world(*game_data), component_defs(*this));
                tschema = std::make_unique<TemplateSchema>(*world);
            }
            schema = tschema.get();
        } else {
            for (const auto &[k, v] : content(f, nullptr).table) {
                bool ok = v.is_table() || v.is_array();
                if (v.is_array())
                    for (const Value &x : v.arr)
                        ok = ok && x.is_table();
                if (!ok)
                    throw AssetError(f.file + ": " + k + ": a component table ([" + k + "]) or an array of rows ([[" + k + "]])");
            }
            continue;
        }
        try {
            layer(content(f, schema), make_source(f.file), *schema);
        } catch (const InheritError &err) {
            throw AssetError(f.file + ": " + err.what());
        }
    }
}

std::string Assets::override_block(const std::string &name, int q) const
{
    auto pos = block_.rfind('\\');
    std::string dir = pos == std::string::npos ? block_ : block_.substr(0, pos);
    return dir + "\\" + name + "_P00" + std::to_string(3 - q) + "_Q" + std::to_string(q) + ".block";
}

// ---- rigid models ----------------------------------------------------------------------------

double rigid_scale(const Asset &a)
{
    for (const auto &[k, v] : a.data.table)
        if (k != "kind" && k != "source" && k != "scale" && k != "materials" && k != "nodes")
            throw AssetError(a.file + ": unknown key " + toml_string(k) + " (a rigid_model: source, scale, materials, nodes)");
    const Value *s = a.get("scale");
    if (!s)
        return 1.0;
    if (!s->is_number() || s->number() <= 0.0)
        throw AssetError(a.file + ": scale: a positive number");
    return s->number();
}

std::vector<std::string> Assets::model_names() const
{
    std::vector<std::string> out;
    for (const Asset &a : assets_)
        if (a.kind() == "rigid_model")
            out.push_back(a.name);
    return out;
}

namespace {

// Defaults of an explicit material: the W8's CFC6F101 (diffuse and ambient white, the others 0,
// identity UVs, cast_shadow, surface None).
Value material_default(const std::string &k)
{
    auto reals = [](std::initializer_list<double> l) {
        Value v = Value::array();
        for (double x : l)
            v.arr.push_back(Value::real(x));
        return v;
    };
    if (k == "colours") return reals({1.0, 1.0, 1.0, 0.0, 0.0, 0.0, 1.0, 1.0, 1.0, 0.0, 0.0, 0.0});
    if (k == "scalars") {
        Value v = Value::array();
        for (int i = 0; i < 4; i++)
            v.arr.push_back(Value::integer(0x3F800000));
        return v;
    }
    if (k == "v40") return reals({0.0, 0.0, 0.0, 0.0});
    if (k == "uv") return reals({0.0, 0.0, 1.0, 1.0, 0.0});
    if (k == "flags") return Value::array({Value::string("cast_shadow")});
    if (k == "surface") return Value::string("None");
    if (k == "textures") return Value::array();
    return Value();
}
const char *MATERIAL_DEFAULT_KEYS[] = {"colours", "scalars", "v40", "uv", "flags", "surface", "textures"};

template <std::size_t N>
void numbers_into(std::array<double, N> &out, const Value &v, const std::string &key, const char *field)
{
    if (!v.is_array() || v.arr.size() != N)
        throw AssetError("material " + key + ": " + field + ": " + std::to_string(N) + " numbers");
    for (std::size_t i = 0; i < N; i++) {
        if (!(v.arr[i].is_number() || v.arr[i].is_bool()))
            throw AssetError("material " + key + ": " + field + ": " + std::to_string(N) + " numbers");
        out[i] = v.arr[i].number();
    }
}

}  // namespace

Bytes material(const std::string &key, const Value &e_in, const std::optional<fs::path> &game_data)
{
    Value e = Value::make_table();
    for (const auto &[k, v] : e_in.table)
        if (k != "blender_material")
            e.table.emplace_back(k, v);
    if (const Value *cs = e.get("copy_stock")) {
        if (!game_data)
            throw AssetError("material " + key + " copies a stock material: pass --game-data <GAME_DIR>/data");
        const Value *wad = e.get("wad");
        std::string wad_name = wad && wad->is_string() ? wad->s : "vz.wad";
        const Value *from = e.get("from_model");
        if (!from)
            throw AssetError("material " + key + ": `from_model` missing");
        WadReader w((*game_data / wad_name).string());
        auto data = w.find_file(hash_value(*from));
        if (!data)
            throw AssetError("no Model " + (from->is_string() ? from->s : value_text(*from)) + " in " + w.path());
        Model m = Model::read(*data);
        std::uint32_t want = hash_value(*cs);
        for (Material &x : m.materials)
            if (x.name == want) {
                x.name = hash_of(key);
                return x.pack();
            }
        throw AssetError("material " + key + ": model " + (from->is_string() ? from->s : value_text(*from)) + " has no material " +
                         (cs->is_string() ? cs->s : value_text(*cs)));
    }
    if (e.has("name"))
        throw AssetError("material " + key + ": no `name` field: the key is the engine name");
    if (!e.has("shader"))
        throw AssetError("material " + key + ": `shader` missing");
    std::vector<std::string> unknown;
    for (const auto &[k, v] : e.table) {
        bool known = k == "shader";
        for (const char *d : MATERIAL_DEFAULT_KEYS)
            known = known || k == d;
        if (!known)
            unknown.push_back(k);
    }
    std::sort(unknown.begin(), unknown.end());
    if (!unknown.empty())
        throw AssetError("material " + key + ": unknown field(s) " + list_repr(unknown));
    auto val = [&](const char *k) {
        const Value *x = e.get(k);
        return x ? *x : material_default(k);
    };
    Material m;
    m.name = hash_of(key);
    numbers_into(m.colours, val("colours"), key, "colours");
    {
        Value s = val("scalars");
        if (!s.is_array() || s.arr.size() != 4)
            throw AssetError("material " + key + ": scalars: 4 integers");
        for (std::size_t i = 0; i < 4; i++) {
            if (!s.arr[i].is_int() || s.arr[i].i < 0 || s.arr[i].i > 0xFFFFFFFFll)
                throw AssetError("material " + key + ": scalars: 4 integers 0..0xffffffff");
            m.scalars[i] = std::uint32_t(s.arr[i].i);
        }
    }
    numbers_into(m.v40, val("v40"), key, "v40");
    numbers_into(m.uv, val("uv"), key, "uv");
    try {
        m.flags = material_flags_word(val("flags"));
    } catch (const ValueError &err) {
        throw AssetError("material " + key + ": " + err.what());
    }
    Value tex = val("textures");
    if (!tex.is_array())
        throw AssetError("material " + key + ": textures: a list of names");
    for (const Value &t : tex.arr)
        m.textures.push_back(hash_value(t));
    m.shader = hash_value(val("shader"));
    m.surface = hash_value(val("surface"));
    return m.pack();
}

namespace {

// glTF (+Y up) to engine model axes: engine = (x, -z, y), a rotation.
std::array<double, 3> axes_gltf_to_engine(const std::array<double, 3> &p) { return {p[0], -p[2], p[1]}; }

RigidModelSpec rigid_model(const Asset &a, const fs::path &glb_dir, const std::optional<fs::path> &game_data)
{
    const double scale = rigid_scale(a);
    const std::string &source = source_of(a);
    fs::path glb = glb_dir / (fs::path(source).stem().string() + ".glb");
    if (!fs::is_regular_file(glb))
        throw AssetError(glb.string() + " missing: export " + source +
                         " first (cmake --build build/win32 --target mc2vr_wad, or tools/blender_export_gltf.py)");
    std::vector<gltf::Primitive> prims = gltf::Glb(glb.string()).primitives();
    if (prims.empty())
        throw AssetError(glb.string() + ": no meshes");
    static const Value no_mats = Value::make_table();
    const Value *mats = a.get("materials");
    if (!mats)
        mats = &no_mats;
    if (!mats->is_table())
        throw AssetError(where(a) + ": materials: a table");
    std::map<std::string, std::string> by_blender;
    for (const auto &[key, e] : mats->table) {
        const Value *bm = e.get("blender_material");
        if (!bm)
            throw AssetError(where(a, "materials." + key) + ": `blender_material` missing");
        if (!bm->is_string())
            throw AssetError(where(a, "materials." + key) + ": `blender_material`: a string");
        if (!by_blender.emplace(bm->s, key).second)
            throw AssetError(where(a, "materials." + key) + ": duplicate `blender_material` " + toml_string(bm->s));
    }
    std::vector<std::optional<std::string>> used;
    for (const auto &p : prims)
        if (std::find(used.begin(), used.end(), p.material) == used.end())
            used.push_back(p.material);
    std::vector<std::string> missing;
    std::set<std::string> keys;
    for (const auto &m : used) {
        if (!m || !by_blender.count(*m))
            missing.push_back(m ? toml_string(*m) : "(none)");
        else
            keys.insert(by_blender[*m]);
    }
    if (!missing.empty()) {
        std::string l = "[";
        for (std::size_t i = 0; i < missing.size(); i++)
            l += (i ? ", " : "") + missing[i];
        throw AssetError(where(a) + ": " + source + ": Blender material(s) " + l +
                         "] not drawn by any of its [materials.*] (`blender_material`)");
    }
    if (keys.empty())
        throw AssetError(where(a) + ": " + source + ": no engine materials");
    // Canonical deterministic order: `keys` is sorted, matching `a.materials` key order.
    std::vector<Bytes> materials_bytes;
    std::map<std::string, std::uint32_t> key_index;
    materials_bytes.reserve(keys.size());
    for (const std::string &key : keys) {
        key_index[key] = std::uint32_t(materials_bytes.size());
        try {
            materials_bytes.push_back(material(key, *mats->get(key), game_data));
        } catch (const AssetError &err) {
            throw AssetError(where(a) + ": " + err.what());
        }
    }
    // Group primitives by material index so each part's vertex indices stay contiguous.
    RigidMesh mesh;
    mesh.parts.resize(materials_bytes.size());
    for (std::size_t mi = 0; mi < materials_bytes.size(); mi++)
        mesh.parts[mi].material = std::uint32_t(mi);
    for (std::size_t mi = 0; mi < materials_bytes.size(); mi++) {
        for (const auto &p : prims) {
            if (key_index.at(by_blender.at(*p.material)) != mi)
                continue;
            long long base = (long long)mesh.verts.size();
            std::size_t n = std::min({p.positions.size(), p.uvs.size(), p.normals.size()});
            for (std::size_t i = 0; i < n; i++)
                mesh.verts.push_back({axes_gltf_to_engine(p.positions[i]), p.uvs[i], axes_gltf_to_engine(p.normals[i])});
            for (const auto &t : p.triangles)
                mesh.parts[mi].tris.push_back({base + t[0], base + t[1], base + t[2]});
        }
    }
    for (const RigidPart &part : mesh.parts)
        for (const Tri &t : part.tris)
            for (long long i : t)
                if (i < 0 || i >= (long long)mesh.verts.size())
                    throw AssetError(glb.string() + ": a triangle index out of range");
    // [nodes.<name>]: new hardpoints, as a model override's (parent, offset, rotation), `parent` optional
    // (omitted or the asset's name: the model's one node, named after the asset).
    std::vector<rigs::Hardpoint> hardpoints;
    if (const Value *nodes = a.get("nodes")) {
        if (!nodes->is_table())
            throw AssetError(where(a) + ": nodes: a table");
        auto vec3 = [&](const Value &n, const char *key, const std::string &at) {
            std::array<double, 3> v{0, 0, 0};
            if (const Value *x = n.get(key)) {
                if (!x->is_array() || x->arr.size() != 3)
                    throw AssetError(at + ": `" + key + "`: 3 numbers");
                for (std::size_t k = 0; k < 3; k++)
                    v[k] = x->arr[k].is_number() ? x->arr[k].number() : throw AssetError(at + ": `" + key + "`: 3 numbers");
            }
            return v;
        };
        for (const auto &[key, n] : nodes->table) {
            const std::string at = where(a, "nodes." + key);
            if (!n.is_table())
                throw AssetError(at + ": a table (parent, offset, rotation)");
            for (const auto &[k, v] : n.table)
                if (k != "parent" && k != "offset" && k != "rotation")
                    throw AssetError(at + ": unknown key " + toml_string(k) + " (a hardpoint: parent, offset, rotation)");
            rigs::Hardpoint hp;
            hp.name = key;
            if (const Value *p = n.get("parent"); p && !(p->is_string() && p->s == a.name))
                hp.parent = p->is_string() ? p->s : throw AssetError(at + ": `parent`: a string");
            hp.offset = vec3(n, "offset", at);
            hp.rotation = vec3(n, "rotation", at);
            hardpoints.push_back(std::move(hp));
        }
        // a hardpoint parented to another new one after it (by name otherwise)
        std::vector<rigs::Hardpoint> ordered;
        while (!hardpoints.empty()) {
            std::size_t i = 0;
            for (std::size_t k = 0; k < hardpoints.size(); k++) {
                bool pending = std::any_of(hardpoints.begin(), hardpoints.end(),
                                           [&](const rigs::Hardpoint &o) { return o.name == hardpoints[k].parent; });
                if (!pending) {
                    i = k;
                    break;
                }
            }
            ordered.push_back(std::move(hardpoints[i]));
            hardpoints.erase(hardpoints.begin() + std::ptrdiff_t(i));
        }
        hardpoints = std::move(ordered);
    }
    for (rigs::Hardpoint &hp : hardpoints) {
        if (hp.parent.empty())
            hp.parent = a.name;
        for (double &x : hp.offset)
            x *= scale;   // the model's uniform scale: the point stays on the scaled mesh
    }
    return {a.name, mesh.scaled(scale), std::move(materials_bytes), std::move(hardpoints)};
}

}  // namespace

Model build_rigid(const RigidModelSpec &spec)
{
    Model m = build_model(spec.name, spec.mesh, spec.materials);
    try {
        rigs::append_hardpoints(m, spec.hardpoints);
    } catch (const rigs::RigError &err) {
        throw AssetError(spec.name + ": " + err.what());
    }
    return m;
}

std::vector<RigidModelSpec> Assets::models(const fs::path &glb_dir, const std::optional<fs::path> &game_data) const
{
    std::vector<RigidModelSpec> out;
    for (const Asset &a : assets_)
        if (a.kind() == "rigid_model")
            out.push_back(rigid_model(a, glb_dir, game_data));
    return out;
}

RigidModelSpec Assets::model(const Asset &a, const fs::path &glb_dir, const std::optional<fs::path> &game_data) const
{
    if (a.kind() != "rigid_model")
        throw AssetError(a.file + ": not a rigid_model");
    return rigid_model(a, glb_dir, game_data);
}

}  // namespace mc2vr::assets
