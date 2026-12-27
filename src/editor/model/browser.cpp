#include "editor/model/browser.hpp"

#include <algorithm>
#include <cstring>
#include <cctype>
#include <filesystem>
#include <functional>
#include <map>
#include <set>

#include "assets/assets.hpp"
#include "assets/models.hpp"
#include "assets/templates.hpp"
#include "editor/model/project.hpp"

namespace mc2vr::editor {

namespace {

std::string lower(std::string s)
{
    for (char &c : s)
        c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool under(const std::string &folder, const std::string &root)
{
    return root.empty() || folder == root || folder.rfind(root + "/", 0) == 0;
}

}  // namespace

std::string AssetDirSource::label() const
{
    return "assets";
}

std::vector<std::string> AssetDirSource::folders() const
{
    std::vector<std::string> out;
    const fs::path &dir = project_->paths().assets;
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(dir, ec); !ec && it != fs::recursive_directory_iterator();
         it.increment(ec)) {
        std::string name = it->path().filename().string();
        if (!name.empty() && name[0] == '.') {
            if (it->is_directory())
                it.disable_recursion_pending();
            continue;
        }
        if (it->is_directory())
            out.push_back(fs::relative(it->path(), dir).generic_string());
    }
    return out;
}

fs::path AssetDirSource::disk_path(const std::string &relative) const
{
    return relative.empty() ? project_->paths().assets : project_->paths().assets / fs::path(relative);
}

std::vector<BrowserEntry> AssetDirSource::entries() const
{
    std::vector<BrowserEntry> out;
    const assets::Assets &as = project_->assets();
    for (const auto *list : {&as.assets(), &as.fragments()})
        for (const assets::Asset &a : *list) {
            if (std::any_of(out.begin(), out.end(), [&](const BrowserEntry &e) { return e.id == a.file; }))
                continue;
            BrowserEntry e;
            e.id = a.file;
            std::size_t slash = a.file.rfind('/');
            e.folder = slash == std::string::npos ? std::string() : a.file.substr(0, slash);
            e.kind = a.kind();
            e.fragment = !assets::fragment_target(e.kind).empty();
            e.name = e.fragment ? fs::path(a.file).stem().string() : a.name;   // an asset: its engine name
            e.category = project_->template_category_of(a);
            out.push_back(std::move(e));
        }
    return out;
}

namespace {

// models/<first token>[/<type token>], lower case: "caracas_bld_historical04" -> models/caracas/bld
std::string model_folder(const std::string &name)
{
    static const std::set<std::string> TYPES = {"bld", "env", "veh", "hum", "att", "debris"};
    std::vector<std::string> tok;
    std::string l = lower(name);
    for (std::size_t s = 0;;) {
        std::size_t e = l.find('_', s);
        tok.push_back(l.substr(s, e == std::string::npos ? std::string::npos : e - s));
        if (e == std::string::npos)
            break;
        s = e + 1;
    }
    std::string f = "models/" + (tok[0].empty() ? std::string("_") : tok[0]);
    if (tok.size() > 2 && TYPES.count(tok[1]))
        f += "/" + tok[1];
    return f;
}

// An animation's folder from the block holding it ("blocks\\VZ\\vehicleclassanimgroup_truckmid_P000_Q3.block"):
// animations/characters/<name>, vehicles/<name>, vehicle_classes/<name> (the engine's anim groups),
// hijack/<vehicle>, contracts/<contract>, resident (resident, resident2), cells/<cell>, else the
// block's name
std::string animation_folder(const std::string &block)
{
    std::string b = lower(block.substr(block.find_last_of("\\/") + 1));
    if (std::size_t q = b.rfind("_p"); q != std::string::npos && b.find("_q", q) != std::string::npos)
        b.resize(q);
    static const std::pair<const char *, const char *> GROUPS[] = {
        {"characternameanimgroup_", "characters/"}, {"vehiclenameanimgroup_", "vehicles/"},
        {"vehicleclassanimgroup_", "vehicle_classes/"}, {"hijack_", "hijack/"}};
    for (const auto &[prefix, folder] : GROUPS)
        if (b.rfind(prefix, 0) == 0 && b.size() > std::strlen(prefix))
            return "animations/" + std::string(folder) + b.substr(std::strlen(prefix));
    if (b.size() > 9 && b.compare(b.size() - 9, 9, "_contract") == 0)
        return "animations/contracts/" + b.substr(0, b.size() - 9);
    if (b.rfind("resident", 0) == 0)
        return "animations/resident";
    if (b.size() > 1 && b[0] == 'c' && std::all_of(b.begin() + 1, b.end(), [](char c) { return c >= '0' && c <= '9'; }))
        return "animations/cells/" + b;
    return "animations/" + (b.empty() ? std::string("unknown") : b);
}

}  // namespace

std::string template_category(const assets::World &w, std::uint32_t tid)
{
    static const std::vector<std::pair<const char *, std::vector<const char *>>> RULES = {
        {"characters", {"ControllerPlayer", "HumanAnimationSet", "HumanAnimationSystem", "_HumanPhysics", "HumanInventory"}},
        {"vehicles", {"ControllerCar", "ControllerTank", "ControllerHelicopter", "ControllerBoat", "ControllerLW",
                      "_CarPhysicsV2", "_TankPhysics", "_HelicopterPhysics", "_BoatPhysics", "_JetPhysics"}},
        {"weapons", {"ControllerWeapon", "WeaponTrigger", "WeaponBarrel", "WeaponProjectileBase", "WeaponThrown", "Explosive"}},
        {"turrets", {"ControllerTurret", "Turret"}},
        {"seats", {"SeatParameters", "EntranceParameters"}},
        {"pickups", {"Pickup"}},
        {"buildings", {"_BuildingPhysics", "BuildingCollapseAnim", "DangerousBuilding"}},
        {"effects", {"RedEffectComponent", "EffectModel", "ParticleEmitter", "SoundEffect", "LightObject"}},
        {"ai", {"Ai", "AiBehavior", "AiHintNode", "Squad", "PopulationList", "PopulationSimpleSpawner", "PopulationFlow"}},
        {"props", {"ModelName"}},
    };
    for (const auto &[folder, comps] : RULES)
        for (const char *c : comps)
            if (w.bits.count(c) && w.has_flag(tid, c))
                return folder;
    return "other";
}

std::string Project::template_category_of(const assets::Asset &a) const
{
    if (a.kind() != "template")
        return {};
    try {
        const assets::World *w = world();
        if (!w)
            return {};
        // ours overriding a stock template, else derived from one (its parent's, up the chain)
        const assets::Asset *t = &a;
        for (int guard = 0; t && guard < 32; guard++) {
            if (auto it = w->names.find(t->name); it != w->names.end())
                return template_category(*w, it->second.front());
            const assets::Value *inh = t->get("inherits");
            if (!inh || !inh->is_string())
                break;
            if (auto it = w->names.find(inh->s); it != w->names.end())
                return template_category(*w, it->second.front());
            t = assets_->find(inh->s, "template");
        }
    } catch (const std::exception &) {
        // no template database
    }
    return {};
}

bool BrowserFilter::matches(const BrowserEntry &e) const
{
    return (kinds.empty() || std::find(kinds.begin(), kinds.end(), e.kind) != kinds.end()) &&
           (category.empty() || e.category == category);
}

const std::vector<BrowserEntry> &Project::stock_entries() const
{
    if (stock_entries_)
        return *stock_entries_;
    auto out = std::make_shared<std::vector<BrowserEntry>>();
    stock_entries_ = out;
    if (!paths_.game_data)
        return *out;
    for (std::uint32_t h : stock_models_) {
        const std::string *name = names_.find(h);
        BrowserEntry e;
        e.kind = "model";
        e.name = name ? *name : assets::hex8(h);
        e.folder = name ? model_folder(*name) : "models/unnamed";
        e.id = StockRef{"model", e.name}.id();
        out->push_back(std::move(e));
    }
    for (const auto &[h, block] : stock_animations_) {
        const std::string *name = names_.find(h);
        BrowserEntry e;
        e.kind = "animation";
        e.name = name ? *name : assets::hex8(h);
        e.folder = animation_folder(block);
        e.id = StockRef{"animation", e.name}.id();
        out->push_back(std::move(e));
    }
    try {
        if (const assets::World *w = world())
            for (const auto &[name, ids] : w->names) {
                BrowserEntry e;
                e.kind = "template";
                e.name = name;
                e.category = template_category(*w, ids.front());
                e.folder = "templates/" + e.category;
                e.id = StockRef{"template", name}.id();
                out->push_back(std::move(e));
            }
    } catch (const std::exception &) {
        // no template database
    }
    return *out;
}

std::vector<BrowserEntry> StockSource::entries() const
{
    std::vector<BrowserEntry> out = project_->stock_entries();
    for (BrowserEntry &e : out)
        e.override_file = project_->override_of({e.kind, e.name});
    return out;
}

std::size_t Browser::add_root(std::unique_ptr<BrowserSource> source)
{
    roots_.push_back({std::move(source), {}, {}});
    scan(roots_.back());
    return roots_.size() - 1;
}

bool Browser::refresh()
{
    // what a listing shows: the entries and the folders
    auto shape = [](const Root &r) {
        std::vector<std::string> out;
        for (const BrowserEntry &e : r.entries)
            out.push_back(e.id + '\n' + e.kind + '\n' + e.override_file);
        std::function<void(const FolderNode &)> walk = [&](const FolderNode &n) {
            out.push_back(n.path + '/');
            for (const FolderNode &c : n.children)
                walk(c);
        };
        walk(r.tree);
        return out;
    };
    bool changed = false;
    for (Root &r : roots_) {
        std::vector<std::string> before = shape(r);
        scan(r);
        changed = changed || shape(r) != before;
    }
    return changed;
}

void Browser::scan(Root &r)
{
    r.entries = r.source->entries();
    if (!filter_.empty())
        r.entries.erase(std::remove_if(r.entries.begin(), r.entries.end(),
                                       [&](const BrowserEntry &e) { return !filter_.matches(e); }),
                        r.entries.end());
    std::sort(r.entries.begin(), r.entries.end(), [](const BrowserEntry &a, const BrowserEntry &b) {
        std::string la = lower(a.name), lb = lower(b.name);
        return la != lb ? la < lb : a.id < b.id;
    });
    // a filtered browser: only the folders holding a match (and their ancestors)
    std::vector<std::string> folders = filter_.empty() ? r.source->folders() : std::vector<std::string>();
    for (const BrowserEntry &e : r.entries)
        if (!e.folder.empty())
            folders.push_back(e.folder);
    std::sort(folders.begin(), folders.end());
    folders.erase(std::unique(folders.begin(), folders.end()), folders.end());
    r.tree = FolderNode{r.source->label(), "", {}, 0, 0};
    for (const std::string &f : folders) {
        // walk / create the path's nodes
        FolderNode *node = &r.tree;
        std::size_t start = 0;
        while (start <= f.size()) {
            std::size_t end = f.find('/', start);
            if (end == std::string::npos)
                end = f.size();
            std::string part = f.substr(start, end - start);
            auto it = std::find_if(node->children.begin(), node->children.end(),
                                   [&](const FolderNode &c) { return c.name == part; });
            if (it == node->children.end()) {
                node->children.push_back({part, f.substr(0, end), {}, 0, 0});
                it = node->children.end() - 1;
            }
            node = &*it;
            start = end + 1;
        }
    }
    std::function<void(FolderNode &)> finish = [&](FolderNode &n) {
        std::sort(n.children.begin(), n.children.end(),
                  [](const FolderNode &a, const FolderNode &b) { return lower(a.name) < lower(b.name); });
        n.assets = std::size_t(std::count_if(r.entries.begin(), r.entries.end(),
                                             [&](const BrowserEntry &e) { return e.folder == n.path; }));
        n.total = std::size_t(std::count_if(r.entries.begin(), r.entries.end(),
                                            [&](const BrowserEntry &e) { return under(e.folder, n.path); }));
        for (FolderNode &c : n.children)
            finish(c);
    };
    finish(r.tree);
}

const FolderNode *Browser::folder(std::size_t root, const std::string &path) const
{
    if (root >= roots_.size())
        return nullptr;
    std::function<const FolderNode *(const FolderNode &)> find = [&](const FolderNode &n) -> const FolderNode * {
        if (n.path == path)
            return &n;
        for (const FolderNode &c : n.children)
            if (under(path, c.path))
                return find(c);
        return nullptr;
    };
    return find(roots_[root].tree);
}

bool Browser::matches(const std::string &name, const std::string &filter)
{
    return filter.empty() || lower(name).find(lower(filter)) != std::string::npos;
}

std::vector<BrowserEntry> Browser::list(std::size_t root, const std::string &folder, const std::string &filter,
                                        Scope scope) const
{
    std::vector<BrowserEntry> out;
    if (root >= roots_.size())
        return out;
    for (const BrowserEntry &e : roots_[root].entries)
        if ((scope == Scope::Root || e.folder == folder) && matches(e.name, filter))
            out.push_back(e);
    return out;
}

std::vector<const FolderNode *> Browser::folders(std::size_t root, const std::string &folder, const std::string &filter,
                                                Scope scope) const
{
    std::vector<const FolderNode *> out;
    const FolderNode *start = scope == Scope::Root ? (root < roots_.size() ? &roots_[root].tree : nullptr)
                                                   : this->folder(root, folder);
    if (!start)
        return out;
    std::function<void(const FolderNode &)> walk = [&](const FolderNode &n) {
        for (const FolderNode &c : n.children) {
            if (matches(c.name, filter))
                out.push_back(&c);
            if (scope == Scope::Root)
                walk(c);
        }
    };
    walk(*start);
    return out;
}

const BrowserEntry *Browser::find(std::size_t root, const std::string &id) const
{
    if (root >= roots_.size())
        return nullptr;
    for (const BrowserEntry &e : roots_[root].entries)
        if (e.id == id)
            return &e;
    return nullptr;
}

}  // namespace mc2vr::editor
