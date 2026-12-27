#include "editor/model/project.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <functional>

#include "assets/animation.hpp"
#include "assets/model.hpp"
#include "assets/models.hpp"
#include "assets/package.hpp"
#include "assets/rigid.hpp"
#include "assets/rigs.hpp"
#include "assets/templates.hpp"
#include "assets/texture.hpp"
#include "assets/wad.hpp"
#include "assets/toml_writer.hpp"
#include "editor/model/references.hpp"

namespace mc2vr::editor {

using namespace assets;

const char *origin_name(Origin o)
{
    switch (o) {
    case Origin::Stock: return "stock";
    case Origin::Parent: return "parent";
    case Origin::Fragment: return "fragment";
    case Origin::ThisLayer: return "this file";
    }
    return "?";
}

std::optional<StockRef> StockRef::parse(const std::string &id)
{
    if (id.rfind("stock:", 0) != 0)
        return std::nullopt;
    std::size_t slash = id.find('/', 6);
    if (slash == std::string::npos || slash + 1 >= id.size())
        return std::nullopt;
    return StockRef{id.substr(6, slash - 6), id.substr(slash + 1)};
}

const std::vector<std::string> &meta_keys()
{
    static const std::vector<std::string> keys = {"kind", "inherits", "id", "include", "remove", "wad"};
    return keys;
}

const char *node_kind_name(NodeKind k)
{
    return k == NodeKind::Bone ? "bone" : "hardpoint";
}

std::string join_path(const KeyPath &p)
{
    std::string out;
    for (const std::string &s : p)
        out += (out.empty() ? "" : ".") + s;
    return out;
}

std::vector<PropertyRow> filter_properties(const std::vector<PropertyRow> &rows, const std::string &filter)
{
    if (filter.empty())
        return rows;
    auto lower = [](std::string s) {
        for (char &c : s)
            c = char(std::tolower(static_cast<unsigned char>(c)));
        return s;
    };
    std::string f = lower(filter);
    // depth-first rows: a match keeps the open ancestors (the rows on the stack of tables above it)
    std::vector<bool> keep(rows.size(), false);
    std::vector<std::size_t> above;   // indices of the tables enclosing the current row
    for (std::size_t i = 0; i < rows.size(); i++) {
        while (!above.empty() && rows[above.back()].depth >= rows[i].depth)
            above.pop_back();
        if (lower(join_path(rows[i].path)).find(f) != std::string::npos || lower(rows[i].value).find(f) != std::string::npos) {
            keep[i] = true;
            for (std::size_t a : above)
                keep[a] = true;
        }
        if (rows[i].table)
            above.push_back(i);
    }
    std::vector<PropertyRow> out;
    for (std::size_t i = 0; i < rows.size(); i++)
        if (keep[i])
            out.push_back(rows[i]);
    return out;
}

namespace {

constexpr std::size_t MAX_UNDO = 200;

const std::vector<std::string> &META = meta_keys();

std::optional<double> num(const Value *v)
{
    if (v && v->is_number())
        return v->number();
    return std::nullopt;
}


std::array<double, 3> vec3(const Value *v)
{
    std::array<double, 3> out{0, 0, 0};
    if (v && v->is_array())
        for (std::size_t k = 0; k < 3 && k < v->arr.size(); k++)
            out[k] = num(&v->arr[k]).value_or(0.0);
    return out;
}

}  // namespace

Project::Project(ProjectPaths paths) : paths_(std::move(paths))
{
    assets_ = std::make_unique<Assets>(paths_.assets);
    // the name dictionary, the surest sources first (the first name of a hash wins)
    for (const fs::path &t : paths_.name_tables)
        names_.read(t);
    if (paths_.game_data) {
        try {
            WadReader vz((*paths_.game_data / "vz.wad").string());
            for (const StockModel &m : assets::stock_models(vz)) {
                stock_models_.insert(m.hash);
                names_.add(m.hash, m.name);
            }
            for (const assets::StockAnimation &a : assets::stock_animations(vz))
                stock_animations_.emplace(a.hash, a.block);
        } catch (const std::exception &) {
            // no vz.wad: no stock models
        }
    }
    // our assets' engine names (not a fragment's path) and hardpoints
    for (const auto *list : {&assets_->assets(), &assets_->fragments()})
        for (const Asset &a : *list) {
            if (fragment_target(a.kind()).empty())
                names_.add(a.name);
            if (const Value *nodes = a.get("nodes"); nodes && nodes->is_table())
                for (const auto &[n, v] : nodes->table)
                    names_.add(n);
        }
    if (paths_.game_data)
        names_.add_all(exe_names(paths_.game_data->parent_path() / "Mercenaries2.exe"));
    try {
        for (const ComponentDef &c : component_defs(*assets_))   // ours: not in the exe's strings
            for (const ComponentDef::Field &f : c.fields)
                names_.add(f.name);
    } catch (const std::exception &) {
        // a malformed definition: refused at discovery already
    }
    model_schema_ = std::make_unique<ModelSchema>(paths_.game_data, names_.map());
}

Project::~Project() = default;

const std::vector<std::string> &Project::wads() const
{
    if (!wads_) {
        wads_.emplace();
        if (paths_.game_data) {
            std::error_code ec;
            for (const auto &e : fs::directory_iterator(*paths_.game_data, ec))
                if (e.path().extension() == ".wad")
                    wads_->push_back(e.path().filename().string());
            std::sort(wads_->begin(), wads_->end());
        }
    }
    return *wads_;
}

std::vector<std::string> Project::included_by(const std::string &file) const
{
    std::vector<std::string> out;
    const Asset *a = assets_->by_file(file);
    if (!a || fragment_target(a->kind()).empty())
        return out;
    for (const Asset *u : assets_->included_by(a->name))
        out.push_back(u->file);
    return out;
}

std::unique_ptr<Document> Project::peek(const std::string &kind, const std::string &name)
{
    if (const Asset *a = assets_->find(name, kind))
        return std::make_unique<Document>(*this, layer_for(a->file));
    return std::make_unique<Document>(*this, stock_ref(kind, name));
}

Layer &Project::layer_for(const std::string &file)
{
    auto it = layers_.find(file);
    if (it == layers_.end())
        it = layers_.emplace(file, std::make_unique<Layer>(*assets_, file)).first;
    return *it->second;
}

const Schema *Project::schema_for(const std::string &k) const
{
    if (k == "model")
        return model_schema_.get();
    if (k == "template") {
        if (!paths_.game_data)
            throw AssetError("templates resolve over the stock template database: set the game data directory");
        if (!template_schema_) {
            world_ = std::make_unique<World>(stock_world(*paths_.game_data), component_defs(*assets_));
            template_schema_ = std::make_unique<TemplateSchema>(*world_, names_.map());
        }
        return template_schema_.get();
    }
    return nullptr;
}

Document &Project::open(const std::string &file)
{
    if (Document *d = find(file))
        return *d;
    if (std::optional<StockRef> stock = StockRef::parse(file)) {
        if (!paths_.game_data)
            throw AssetError(file + ": stock assets need the game data directory");
        auto doc = std::make_unique<Document>(*this, *stock);
        if (stock->kind == "model") {
            model_schema_->stock_model(stock->name, doc->asset());   // InheritError if there is none
        } else if (stock->kind == "template") {
            if (!world()->names.count(stock->name))
                throw AssetError(file + ": no stock template of that Name");
        } else if (stock->kind == "animation") {
            animation(hash_of(stock->name));   // AssetError if there is none, or not a skeletal clip
        } else {
            throw AssetError(file + ": no stock assets of kind " + stock->kind);
        }
        docs_.push_back(std::move(doc));
        return *docs_.back();
    }
    if (!assets_->by_file(file))
        throw AssetError(file + ": not an asset file of " + paths_.assets.string());
    docs_.push_back(std::make_unique<Document>(*this, layer_for(file)));
    return *docs_.back();
}

Document *Project::find(const std::string &file)
{
    for (auto &d : docs_)
        if (d->file() == file)
            return d.get();
    return nullptr;
}

void Project::close(const std::string &file, bool discard)
{
    auto find = [&] { return std::find_if(docs_.begin(), docs_.end(), [&](const auto &d) { return d->file() == file; }); };
    auto it = find();
    if (it == docs_.end())
        return;
    bool drop = false;              // a new file never saved: it goes
    std::set<Document *> resolving;  // the other documents resolving from it, before it goes
    if ((*it)->dirty()) {
        if (!discard)
            throw AssetError(file + " has unsaved changes");
        if (layers_.at(file)->on_disk()) {
            (*it)->revert();
            it = find();
        } else {
            drop = true;
            for (auto &d : docs_)
                if (d.get() != it->get() && (d->depends_on().count(file) || (d->stock_ && override_of(*d->stock_) == file)))
                    resolving.insert(d.get());
        }
    }
    history_.erase(file);
    docs_.erase(it);
    if (drop) {
        assets_->remove(file);
        layers_.erase(file);
        layer_changed(file, Change::Type::Removed, nullptr, resolving);
    }
}

bool Project::dirty() const
{
    return !dirty_files().empty();
}

std::vector<std::string> Project::dirty_files() const
{
    std::vector<std::string> out;
    for (const auto &[file, l] : layers_)
        if (l->dirty())
            out.push_back(file);
    return out;
}

void Project::save_all()
{
    for (auto &[file, l] : layers_)
        if (l->dirty()) {
            l->save();
            layer_changed(file, Change::Type::Saved);
        }
}

std::string Project::create(const NewAsset &na)
{
    if (na.name.empty())
        throw AssetError("a new asset needs a name");
    Value data = Value::make_table();
    data.set("kind", Value::string(na.kind));
    if (!na.inherits.empty())
        data.set("inherits", Value::string(na.inherits));
    bool templ = na.kind == "template" && paths_.game_data;
    if (templ) {
        schema_for("template");   // the stock world
        if (na.inherits != na.name && !world_->names.count(na.name)) {
            // a new template (a new Name: derived or from scratch) needs a new id: the first free one of ours
            std::set<std::uint32_t> used;
            for (const Asset *t : assets_->templates())
                if (const Value *id = t->get("id"); id && id->is_string())
                    used.insert(std::uint32_t(std::strtoul(id->s.c_str(), nullptr, 16)));
            std::uint32_t id = NEW_TEMPLATE_IDS[0];
            while (used.count(id))
                id++;
            data.set("id", Value::string(hex8(id)));
        }
    }
    std::string file = na.file();
    const Asset &a = assets_->add(file, data);
    try {
        if (templ)   // everything the package build checks of a template
            build_world(stock_world(*paths_.game_data), {&a}, *assets_);
        else if (inherits(a.kind()) && paths_.game_data)
            resolve(a, *schema_for(a.kind()), *assets_);
        Layer &l = layer_for(file);
        l.save();
    } catch (...) {
        layers_.erase(file);
        assets_->remove(file);
        throw;
    }
    layer_changed(file, Change::Type::Created);
    return file;
}

StockRef Project::stock_ref(const std::string &kind, const std::string &name) const
{
    if (kind != "model" && kind != "animation")
        return {kind, name};
    std::uint32_t h = hash_of(name);
    const std::string *n = names_.find(h);
    return {kind, n ? *n : hex8(h)};
}

std::string Project::override_of(const StockRef &stock) const
{
    const Asset *a = assets_->find(stock.name, stock.kind);
    if (!a)
        return {};
    const Value *inh = a->get("inherits");
    return inh && inh->is_string() && same_name(stock.kind, inh->s, stock.name) ? a->file : std::string();
}

std::string Project::create_override(const StockRef &stock)
{
    if (std::string file = override_of(stock); !file.empty())
        return file;
    if (!stock.overridable())
        throw AssetError("stock " + stock.kind + " assets can't be overridden");
    if (stock.name.find('/') != std::string::npos)
        throw AssetError("stock " + stock.name + ": a name with '/' can't be an asset file name");
    return create({stock.kind == "model" ? "models" : "templates", stock.kind, stock.name, stock.name});
}

std::string Project::template_name(std::uint32_t id) const
{
    const World *w = world();
    if (!w)
        return {};
    if (template_names_.empty())
        for (const auto &[name, ids] : w->names)
            for (std::uint32_t i : ids)
                template_names_.emplace(i, name);
    auto it = template_names_.find(id);
    return it == template_names_.end() ? std::string() : it->second;
}

const World *Project::world() const
{
    if (!paths_.game_data)
        return nullptr;
    schema_for("template");
    return world_.get();
}

bool Project::can_undo(const std::string &file) const
{
    auto it = history_.find(file);
    return it != history_.end() && !it->second.undo.empty();
}

bool Project::can_redo(const std::string &file) const
{
    auto it = history_.find(file);
    return it != history_.end() && !it->second.redo.empty();
}

void Project::undo(const std::string &file)
{
    if (!can_undo(file))
        return;
    History &h = history_[file];
    Layer &l = layer_for(file);
    h.redo.push_back(l.data());
    l.replace(std::move(h.undo.back()));
    h.undo.pop_back();
    layer_changed(file, Change::Type::Edited);
}

void Project::redo(const std::string &file)
{
    if (!can_redo(file))
        return;
    History &h = history_[file];
    Layer &l = layer_for(file);
    h.undo.push_back(l.data());
    l.replace(std::move(h.redo.back()));
    h.redo.pop_back();
    layer_changed(file, Change::Type::Edited);
}

void Project::edited(const std::string &file, Value before, Change::Type type, std::shared_ptr<const View> built)
{
    History &h = history_[file];
    h.undo.push_back(std::move(before));
    if (h.undo.size() > MAX_UNDO)
        h.undo.erase(h.undo.begin());
    h.redo.clear();
    layer_changed(file, type, std::move(built));
}

int Project::subscribe(Observer o)
{
    observers_[next_observer_] = std::move(o);
    return next_observer_++;
}

void Project::unsubscribe(int id)
{
    observers_.erase(id);
}

void Project::layer_changed(const std::string &file, Change::Type type, std::shared_ptr<const View> built,
                            const std::set<Document *> &resolving)
{
    Change c{type, file, {}};
    // a template changed (or a file went: whatever it was): the resolved world is built again
    const Asset *changed = assets_->by_file(file);
    if (type != Change::Type::Saved &&
        (!changed || changed->kind() == "template" || changed->kind() == "template_fragment"))
        resolved_world_built_ = false;
    for (auto &d : docs_) {
        bool hit = d->file() == file || resolving.count(d.get());
        // a stock document whose override this new file is
        if (type == Change::Type::Created && d->stock_ && override_of(*d->stock_) == file)
            hit = true;
        if (type != Change::Type::Saved) {
            // a fragment's includers can change with any asset's `include`
            if (d->fragment()) {
                std::vector<std::string> hosts = d->included_by();
                if (hosts != d->hosts_) {
                    d->hosts_ = hosts;
                    if (std::find(hosts.begin(), hosts.end(), d->host_) == hosts.end())
                        d->host_ = hosts.empty() ? std::string() : hosts.front();
                    hit = true;
                }
            }
            if (!hit && (d->depends_on().count(file) || d->attachments_use(file)))
                hit = true;
            if (hit) {
                d->invalidate();
                if (d->file() == file) {
                    if (built)
                        d->view_ = built;
                    // the selected hardpoint may be gone (undo, revert)
                    if (!d->selected_foreign_ && !d->hardpoint(d->selected_)) {
                        const std::vector<Hardpoint> &hps = d->hardpoints();
                        d->selected_ = hps.empty() ? std::string() : hps.front().name;
                    }
                }
            }
        }
        if (hit)
            c.affected.push_back(d->file());
    }
    notify(c);
}

void Project::notify(const Change &c)
{
    // copied: an observer may (un)subscribe
    std::map<int, Observer> obs = observers_;
    for (auto &[id, o] : obs)
        o(c);
}

// ---- Document ----------------------------------------------------------------------------------

Document::Document(Project &project, StockRef stock) : project_(&project), stock_(std::move(stock))
{
    stock_asset_.name = stock_->name;
    stock_asset_.file = stock_->id();
    stock_asset_.data = Value::make_table();
    stock_asset_.data.set("kind", Value::string(stock_->kind));
    if (stock_->kind == "animation")
        seat_ = project.last_seat();
}

Document::Document(Project &project, Layer &layer) : project_(&project), layer_(&layer)
{
    hosts_ = included_by();
    host_ = hosts_.empty() ? std::string() : hosts_.front();
    const std::vector<Hardpoint> &hps = hardpoints();
    if (!hps.empty())
        selected_ = hps.front().name;
}

const std::string &Document::file() const
{
    return layer_ ? layer_->file() : stock_asset_.file;
}

const Asset &Document::asset() const
{
    return layer_ ? layer_->asset() : stock_asset_;
}

std::string Document::view_label(const Asset &target) const
{
    if (stock_)
        return target.name + " (stock)";
    return &target == &asset() ? target.name : target.name + " (preview of " + file() + ")";
}

void Document::require_editable() const
{
    if (!layer_)
        throw AssetError(file() + " is a stock asset: read-only (create an override to edit it)");
}

std::string Document::override_file() const
{
    return stock_ ? project_->override_of(*stock_) : std::string();
}

std::string Document::create_override()
{
    if (!stock_)
        throw AssetError(file() + " is not a stock asset");
    return project_->create_override(*stock_);
}

std::string Document::title() const
{
    if (!stock_) {
        // our file: its name, with its engine identity (a template its id, the rest a name hash)
        const Asset &a = asset();
        std::string k = kind();
        if (!fragment_target(k).empty())
            return fs::path(file()).stem().string();
        const std::string &name = a.name;
        if (k == "template") {
            if (const Value *id = a.get("id"); id && id->is_string())
                return name + " (" + id->s + ")";
            if (const World *w = project_->world())
                if (auto it = w->names.find(a.name); it != w->names.end() && it->second.size() == 1)
                    return name + " (" + hex8(it->second.front()) + ")";
            return name;
        }
        return is_hex8(a.name) ? project_->names_.label(a.name) : name + " (" + hex8(hash_of(a.name)) + ")";
    }
    if (stock_->kind == "model" || stock_->kind == "animation")
        return is_hex8(stock_->name) ? project_->names_.label(stock_->name) : stock_->name + " (" + hex8(hash_of(stock_->name)) + ")";
    if (const World *w = project_->world())
        if (auto it = w->names.find(stock_->name); it != w->names.end() && it->second.size() == 1)
            return stock_->name + " (" + hex8(it->second.front()) + ")";
    return stock_->name;
}

std::string Document::kind() const
{
    return asset().kind();
}

bool Document::fragment() const
{
    return !fragment_target(kind()).empty();
}

bool Document::dirty() const
{
    return layer_ && layer_->dirty();
}

std::vector<std::string> Document::included_by() const
{
    return project_->included_by(file());
}

void Document::set_preview_host(const std::string &file)
{
    std::vector<std::string> hosts = included_by();
    if (std::find(hosts.begin(), hosts.end(), file) == hosts.end())
        throw AssetError(file + " doesn't include " + this->file());
    if (host_ == file)
        return;
    host_ = file;
    invalidate();
    project_->notify({Change::Type::View, this->file(), {this->file()}});
}

const Asset *Document::target() const
{
    if (!fragment())
        return &asset();
    return host_.empty() ? nullptr : project_->assets_->by_file(host_);
}

std::set<std::string> Document::depends_on() const
{
    std::set<std::string> out = {file()};
    const Asset *t = target();
    const Assets &as = *project_->assets_;
    // the target, its includes, then its parent (our asset of that name and kind), and so on
    for (int guard = 0; t && guard < 32; guard++) {
        out.insert(t->file);
        if (const Value *inc = t->get("include"); inc && inc->is_array())
            for (const Value &e : inc->arr)
                if (e.is_string())
                    if (const Asset *f = as.find_fragment(e.s))
                        out.insert(f->file);
        const Value *inh = t->get("inherits");
        if (!inh || !inh->is_string())
            break;
        const Asset *parent = as.find(inh->s, t->kind());
        t = parent && parent != t && !out.count(parent->file) ? parent : nullptr;
    }
    return out;
}

const Table &Document::resolve_target() const
{
    if (!resolved_ && resolve_error_.empty()) {
        try {
            const Asset *t = target();
            if (!t)
                throw AssetError(file() + " is included by no asset: nothing to resolve it on");
            if (!project_->paths_.game_data)
                throw AssetError("resolving needs the stock assets: set the game data directory");
            resolved_ = stock_ ? project_->schema_for(t->kind())->stock(stock_->name, *t)
                               : resolve(*t, *project_->schema_for(t->kind()), *project_->assets_);
        } catch (const std::exception &e) {
            resolve_error_ = e.what();
        }
    }
    if (!resolved_)
        throw AssetError(resolve_error_);
    return *resolved_;
}

void Document::forget() const
{
    resolved_.reset();
    resolve_error_.clear();
    nodes_.reset();
    materials_.reset();
    components_.reset();
    file_fields_.reset();
    hardpoints_.reset();
    attachments_.reset();
}

Resolved<std::vector<PropertyRow>> Document::properties() const
{
    Resolved<std::vector<PropertyRow>> result;
    std::vector<PropertyRow> &out = result.value;
    const std::string &file = this->file();
    // the file's own top-level meta keys
    for (const std::string &m : META)
        if (const Value *v = layer_ ? layer_->get({m}) : nullptr) {
            PropertyRow r;
            r.name = m;
            r.path = {m};
            r.value = toml_inline(*v);
            r.origin = Origin::ThisLayer;
            r.source = file;
            r.editable = m != "kind";
            out.push_back(std::move(r));
        }
    std::string k = kind();
    if (!inherits(k) && !fragment()) {
        // a kind that doesn't inherit: the file's keys are the asset
        std::function<void(const Value &, KeyPath, int)> walk = [&](const Value &t, KeyPath path, int depth) {
            for (const auto &[key, v] : sorted(t).table) {
                if (depth == 0 && std::find(META.begin(), META.end(), key) != META.end())
                    continue;
                PropertyRow r;
                r.depth = depth;
                r.name = key;
                r.path = path;
                r.path.push_back(key);
                r.origin = layer_ ? Origin::ThisLayer : Origin::Stock;
                r.source = file;
                r.table = v.is_table();
                r.overridden = layer_ != nullptr;
                if (!r.table) {
                    r.value = toml_inline(v);
                    r.editable = layer_ != nullptr;
                }
                out.push_back(r);
                if (v.is_table())
                    walk(v, r.path, depth + 1);
            }
        };
        walk(asset().data, {}, 0);
        return result;
    }
    const Table *t = nullptr;
    try {
        t = &resolve_target();
    } catch (const std::exception &e) {
        result.error = e.what();
        return result;
    }
    auto origin = [&](const SourceRef &s) { return origin_of(s); };
    std::function<void(const Table &, KeyPath, int, bool)> flatten = [&](const Table &tb, KeyPath path, int depth,
                                                                         bool in_rows) {
        for (const Entry &e : tb.items) {
            PropertyRow r;
            r.depth = depth;
            std::string written = tb.rows ? e.key.text() : e.name;
            r.name = tb.rows ? "[" + e.key.text() + "]" : e.name;
            r.path = path;
            r.path.push_back(written);
            if (e.is_table()) {
                r.table = true;
                r.rows = e.table->rows;
                r.origin = origin(e.table->source);
                r.source = e.table->source ? e.table->source->label : std::string();
                r.overridden = e.table->touched();
                out.push_back(r);
                flatten(*e.table, r.path, depth + 1, in_rows || e.table->rows);
            } else {
                r.value = toml_inline(e.value);
                annotate(r, e.value);
                r.origin = origin(e.source);
                r.source = e.source ? e.source->label : std::string();
                // a row's field: rows are set as a whole array (OPEN: row editing)
                r.editable = !in_rows && editable();
                out.push_back(r);
            }
        }
    };
    flatten(*t, {}, 0, false);
    return result;
}

Origin Document::origin_of(const SourceRef &s) const
{
    if (!s || s->stock)
        return Origin::Stock;
    if (s->label == file())
        return Origin::ThisLayer;
    const Asset *a = project_->assets_->by_file(s->label);
    return a && !fragment_target(a->kind()).empty() ? Origin::Fragment : Origin::Parent;
}

Field Document::field_of(const Entry &e, const KeyPath &path, bool editable) const
{
    Field f;
    f.name = e.name;
    f.path = path;
    f.value = toml_inline(e.value);
    f.data = e.value;
    annotate(f, e.value);
    f.origin = origin_of(e.source);
    f.source = e.source ? e.source->label : std::string();
    f.editable = editable && this->editable();
    if (!this->editable())
        f.locked = STOCK_LOCKED;
    type_field(f);
    return f;
}

void Document::fields_of(const Table &t, const KeyPath &path, bool editable, std::vector<Field> &out,
                         const std::string &prefix) const
{
    for (const Entry &e : t.items) {
        KeyPath p = path;
        p.push_back(t.rows ? e.key.text() : e.name);
        std::string name = prefix + (t.rows ? "[" + e.key.text() + "]" : e.name);
        if (e.is_table()) {
            fields_of(*e.table, p, editable && !e.table->rows, out, name + ".");
            continue;
        }
        Field f = field_of(e, p, editable);
        if (is_hex8(e.name))
            f.name = prefix + f.name;   // annotate named the key
        else
            f.name = name;
        out.push_back(std::move(f));
    }
}

const std::map<std::uint32_t, bool> &Document::stock_bones(const Asset &target) const
{
    if (bones_of_ != target.name) {
        stock_bones_.clear();
        bones_of_ = target.name;
        try {
            Model m = Model::read(project_->model_schema_->stock_model(stock_ ? stock_->name : target.name, target).data);
            for (const HierNode &n : m.nodes)
                stock_bones_[n.hash] = (n.flag & 1) != 0;
        } catch (const std::exception &) {
            // no stock model: every node is ours (hardpoints)
        }
    }
    return stock_bones_;
}

void Document::annotate(PropertyRow &r, const Value &v) const
{
    // a key that is a hash: its name (a material, a node)
    if (is_hex8(r.name))
        r.name = project_->names_.label(r.name);
    if (!v.is_string())
        return;
    std::string k = target() ? target()->kind() : kind();
    const ReferenceRule *ref = reference_rule(k, r.path);
    bool asset = ref && ref->target == FieldType::Target::Asset;
    if (!is_hex8(v.s)) {
        // a template reference written as a Name (a link row's child): its id and link
        const World *w = project_->world();
        if (!asset || ref->storage != FieldType::Storage::TemplateId || !w)
            return;
        try {
            std::uint32_t id = template_ref(*w, *project_->assets_, v.s);
            const Asset *ours = project_->assets_->find(v.s, "template");   // ours: derived or an override
            r.link = ours ? ours->file : StockRef{"template", v.s}.id();
            r.display = v.s + " (" + hex8(id) + ")";
        } catch (const std::exception &) {
            // no such template: shown as written (the build refuses it)
        }
        return;
    }
    std::uint32_t h = hash_of(v.s);
    // a hash / id naming an asset (the reference table): its name and link
    if (asset) {
        std::string name, target_kind;
        bool model = std::find(ref->kinds.begin(), ref->kinds.end(), "model") != ref->kinds.end();
        if (ref->storage == FieldType::Storage::Hash && model && project_->stock_models_.count(h)) {
            const std::string *n = project_->names_.find(h);
            name = n ? *n : hex8(h);
            target_kind = "model";
        } else if (ref->storage == FieldType::Storage::TemplateId) {
            name = project_->template_name(h);
            target_kind = "template";
        }
        if (!name.empty()) {
            StockRef target{target_kind, name};
            std::string ours = project_->override_of(target);
            r.link = ours.empty() ? target.id() : ours;
            r.display = name == v.s ? v.s : name + " (" + v.s + ")";
            return;
        }
    }
    if (const std::string *n = project_->names_.find(h))
        r.display = *n + " (" + v.s + ")";
}

void Document::set_property(const KeyPath &path, const std::string &toml_text)
{
    require_editable();
    Value parsed = parse_toml("v = " + toml_text, "value");
    set_value(path, *parsed.get("v"));
}

void Document::set_value(const KeyPath &path, const Value &v)
{
    require_editable();
    if (path.size() >= 3 && multi_row(path[0])) {   // a row field: the rows restated
        std::vector<Value> rs = rows(path[0]);
        std::size_t i = std::stoul(path[1]);
        if (i >= rs.size())
            throw AssetError(path[0] + " has no row " + path[1]);
        set_value_at(rs[i], KeyPath(path.begin() + 2, path.end()), v);
        set_rows(path[0], std::move(rs));
        return;
    }
    Value next = layer_->data();
    set_value_at(next, path, v);
    apply(std::move(next));
}

void Document::apply(Value next)
{
    require_editable();
    Value before = layer_->data();
    layer_->replace(std::move(next));
    forget();   // the check resolves the edited layer
    std::shared_ptr<const View> built;   // the model built to check the edit is the new view
    try {
        if (inherits(kind()) || fragment()) {
            resolve_target();
            const Asset *tg = target();
            if (tg && tg->kind() == "model") {
                ModelOverride o = build_override(*tg, *project_->model_schema_, *project_->assets_);
                built = view_of(o.data, o.split);
            }
        }
    } catch (...) {
        layer_->replace(before);
        forget();
        throw;
    }
    project_->edited(file(), std::move(before), Change::Type::Edited, built);
}

void Document::reset_property(const KeyPath &path)
{
    require_editable();
    if (path.size() >= 3 && multi_row(path[0])) {
        std::vector<Value> rs = rows(path[0]);
        std::size_t i = std::stoul(path[1]);
        if (i < rs.size() && erase_value_at(rs[i], KeyPath(path.begin() + 2, path.end())))
            set_rows(path[0], std::move(rs));
        return;
    }
    Value before = layer_->data();
    if (layer_->erase(path))
        project_->edited(file(), std::move(before));
}

const std::vector<Hardpoint> &Document::hardpoints() const
{
    if (!hardpoints_)
        hardpoints_ = make_hardpoints();
    return *hardpoints_;
}

std::vector<Hardpoint> Document::make_hardpoints() const
{
    std::vector<Hardpoint> out;
    std::string k = kind();
    if (!layer_ || (k != "model" && k != "model_fragment" && k != "rigid_model"))
        return out;
    auto read = [](Hardpoint &r, const Value &n) {
        if (const Value *p = n.get("parent"); p && p->is_string())
            r.parent = p->s;
        if (const Value *o = n.get("offset"))
            r.offset = vec3(o);
        if (const Value *o = n.get("rotation"))
            r.rotation = vec3(o);
    };
    if (const Value *nodes = layer_->get({"nodes"}); nodes && nodes->is_table())
        for (const auto &[name, n] : nodes->table) {
            Hardpoint r;
            r.name = name;
            read(r, n);
            out.push_back(std::move(r));
        }
    std::sort(out.begin(), out.end(), [](const Hardpoint &a, const Hardpoint &b) { return a.name < b.name; });
    return out;
}

std::optional<Hardpoint> Document::hardpoint(const std::string &name) const
{
    for (const Hardpoint &r : hardpoints())
        if (r.name == name)
            return r;
    return std::nullopt;
}

void Document::set_hardpoint(const std::string &name, const std::array<double, 3> &offset,
                          const std::array<double, 3> &rotation)
{
    require_editable();
    std::optional<Hardpoint> cur = hardpoint(name);
    if (!cur)
        throw AssetError(file() + " has no hardpoint " + name);
    Value next = layer_->data();
    auto write = [&](const char *field, const std::array<double, 3> &want, const std::array<double, 3> &have) {
        KeyPath path = {"nodes", name, field};
        const Value *old = value_at(next, path);
        if (want == have)
            return;   // unchanged: an absent value stays absent
        Value arr = old && old->is_array() && old->arr.size() == 3 ? *old : Value::array({Value::integer(0), Value::integer(0), Value::integer(0)});
        for (std::size_t k = 0; k < 3; k++)
            if (!old || want[k] != have[k] || !arr.arr[k].is_number())
                arr.arr[k] = Value::real(want[k]);
        set_value_at(next, path, arr);
    };
    write("offset", offset, cur->offset);
    write("rotation", rotation, cur->rotation);
    if (identical(next, layer_->data()))
        return;
    Value before = layer_->data();
    layer_->replace(next);
    project_->edited(file(), std::move(before));
}

void Document::select_node(const std::string &name)
{
    if (selected_ == name)
        return;
    selected_ = name;
    selected_foreign_ = !name.empty() && !hardpoint(name);
    project_->notify({Change::Type::Selection, file(), {file()}});
}

double Document::hardpoint_scale() const
{
    const Asset *t = target();
    if (!t || t->kind() != "rigid_model")
        return 1.0;
    try {
        return rigid_scale(*t);
    } catch (const std::exception &) {
        return 1.0;
    }
}

bool Document::preview_hardpoint(const std::string &name, const std::array<double, 3> &offset,
                              const std::array<double, 3> &rotation)
{
    std::optional<Hardpoint> hp = hardpoint(name);
    int i = view_ ? view_->node_of(name) : -1;
    if (!hp || i < 0)
        return false;
    auto v = std::make_shared<View>(*view_);   // shares the mesh
    std::vector<PreviewNode> &nodes = v->nodes;
    int parent = nodes[std::size_t(i)].parent;
    if (parent < 0 || std::size_t(parent) >= nodes.size())
        return false;
    const double scale = hardpoint_scale();
    rigs::Hardpoint r{name, hp->parent, {offset[0] * scale, offset[1] * scale, offset[2] * scale}, rotation};
    std::array<double, 16> old = nodes[std::size_t(i)].rest;
    nodes[std::size_t(i)].rest = rigs::hardpoint_rest(nodes[std::size_t(parent)].rest, r);
    // hardpoints below it keep their offset from it and their model-axes rotation: they shift
    std::array<double, 3> delta;
    for (std::size_t k = 0; k < 3; k++)
        delta[k] = nodes[std::size_t(i)].rest[12 + k] - old[12 + k];
    std::vector<bool> moved(nodes.size(), false);
    moved[std::size_t(i)] = true;
    for (std::size_t n = std::size_t(i) + 1; n < nodes.size(); n++) {
        int p = nodes[n].parent;
        if (p >= 0 && std::size_t(p) < nodes.size() && moved[std::size_t(p)]) {
            moved[n] = true;
            for (std::size_t k = 0; k < 3; k++)
                nodes[n].rest[12 + k] += delta[k];
        }
    }
    view_ = v;
    previewed_ = Hardpoint{name, hp->parent, offset, rotation};
    project_->notify({Change::Type::Preview, file(), {file()}});
    return true;
}

std::shared_ptr<const View> Document::view()
{
    if (!view_)
        view_ = build_view();
    return view_;
}

int View::node_of(const std::string &hardpoint) const
{
    for (std::size_t i = 0; i < hardpoint_names.size(); i++)
        if (hardpoint_names[i] == hardpoint)
            return hardpoints[i];
    return -1;
}

int View::node_named(const std::string &name) const
{
    if (name.empty())
        return -1;
    if (int i = node_of(name); i >= 0)
        return i;
    for (int i = int(node_names.size()) - 1; i >= 0; i--)
        if (node_names[std::size_t(i)] == name)
            return i;
    return -1;
}

std::shared_ptr<View> Document::build_view() const
{
    if (stock_ && stock_->kind == "animation")
        return build_animation_view();
    auto v = std::make_shared<View>();
    v->mesh = std::make_shared<assets::Preview>();
    const Asset *t = target();
    if (!t)
        return v->error = file() + " is included by no asset: nothing to preview it on", v;
    v->label = view_label(*t);
    const ProjectPaths &paths = project_->paths_;
    const Assets &as = *project_->assets_;
    std::optional<Model> model;
    try {
        if (t->kind() == "model") {
            if (!paths.game_data)
                return v->error = "a stock model override needs the game data directory", v;
            if (stock_) {
                const ModelSchema::Stock &st = project_->model_schema_->stock_model(stock_->name, *t);
                return view_of(st.data, st.split);
            }
            ModelOverride built = build_override(*t, *project_->model_schema_, as);
            return view_of(built.data, built.split);
        } else if (t->kind() == "rigid_model") {
            if (!paths.glb_dir)
                return v->error = "a rigid model needs its exported .glb (the glb directory)", v;
            model = build_rigid(as.model(*t, *paths.glb_dir, paths.game_data));
        } else {
            return v->error = "no 3D view for a " + t->kind(), v;
        }
    } catch (const std::exception &e) {
        return v->error = e.what(), v;
    }
    return view_of(*model);
}

std::shared_ptr<View> Document::view_of(const Bytes &data, const std::array<std::optional<Bytes>, 3> &split_files) const
{
    std::vector<Model> split;   // a split model's GEOM-only Q2..Q0 files
    for (int q = 2; q >= 0; q--)
        if (const auto &f = split_files[std::size_t(q)])
            split.push_back(Model::read(*f));
    return view_of(Model::read(data), split);
}

std::shared_ptr<View> Document::view_of(const Model &model, const std::vector<Model> &split) const
{
    auto v = std::make_shared<View>();
    const Asset *t = target();
    v->label = t ? view_label(*t) : std::string();
    auto mesh = std::make_shared<Preview>(preview(model, 1, split));
    v->nodes = mesh->nodes;
    v->mesh = mesh;
    // node names: our hardpoints from every layer it resolves from (an includer shows a fragment's)
    const Assets &as = *project_->assets_;
    std::map<std::uint32_t, std::string> ours;
    for (const std::string &f : depends_on())
        if (const Asset *a = as.by_file(f))
            if (const Value *nodes = a->get("nodes"); nodes && nodes->is_table())
                for (const auto &[name, n] : nodes->table)
                    ours[hash_of(name)] = name;
    for (const PreviewNode &n : v->nodes) {
        auto it = ours.find(n.hash);
        const std::string *known = project_->names_.find(n.hash);
        v->node_names.push_back(it != ours.end() ? it->second : known ? *known : hex8(n.hash));
    }
    for (const Hardpoint &r : hardpoints()) {
        std::uint32_t h = hash_of(r.name);
        for (int i = int(v->nodes.size()) - 1; i >= 0; i--)
            if (v->nodes[std::size_t(i)].hash == h) {
                v->hardpoints.push_back(i);
                v->hardpoint_names.push_back(r.name);
                break;
            }
    }
    attach(*v);
    return v;
}

void Document::invalidate()
{
    forget();
    view_.reset();
    previewed_.reset();
}

void Document::save()
{
    if (!layer_ || !layer_->dirty())
        return;
    layer_->save();
    project_->layer_changed(file(), Change::Type::Saved);
}

void Document::revert()
{
    require_editable();
    Value before = layer_->data();
    layer_->revert();
    if (identical(before, layer_->data()))
        project_->layer_changed(file(), Change::Type::Reverted);
    else
        project_->edited(file(), std::move(before), Change::Type::Reverted);
}

bool Document::can_undo() const
{
    return project_->can_undo(file());
}

bool Document::can_redo() const
{
    return project_->can_redo(file());
}

void Document::undo()
{
    require_editable();
    project_->undo(file());
}

void Document::redo()
{
    require_editable();
    project_->redo(file());
}

std::optional<fs::path> game_dir_from_launch_conf(const fs::path &conf)
{
    std::ifstream f(conf);
    std::string line;
    while (std::getline(f, line)) {
        std::size_t s = line.find_first_not_of(" \t");
        if (s == std::string::npos || line.compare(s, 9, "GAME_DIR=") != 0)
            continue;
        std::string v = line.substr(s + 9);
        while (!v.empty() && (v.back() == '\r' || v.back() == ' '))
            v.pop_back();
        if (v.size() >= 2 && (v.front() == '"' || v.front() == '\'') && v.back() == v.front())
            v = v.substr(1, v.size() - 2);
        if (!v.empty())
            return fs::path(v);
    }
    return std::nullopt;
}

}  // namespace mc2vr::editor
