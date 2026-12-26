#include "editor/model/project.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <functional>

#include "assets/model.hpp"
#include "assets/models.hpp"
#include "assets/package.hpp"
#include "assets/rigid.hpp"
#include "assets/rigs.hpp"
#include "assets/templates.hpp"
#include "assets/toml_writer.hpp"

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

namespace {

const std::vector<std::string> META = {"kind", "inherits", "id", "include", "remove", "wad"};

bool inheriting(const std::string &kind)
{
    return kind == "model" || kind == "template";
}

std::optional<double> num(const Value *v)
{
    if (v && v->is_number())
        return v->number();
    return std::nullopt;
}

// "pmc_hum_chris (preview of rigs/player_gear.toml)"
std::string view_label(const Asset &target, const Layer &layer)
{
    return &target == &layer.asset() ? target.name : target.name + " (preview of " + layer.file() + ")";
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
    if (paths_.game_data)
        names_ = exe_names(paths_.game_data->parent_path() / "Mercenaries2.exe");
    model_schema_ = std::make_unique<ModelSchema>(paths_.game_data, names_);
}

Project::~Project() = default;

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
            world_ = std::make_unique<World>(stock_world(*paths_.game_data));
            template_schema_ = std::make_unique<TemplateSchema>(*world_, names_);
        }
        return template_schema_.get();
    }
    return nullptr;
}

Document &Project::open(const std::string &file)
{
    if (Document *d = find(file)) {
        focus(file);
        return *d;
    }
    if (!assets_->by_file(file))
        throw AssetError(file + ": not an asset file of " + paths_.assets.string());
    docs_.push_back(std::make_unique<Document>(*this, layer_for(file)));
    current_ = docs_.back().get();
    notify({Change::Type::Opened, file, {file}});
    return *current_;
}

Document *Project::find(const std::string &file)
{
    for (auto &d : docs_)
        if (d->file() == file)
            return d.get();
    return nullptr;
}

std::vector<Document *> Project::documents() const
{
    std::vector<Document *> out;
    for (const auto &d : docs_)
        out.push_back(d.get());
    return out;
}

void Project::focus(const std::string &file)
{
    Document *d = find(file);
    if (!d)
        throw AssetError(file + " is not open");
    if (d == current_)
        return;
    current_ = d;
    notify({Change::Type::Focused, file, {}});
}

