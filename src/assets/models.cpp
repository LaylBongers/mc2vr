#include "assets/models.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <set>

#include "assets/heads.hpp"
#include "assets/toml_writer.hpp"
#include "assets/rigs.hpp"

namespace mc2vr::assets {

namespace {


void numbers_check(const Value &v, std::size_t n, bool ints)
{
    bool ok = v.is_array() && v.arr.size() == n;
    if (ok)
        for (const Value &x : v.arr)
            ok = ok && (ints ? x.is_int() : x.is_number());
    if (!ok)
        throw ValueError(std::to_string(n) + (ints ? " integers" : " numbers"));
}

void check_string(const Value &v)
{
    if (!v.is_string())
        throw ValueError("a name or 8 hex digits");
}

void check_strings(const Value &v)
{
    bool ok = v.is_array();
    if (ok)
        for (const Value &x : v.arr)
            ok = ok && x.is_string();
    if (!ok)
        throw ValueError("a list of names or 8 hex digits");
}

const std::vector<std::pair<std::string, std::function<void(const Value &)>>> &material_fields()
{
    static const std::vector<std::pair<std::string, std::function<void(const Value &)>>> f = {
        {"shader", check_string},
        {"surface", check_string},
        {"flags", [](const Value &v) { material_flags_word(v); }},
        {"textures", check_strings},
        {"colours", [](const Value &v) { numbers_check(v, 12, false); }},
        {"scalars", [](const Value &v) { numbers_check(v, 4, true); }},
        {"v40", [](const Value &v) { numbers_check(v, 4, false); }},
        {"uv", [](const Value &v) { numbers_check(v, 5, false); }},
    };
    return f;
}

const std::vector<std::pair<std::string, std::function<void(const Value &)>>> &node_fields()
{
    static const std::vector<std::pair<std::string, std::function<void(const Value &)>>> f = {
        {"parent", check_string},
        {"offset", [](const Value &v) { numbers_check(v, 3, false); }},
        {"rotation", [](const Value &v) { numbers_check(v, 3, false); }},
    };
    return f;
}

Value hex_list(const std::vector<std::uint32_t> &v)
{
    Value out = Value::array();
    for (auto h : v)
        out.arr.push_back(Value::string(hex8(h)));
    return out;
}

template <std::size_t N>
Value f32_list(const std::array<double, N> &v)
{
    Value out = Value::array();
    for (double x : v)
        out.arr.push_back(Value::real(f32_decimal(x)));
    return out;
}

}  // namespace

std::pair<Key, std::string> ModelSchema::canon(const Path &path, const std::string &key, const Value *value) const
{
    if (path.empty()) {
        if (key != "materials" && key != "nodes")
            throw InheritError("unknown key " + toml_string(key) + " (a model: materials, nodes)");
        if (value && !value->is_table())
            throw InheritError(key + ": a table");
        return {Key::of(key), key};
    }
    if (path.size() == 1) {
        if (value && !value->is_table())
            throw InheritError(path[0].text() + "." + key + ": a table");
        return {Key::of_hash(hash_of(key)), key};
    }
    if (path.size() == 2) {
        const auto &checks = path[0].str == "materials" ? material_fields() : node_fields();
        const std::function<void(const Value &)> *check = nullptr;
        std::string known;
        for (const auto &[n, f] : checks) {
            known += (known.empty() ? "" : ", ") + n;
            if (n == key)
                check = &f;
        }
        if (!check)
            throw InheritError(key + ": unknown field (known: " + known + ")");
        if (value) {
            try {
                (*check)(*value);
            } catch (const ValueError &err) {
                throw InheritError(key + ": " + err.what());
            }
        }
        return {Key::of(key), key};
    }
    throw InheritError(fmt_path(path) + "." + key + ": too deep");
}

std::string ModelSchema::wad(const Asset &asset)
{
    const Value *w = asset.get("wad");
    return w && w->is_string() ? w->s : "vz.wad";
}

const ModelSchema::Stock &ModelSchema::stock_model(const std::string &name, const Asset &asset) const
{
    if (!game_data_)
        throw InheritError("a stock model: pass --game-data <GAME_DIR>/data");
    auto key = std::pair{wad(asset), name};
    auto it = cache_.find(key);
    if (it != cache_.end())
        return it->second;
    auto &w = wads_[key.first];
    if (!w)
        w = std::make_shared<WadReader>((*game_data_ / key.first).string());
    std::uint32_t h = hash_of(name);
    auto tiers = w->find_tiers(h, TYPE_MODEL);
    if (!tiers[3])
        throw InheritError("no model " + name + " in " + key.first);
    Stock st{w, std::move(*tiers[3]), {0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF}, {}};
    for (std::size_t q = 0; q < 3; q++)
        st.split[q] = std::move(tiers[q]);
    for (const WadAsset &e : w->assets())
        if (e.name == h && e.cls == ASSET_CLASS_MODEL) {
            st.slots = e.q;
            break;
        }
    return cache_[key] = std::move(st);
}

Table ModelSchema::stock(const std::string &name, const Asset &asset) const
{
    Model m = Model::read(stock_model(name, asset).data);
    SourceRef src = make_source("stock " + wad(asset) + ":" + name, true);
    auto display = [&](std::uint32_t h) {
        auto it = names_.find(h);
        return it != names_.end() ? it->second : hex8(h);
    };
    Table t(src);
    Table mats(src);
    for (const Material &x : m.materials) {
        Key k = Key::of_hash(x.name);
        if (mats.contains(k))
            continue;   // one key per hash; edits apply to every material of it
        Table mt(src);
        Value scalars = Value::array();
        for (auto s : x.scalars)
            scalars.arr.push_back(Value::integer(s));
        mt.set_leaf(Key::of("shader"), "shader", Value::string(hex8(x.shader)), src);
        mt.set_leaf(Key::of("surface"), "surface", Value::string(hex8(x.surface)), src);
        mt.set_leaf(Key::of("flags"), "flags", material_flags_names(x.flags), src);
        mt.set_leaf(Key::of("textures"), "textures", hex_list(x.textures), src);
        mt.set_leaf(Key::of("colours"), "colours", f32_list(x.colours), src);
        mt.set_leaf(Key::of("scalars"), "scalars", scalars, src);
        mt.set_leaf(Key::of("v40"), "v40", f32_list(x.v40), src);
        mt.set_leaf(Key::of("uv"), "uv", f32_list(x.uv), src);
        mats.set_table(k, display(x.name), std::move(mt));
    }
    Table nodes(src);
    std::vector<rigs::Mat> world = rigs::rest_world(m.nodes);
    for (std::size_t i = 0; i < m.nodes.size(); i++) {
        const HierNode &n = m.nodes[i];
        Table nt(src);
        if (n.parent >= 0) {
            std::size_t p = std::size_t(n.parent);
            nt.set_leaf(Key::of("parent"), "parent", Value::string(display(m.nodes[p].hash)), src);
            Value off = Value::array();
            for (int k = 0; k < 3; k++)   // to 0.1 mm: informational, without float32 noise
                off.arr.push_back(Value::real(
                    std::round((world[i][std::size_t(12 + k)] - world[p][std::size_t(12 + k)]) * 1e4) / 1e4));
            nt.set_leaf(Key::of("offset"), "offset", off, src);
        }
        nodes.set_table(Key::of_hash(n.hash), display(n.hash), std::move(nt));
    }
    t.set_table(Key::of("materials"), "materials", std::move(mats));
    t.set_table(Key::of("nodes"), "nodes", std::move(nodes));
    return t;
}

namespace {

std::string q_list(const std::vector<std::array<std::uint16_t, 4>> &entries)
{
    if (entries.empty())
        return "missing";
    std::string out = "[";
    for (std::size_t i = 0; i < entries.size(); i++) {
        out += (i ? ", [" : "[");
        for (int k = 0; k < 4; k++)
            out += (k ? ", " : "") + std::to_string(entries[i][std::size_t(k)]);
        out += "]";
    }
    return out + "]";
}

}  // namespace

ModelOverride build_override(const Asset &a, const ModelSchema &schema, const Assets &assets)
{
    const std::string &at = a.file, &name = a.name;
    const Value *inh = a.get("inherits");
    if (!inh || !inh->is_string() || !same_name("model", inh->s, name)) {   // its name or the 8 hex digits of its hash
        if (!inh)
            throw ModelError(at + ": `inherits` missing: the stock model it overrides (its own name)");
        throw ModelError(at + ": inherits " + value_text(*inh) +
                         ": deriving a new model from another isn't built (docs/mod_assets.md OPEN); to override the stock model, inherits = \"" +
                         name + "\"");
    }
    Table t, parent;
    const ModelSchema::Stock *st;
    try {
        t = resolve(a, schema, assets);
        st = &schema.stock_model(name, a);
        parent = schema.stock(name, a);
    } catch (const InheritError &err) {
        throw ModelError(err.what());
    }
    const Bytes &stock = st->data;
    Model m = Model::read(stock);
    std::uint32_t h = hash_of(name);
    std::vector<std::array<std::uint16_t, 4>> entries;
    for (const WadAsset &e : st->wad->assets())
        if (e.name == h && e.cls == ASSET_CLASS_MODEL)
            entries.push_back(e.q);
    // One entry filling a run of slots ending at Q3 (every stock model), each slot's block holding the
    // file: ours mirrors it, the higher-quality files copied (model_hier.md "Overriding a split model").
    bool run = entries.size() == 1 && entries[0][3] != 0xFFFF;
    for (std::size_t q = 0; run && q < 3; q++) {
        bool filled = entries[0][q] != 0xFFFF;
        run = filled == bool(st->split[q]) && (!filled || entries[0][q + 1] != 0xFFFF);
    }
    if (!run)
        throw ModelError(at + ": stock ASET " + q_list(entries) +
                         ": an override needs one entry filling a run of slots ending at Q3, each block holding the model");
    if (m.serialize() != stock)
        throw ModelError(at + ": the stock model doesn't round-trip");

    static const Table empty;
    const Table *mats = t.table(Key::of("materials"));
    if (!mats)
        mats = &empty;
    std::optional<std::set<std::uint32_t>> head_mats;
    for (const Entry &me : mats->items) {
        std::uint32_t mh = me.key.hash;
        std::string where = at + " [materials." + me.name + "]";
        const Table &mt = *me.table;
        if (!mt.source_stock())
            throw ModelError(where + ": no such material in the stock model (adding materials isn't built)");
        for (const Entry &leaf : mt.items) {
            if (leaf.source && leaf.source->stock)
                continue;
            const std::string &field = leaf.key.str;
            const Value &v = leaf.value;
            std::uint16_t word = 0;
            if (field == "flags") {
                try {
                    word = material_flags_word(v);
                    const Entry *pf = parent.table(Key::of("materials"))->table(me.key)->find(Key::of("flags"));
                    std::uint16_t was = material_flags_word(pf->value);
                    if ((word & FIRST_PERSON_HIDDEN) && !(was & FIRST_PERSON_HIDDEN)) {
                        if (!head_mats) {
                            Model sm = Model::read(stock);
                            heads::Suggestion s = heads::suggest(sm);
                            head_mats.emplace();
                            for (const heads::Range &r : s.ranges)
                                if (r.cls == "head")
                                    head_mats->insert(sm.materials.at(r.material).name);
                            for (std::uint32_t x : s.shared)
                                head_mats->erase(x);
                        }
                        if (!head_mats->count(mh))
                            throw ModelError(where + ": first_person_hidden on a material body ranges draw too (suggest-head): it would cut the body");
                    }
                } catch (const ValueError &err) {
                    throw ModelError(where + ": " + err.what());
                }
            }
            for (Material &x : m.materials) {
                if (x.name != mh)
                    continue;
                if (field == "flags") {
                    x.flags = word;
                } else if (field == "textures") {
                    x.textures.clear();
                    for (const Value &s : v.arr)
                        x.textures.push_back(hash_of(s.s));
                } else if (field == "shader") {
                    x.shader = hash_of(v.s);
                } else if (field == "surface") {
                    x.surface = hash_of(v.s);
                } else if (field == "scalars") {
                    for (std::size_t k = 0; k < 4; k++) {
                        if (v.arr[k].i < 0 || v.arr[k].i > 0xFFFFFFFFll)
                            throw ModelError(where + ": scalars: 'I' format requires 0 <= number <= 4294967295");
                        x.scalars[k] = std::uint32_t(v.arr[k].i);
                    }
                } else if (field == "colours") {
                    for (std::size_t k = 0; k < 12; k++) x.colours[k] = v.arr[k].number();
                } else if (field == "v40") {
                    for (std::size_t k = 0; k < 4; k++) x.v40[k] = v.arr[k].number();
                } else if (field == "uv") {
                    for (std::size_t k = 0; k < 5; k++) x.uv[k] = v.arr[k].number();
                }
            }
        }
    }

    const Table *nodes = t.table(Key::of("nodes"));
    if (!nodes)
        nodes = &empty;
    struct Pending {
        rigs::Hardpoint rec;
        std::string where;
    };
    std::vector<Pending> hardpoints;
    for (const Entry &ne : nodes->items) {
        std::string where = at + " [nodes." + ne.name + "]";
        const Table &nt = *ne.table;
        if (nt.source_stock()) {
            for (const Entry &leaf : nt.items)
                if (!(leaf.source && leaf.source->stock))
                    throw ModelError(where + ": a stock node: moving stock nodes isn't built (docs/mod_assets.md OPEN)");
            continue;
        }
        const Entry *p = nt.find(Key::of("parent"));
        if (!p || p->is_table())
            throw ModelError(where + ": `parent` missing (a new hardpoint: parent, offset, rotation)");
        rigs::Hardpoint rec;
        rec.name = ne.name;
        rec.parent = p->value.s;
        if (const Entry *o = nt.find(Key::of("offset")))
            for (std::size_t k = 0; k < 3; k++)
                rec.offset[k] = o->value.arr[k].number();
        if (const Entry *r = nt.find(Key::of("rotation")))
            for (std::size_t k = 0; k < 3; k++)
                rec.rotation[k] = r->value.arr[k].number();
        hardpoints.push_back({rec, where});
    }
    // The canonical append order (models.canonical_order): by name (bytes), except that a hardpoint
    // parented to another new hardpoint comes after it: each step takes the first hardpoint by name whose
    // parent is a stock node or an already placed hardpoint (a cycle: the first remaining one, whose
    // parent append_hardpoints then doesn't find).
    std::stable_sort(hardpoints.begin(), hardpoints.end(), [](const Pending &x, const Pending &y) { return x.rec.name < y.rec.name; });
    std::set<std::uint32_t> fresh, placed;
    for (const Pending &p : hardpoints)
        fresh.insert(hash_of(p.rec.name));
    std::vector<Pending> ordered;
    while (!hardpoints.empty()) {
        std::size_t i = 0;
        for (std::size_t k = 0; k < hardpoints.size(); k++) {
            std::uint32_t ph = hash_of(hardpoints[k].rec.parent);
            if (!fresh.count(ph) || placed.count(ph)) {
                i = k;
                break;
            }
        }
        placed.insert(hash_of(hardpoints[i].rec.name));
        ordered.push_back(std::move(hardpoints[i]));
        hardpoints.erase(hardpoints.begin() + std::ptrdiff_t(i));
    }
    for (const Pending &p : ordered) {
        try {
            rigs::append_hardpoints(m, {p.rec});
        } catch (const rigs::RigError &err) {
            throw ModelError(p.where + ": " + err.what());
        }
    }
    return {stock, m.serialize(), st->split};
}

std::vector<StockModel> stock_models(const WadReader &wad)
{
    constexpr std::uint32_t ASSET_CLASS_INSTANCES = 9, TYPE_INSTANCES = 0xE6B81A54;
    std::vector<StockModel> out;
    std::map<std::uint32_t, std::size_t> at;   // hash -> index in out
    std::set<std::uint16_t> blocks;            // the instance files' blocks (each read once)
    for (const WadAsset &a : wad.assets()) {
        if (a.cls == ASSET_CLASS_MODEL && at.emplace(a.name, out.size()).second)
            out.push_back({a.name, {}});
        if (a.cls == ASSET_CLASS_INSTANCES)
            for (int q = 3; q >= 0; q--)
                if (a.q[std::size_t(q)] != 0xFFFF) {
                    blocks.insert(a.q[std::size_t(q)]);
                    break;
                }
    }
    for (std::uint16_t b : blocks)
        for (const BlockFile &f : block_files(wad.block(b))) {
            if (f.type != TYPE_INSTANCES)
                continue;
            // "_<name> " runs: a name is printable, without spaces
            const Bytes &s = f.data;
            for (std::size_t i = 0; i < s.size(); i++) {
                if (s[i] != '_')
                    continue;
                std::size_t j = i + 1;
                while (j < s.size() && s[j] > 0x20 && s[j] <= 0x7e)
                    j++;
                if (j < s.size() && s[j] == ' ' && j > i + 1) {
                    std::string name(s.begin() + std::ptrdiff_t(i + 1), s.begin() + std::ptrdiff_t(j));
                    auto it = at.find(name_hash(name));
                    if (it != at.end() && out[it->second].name.empty())
                        out[it->second].name = name;
                }
                i = j - 1;
            }
        }
    return out;
}

}  // namespace mc2vr::assets