void Project::close(const std::string &file, bool discard)
{
    auto it = std::find_if(docs_.begin(), docs_.end(), [&](const auto &d) { return d->file() == file; });
    if (it == docs_.end())
        return;
    if ((*it)->dirty()) {
        if (!discard)
            throw AssetError(file + " has unsaved changes");
        (*it)->revert();
        it = std::find_if(docs_.begin(), docs_.end(), [&](const auto &d) { return d->file() == file; });
    }
    std::size_t idx = std::size_t(it - docs_.begin());
    bool was_current = it->get() == current_;
    docs_.erase(it);
    if (was_current)
        current_ = docs_.empty() ? nullptr : docs_[std::min(idx, docs_.size() - 1)].get();
    notify({Change::Type::Closed, file, {}});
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

int Project::subscribe(Observer o)
{
    observers_[next_observer_] = std::move(o);
    return next_observer_++;
}

void Project::unsubscribe(int id)
{
    observers_.erase(id);
}

void Project::layer_changed(const std::string &file, Change::Type type, std::shared_ptr<const View> built)
{
    Change c{type, file, {}};
    for (auto &d : docs_) {
        bool hit = d->file() == file;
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
            if (!hit && d->depends_on().count(file))
                hit = true;
            if (hit) {
                d->invalidate();
                if (built && d->file() == file)
                    d->view_ = built;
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

Document::Document(Project &project, Layer &layer) : project_(&project), layer_(&layer)
{
    hosts_ = included_by();
    host_ = hosts_.empty() ? std::string() : hosts_.front();
    std::vector<Record> rs = records();
    if (!rs.empty())
        selected_ = rs.front().name;
}

const std::string &Document::file() const
{
    return layer_->file();
}

std::string Document::kind() const
{
    return layer_->asset().kind();
}

bool Document::fragment() const
{
    return !fragment_target(kind()).empty();
}

bool Document::dirty() const
{
    return layer_->dirty();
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
        return &layer_->asset();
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

Table Document::resolve_target() const
{
    const Asset *t = target();
    if (!t)
        throw AssetError(file() + " is included by no asset: nothing to resolve it on");
    if (!project_->paths_.game_data)
        throw AssetError("resolving needs the stock assets: set the game data directory");
    return resolve(*t, *project_->schema_for(t->kind()), *project_->assets_);
}

std::vector<PropertyRow> Document::properties() const
{
    std::vector<PropertyRow> out;
    error_.clear();
    const std::string &file = this->file();
    // the file's own top-level meta keys
    for (const std::string &m : META)
        if (const Value *v = layer_->get({m})) {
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
    if (!inheriting(k) && !fragment()) {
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
                r.origin = Origin::ThisLayer;
                r.source = file;
                r.table = v.is_table();
                r.overridden = true;
                if (!r.table) {
                    r.value = toml_inline(v);
                    r.editable = true;
                }
                out.push_back(r);
                if (v.is_table())
                    walk(v, r.path, depth + 1);
            }
        };
        walk(layer_->data(), {}, 0);
        return out;
    }
    Table t;
    try {
        t = resolve_target();
    } catch (const std::exception &e) {
        error_ = e.what();
        return out;
    }
    const Assets &as = *project_->assets_;
    auto origin = [&](const SourceRef &s) {
        if (!s || s->stock)
            return Origin::Stock;
        if (s->label == file)
            return Origin::ThisLayer;
        const Asset *a = as.by_file(s->label);
        return a && !fragment_target(a->kind()).empty() ? Origin::Fragment : Origin::Parent;
    };
    std::function<bool(const Table &)> touched = [&](const Table &tb) {
        if (!tb.source_stock())
            return true;
        for (const Entry &e : tb.items)
            if (e.is_table() ? touched(*e.table) : (e.source && !e.source->stock))
                return true;
        return false;
    };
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
                r.overridden = touched(*e.table);
                out.push_back(r);
                flatten(*e.table, r.path, depth + 1, in_rows || e.table->rows);
            } else {
                r.value = toml_inline(e.value);
                r.origin = origin(e.source);
                r.source = e.source ? e.source->label : std::string();
                // a row's field: rows are set as a whole array (OPEN: row editing in the panel)
                r.editable = !in_rows;
                out.push_back(r);
            }
        }
    };
    flatten(t, {}, 0, false);
    return out;
}

void Document::set_property(const KeyPath &path, const std::string &toml_text)
{
    Value parsed = parse_toml("v = " + toml_text, "value");
    Value v = *parsed.get("v");
    Value before = layer_->data();
    bool was_dirty = layer_->dirty();
    layer_->set(path, v);
    std::shared_ptr<const View> built;   // the model built to check the edit is the new view
    try {
        if (inheriting(kind()) || fragment()) {
            Table t = resolve_target();
            const Asset *tg = target();
            if (tg && tg->kind() == "model")
                built = view_of(Model::read(build_override(*tg, *project_->model_schema_, *project_->assets_).second));
        }
    } catch (...) {
        layer_->replace(before, was_dirty);
        throw;
    }
    project_->layer_changed(file(), Change::Type::Edited, built);
}

void Document::reset_property(const KeyPath &path)
{
    if (layer_->erase(path))
        project_->layer_changed(file(), Change::Type::Edited);
}

std::vector<Record> Document::records() const
{
    std::vector<Record> out;
    std::string k = kind();
    if (k != "model" && k != "model_fragment")
        return out;
    const Value *nodes = layer_->get({"nodes"});
    if (!nodes || !nodes->is_table())
        return out;
    for (const auto &[name, n] : sorted(*nodes).table) {
        Record r;
        r.name = name;
        if (const Value *p = n.get("parent"); p && p->is_string())
            r.parent = p->s;
        r.offset = vec3(n.get("offset"));
        r.rotation = vec3(n.get("rotation"));
        out.push_back(r);
    }
    return out;
}

std::optional<Record> Document::record(const std::string &name) const
{
    for (const Record &r : records())
        if (r.name == name)
            return r;
    return std::nullopt;
}

void Document::set_record(const std::string &name, const std::array<double, 3> &offset,
                          const std::array<double, 3> &rotation)
{
    std::optional<Record> cur = record(name);
    if (!cur)
        throw AssetError(file() + " has no record " + name);
    Value next = layer_->data();
    auto write = [&](const char *field, const std::array<double, 3> &want, const std::array<double, 3> &have) {
        KeyPath path = {"nodes", name, field};
        const Value *old = value_at(next, path);
        if (want == have && old)
            return;
        if (want == have && std::all_of(want.begin(), want.end(), [](double x) { return x == 0.0; }))
            return;   // an absent rotation stays absent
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
    layer_->replace(next);
    project_->layer_changed(file(), Change::Type::Edited);
}

void Document::select_record(const std::string &name)
{
    if (selected_ == name)
        return;
    selected_ = name;
    project_->notify({Change::Type::Selection, file(), {file()}});
}

bool Document::preview_record(const std::string &name, const std::array<double, 3> &offset,
                              const std::array<double, 3> &rotation)
{
    std::optional<Record> rec = record(name);
    int i = view_ ? view_->node_of(name) : -1;
    if (!rec || i < 0)
        return false;
    auto v = std::make_shared<View>(*view_);   // shares the mesh
    std::vector<PreviewNode> &nodes = v->nodes;
    int parent = nodes[std::size_t(i)].parent;
    if (parent < 0 || std::size_t(parent) >= nodes.size())
        return false;
    rigs::Record r{name, rec->parent, offset, rotation};
    std::array<double, 16> old = nodes[std::size_t(i)].rest;
    nodes[std::size_t(i)].rest = rigs::record_rest(nodes[std::size_t(parent)].rest, r);
    // records below it keep their offset from it and their model-axes rotation: they shift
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
    project_->notify({Change::Type::Preview, file(), {file()}});
    return true;
}

std::shared_ptr<const View> Document::view()
{
    if (!view_)
        view_ = build_view();
    return view_;
}

int View::node_of(const std::string &record) const
{
    for (std::size_t i = 0; i < record_names.size(); i++)
        if (record_names[i] == record)
            return records[i];
    return -1;
}

std::shared_ptr<View> Document::build_view() const
{
    auto v = std::make_shared<View>();
    v->mesh = std::make_shared<assets::Preview>();
    const Asset *t = target();
    if (!t)
        return v->error = file() + " is included by no asset: nothing to preview it on", v;
    v->label = view_label(*t, *layer_);
    const ProjectPaths &paths = project_->paths_;
    const Assets &as = *project_->assets_;
    std::optional<Model> model;
    try {
        if (t->kind() == "model") {
            if (!paths.game_data)
                return v->error = "a stock model override needs the game data directory", v;
            model = Model::read(build_override(*t, *project_->model_schema_, as).second);
        } else if (t->kind() == "rigid_model") {
            if (!paths.glb_dir)
                return v->error = "a rigid model needs its exported .glb (the glb directory)", v;
            auto vs = variants(*t);
            std::string want = vs.front().first;
            for (const auto &[n, scale] : vs)
                if (scale == 1.0)
                    want = n;
            for (const RigidModelSpec &s : as.models(*paths.glb_dir, paths.game_data))
                if (s.name == want)
                    model = build_model(s.name, s.mesh, s.material);
            if (!model)
                return v->error = "rigid model " + want + " not built", v;
        } else {
            return v->error = "no 3D view for a " + t->kind(), v;
        }
    } catch (const std::exception &e) {
        return v->error = e.what(), v;
    }
    return view_of(*model);
}

std::shared_ptr<View> Document::view_of(const Model &model) const
{
    auto v = std::make_shared<View>();
    const Asset *t = target();
    v->label = t ? view_label(*t, *layer_) : std::string();
    auto mesh = std::make_shared<Preview>(preview(model));
    v->nodes = mesh->nodes;
    v->mesh = mesh;
    // node names: our records from every layer it resolves from (an includer shows a fragment's)
    const Assets &as = *project_->assets_;
    std::map<std::uint32_t, std::string> ours;
    for (const std::string &f : depends_on())
        if (const Asset *a = as.by_file(f))
            if (const Value *nodes = a->get("nodes"); nodes && nodes->is_table())
                for (const auto &[name, n] : nodes->table)
                    ours[hash_of(name)] = name;
    const auto &names = project_->names_;
    for (const PreviewNode &n : v->nodes) {
        auto it = ours.find(n.hash);
        auto jt = names.find(n.hash);
        v->node_names.push_back(it != ours.end() ? it->second : jt != names.end() ? jt->second : hex8(n.hash));
    }
    for (const Record &r : records()) {
        std::uint32_t h = hash_of(r.name);
        for (int i = int(v->nodes.size()) - 1; i >= 0; i--)
            if (v->nodes[std::size_t(i)].hash == h) {
                v->records.push_back(i);
                v->record_names.push_back(r.name);
                break;
            }
    }
    return v;
}

void Document::invalidate()
{
    view_.reset();
}

void Document::save()
{
    if (!layer_->dirty())
        return;
    layer_->save();
    project_->layer_changed(file(), Change::Type::Saved);
}

void Document::revert()
{
    layer_->revert();
    if (!record(selected_))
        selected_ = records().empty() ? std::string() : records().front().name;
    project_->layer_changed(file(), Change::Type::Reverted);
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
