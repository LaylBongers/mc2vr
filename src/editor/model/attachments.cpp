// What the game would attach to a model's hardpoints, and the game data the viewport draws them
// with (textures, the items' models): docs/editor.md "Attachments", "Textures".
#include <algorithm>
#include <cmath>

#include "assets/model.hpp"
#include "assets/templates.hpp"
#include "assets/texture.hpp"
#include "assets/wad.hpp"
#include "editor/model/project.hpp"

namespace mc2vr::editor {

using namespace assets;

namespace {

// A type-6 (u32) field of a row by name hash; 0 if the component has no such field.
std::uint32_t u32_field(const Comp &c, const Bytes &row, std::uint32_t field)
{
    const Comp::Field *f = c.field(field);
    if (!f || f->width() || std::size_t(f->byte()) + 4 > row.size())
        return 0;
    return rd_u32(&row[f->byte()]);
}

// The inverse of an affine row-vector 4x4 (translation in row 3).
std::array<double, 16> inverse_affine(const std::array<double, 16> &m)
{
    double a = m[0], b = m[1], c = m[2], d = m[4], e = m[5], f = m[6], g = m[8], h = m[9], k = m[10];
    double A = e * k - f * h, B = -(d * k - f * g), C = d * h - e * g;
    double det = a * A + b * B + c * C;
    std::array<double, 16> r{};
    if (std::abs(det) < 1e-12) {
        r[0] = r[5] = r[10] = r[15] = 1;
        return r;
    }
    double inv = 1 / det;
    r[0] = A * inv, r[1] = -(b * k - c * h) * inv, r[2] = (b * f - c * e) * inv;
    r[4] = B * inv, r[5] = (a * k - c * g) * inv, r[6] = -(a * f - c * d) * inv;
    r[8] = C * inv, r[9] = -(a * h - b * g) * inv, r[10] = (a * e - b * d) * inv;
    for (int col = 0; col < 3; col++)
        r[std::size_t(12 + col)] = -(m[12] * r[std::size_t(col)] + m[13] * r[std::size_t(4 + col)] + m[14] * r[std::size_t(8 + col)]);
    r[15] = 1;
    return r;
}

}  // namespace

// ---- the resolved world ------------------------------------------------------------------------


const World *Project::resolved_world() const
{
    if (resolved_world_built_)
        return resolved_world_.get();
    resolved_world_built_ = true;
    resolved_world_.reset();
    world_index_.reset();
    resolved_world_error_.clear();
    if (!paths_.game_data) {
        resolved_world_error_ = "the templates need the game data directory";
        return nullptr;
    }
    try {
        resolved_world_ = std::make_unique<World>(build_world(stock_world(*paths_.game_data), assets_->templates(), *assets_));
    } catch (const std::exception &e) {
        resolved_world_error_ = e.what();
        return nullptr;
    }
    const World &w = *resolved_world_;
    auto idx = std::make_unique<WorldIndex>();
    for (const auto &[name, ids] : w.names)
        for (std::uint32_t id : ids)
            idx->names.emplace(id, name);
    if (const Comp *mn = w.comp("ModelName"))
        for (const Comp::Group &g : mn->groups)
            if (std::uint32_t m = u32_field(*mn, g.row, name_hash("Model")))
                for (std::uint32_t id : g.ids)
                    idx->model_of[id] = m;
    auto model_of = [&](std::uint32_t id) {
        auto it = idx->model_of.find(id);
        return it == idx->model_of.end() ? 0u : it->second;
    };
    auto name_of = [&](std::uint32_t id) {
        auto it = idx->names.find(id);
        return it == idx->names.end() ? std::string() : it->second;
    };
    const std::uint32_t CHILD = 0x54704554;   // a link component's child template (unnamed field)
    // the holsters: on the item's own template
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> dock_local;   // (item, remote) -> local
    if (const Comp *c = w.comp("EquipmentDock"))
        for (std::size_t row = 0; row < c->groups.size(); row++) {
            const Comp::Group &g = c->groups[row];
            std::uint32_t remote = u32_field(*c, g.row, name_hash("RemoteHardpoint"));
            std::uint32_t local = u32_field(*c, g.row, name_hash("LocalHardpoint"));
            if (!remote)
                continue;
            for (std::uint32_t id : g.ids) {
                Attachment a;
                a.component = c->name;
                a.owner = a.item = id;
                a.item_name = name_of(id);
                a.model = model_of(id);
                a.hardpoint = remote;
                a.local = local;
                a.key = c->name + ":" + hex8(id) + ":" + std::to_string(row);
                dock_local.emplace(std::pair{id, remote}, local);
                idx->docks[remote].push_back(std::move(a));
            }
        }
    // the links: on the parent's template, the child placed on the parent's hardpoint
    for (const auto &[comp, field] : {std::pair{"PhysicalLink", "Hardpoint"}, {"EquipmentLink", "DockHardpoint"}}) {
        const Comp *c = w.comp(comp);
        if (!c)
            continue;
        for (std::size_t row = 0; row < c->groups.size(); row++) {
            const Comp::Group &g = c->groups[row];
            std::uint32_t hp = u32_field(*c, g.row, name_hash(field)), child = u32_field(*c, g.row, CHILD);
            if (!hp || !child)
                continue;
            for (std::uint32_t id : g.ids) {
                std::uint32_t host = model_of(id);
                if (!host)
                    continue;
                Attachment a;
                a.component = c->name;
                a.owner = id;
                a.item = child;
                a.item_name = name_of(child);
                a.model = model_of(child);
                a.hardpoint = hp;
                // an equipped item lands by its holster row for that dock, if it has one
                if (auto it = dock_local.find({child, hp}); it != dock_local.end())
                    a.local = it->second;
                a.key = c->name + ":" + hex8(id) + ":" + std::to_string(row);
                idx->links[host].push_back(std::move(a));
            }
        }
    }
    world_index_ = std::move(idx);
    return resolved_world_.get();
}

std::string Project::resolved_template_name(std::uint32_t id) const
{
    if (!resolved_world() || !world_index_)
        return {};
    auto it = world_index_->names.find(id);
    return it == world_index_->names.end() ? std::string() : it->second;
}

std::vector<Attachment> Project::attachments(std::uint32_t model, const std::vector<std::uint32_t> &nodes) const
{
    std::vector<Attachment> out;
    if (!resolved_world() || !world_index_)
        return out;
    const WorldIndex &idx = *world_index_;
    auto links = idx.links.find(model);
    for (std::uint32_t n : nodes) {
        if (auto it = idx.docks.find(n); it != idx.docks.end())
            out.insert(out.end(), it->second.begin(), it->second.end());
        if (links != idx.links.end())
            for (const Attachment &a : links->second)
                if (a.hardpoint == n)
                    out.push_back(a);
    }
    return out;
}

// ---- game data: textures, item models ----------------------------------------------------------

const std::vector<std::unique_ptr<WadReader>> &Project::game_wads() const
{
    if (!game_wads_open_) {
        game_wads_open_ = true;
        if (paths_.game_data) {
            std::vector<std::string> names = wads();
            // vz.wad first: it holds every model and nearly every texture
            std::stable_partition(names.begin(), names.end(), [](const std::string &n) { return n == "vz.wad"; });
            for (const std::string &n : names)
                try {
                    game_wads_.push_back(std::make_unique<WadReader>((*paths_.game_data / n).string()));
                } catch (const std::exception &) {
                    // an unreadable wad holds nothing
                }
        }
    }
    return game_wads_;
}

std::shared_ptr<const Texture> Project::texture(std::uint32_t hash) const
{
    if (auto it = textures_.find(hash); it != textures_.end())
        return it->second;
    std::shared_ptr<const Texture> t;
    for (const auto &w : game_wads()) {
        try {
            if (std::optional<Texture> found = find_texture(*w, hash)) {
                t = std::make_shared<const Texture>(std::move(*found));
                break;
            }
        } catch (const std::exception &) {
            break;   // there but unreadable: grey
        }
    }
    textures_[hash] = t;
    return t;
}

const Asset *Project::our_model(std::uint32_t hash) const
{
    for (const Asset *a : assets_->overrides())
        if (name_hash(a->name) == hash)
            return a;
    for (const Asset &a : assets_->assets())
        if (a.kind() == "rigid_model")
            for (const auto &[n, scale] : variants(a))
                if (name_hash(n) == hash)
                    return &a;
    return nullptr;
}

std::shared_ptr<const Preview> Project::model_preview(std::uint32_t hash)
{
    if (const Asset *a = our_model(hash)) {
        auto v = peek(a->kind(), a->name)->view();
        return v->error.empty() ? v->mesh : nullptr;
    }
    if (auto it = stock_previews_.find(hash); it != stock_previews_.end())
        return it->second;
    std::shared_ptr<const Preview> p;
    if (!game_wads().empty())
        try {
            std::vector<Bytes> files = game_wads().front()->find_files(hash);
            if (!files.empty()) {
                std::vector<Model> split;
                for (std::size_t k = 1; k < files.size(); k++)
                    split.push_back(Model::read(files[k]));
                p = std::make_shared<const Preview>(preview(Model::read(files.front()), 1, split));
            }
        } catch (const std::exception &) {
        }
    stock_previews_[hash] = p;
    return p;
}

// ---- a document's attachments ------------------------------------------------------------------

const Resolved<std::vector<Attachment>> &Document::attachments() const
{
    if (attachments_)
        return *attachments_;
    Resolved<std::vector<Attachment>> r;
    std::string k = kind();
    if (k == "model" || k == "model_fragment") {
        try {
            const ModelNodes &nodes = model_nodes().value;
            if (!model_nodes().error.empty())
                throw AssetError(model_nodes().error);
            std::vector<std::uint32_t> hashes;
            for (const ModelNode &n : nodes.nodes)
                hashes.push_back(n.hash);
            r.value = project_->attachments(name_hash(target()->name), hashes);
            if (!project_->world_error().empty())
                r.error = project_->world_error();
        } catch (const std::exception &e) {
            r.error = e.what();
        }
    }
    attachments_ = std::move(r);
    return *attachments_;
}

const std::set<std::string> &Document::shown_attachments() const
{
    if (!shown_) {
        // the first of each hardpoint our layers add
        shown_.emplace();
        std::set<std::uint32_t> done;
        const ModelNodes &nodes = model_nodes().value;
        for (const Attachment &a : attachments().value) {
            int i = -1;
            for (std::size_t n = 0; n < nodes.nodes.size(); n++)
                if (nodes.nodes[n].hash == a.hardpoint)
                    i = int(n);
            if (i >= 0 && nodes.nodes[std::size_t(i)].origin != Origin::Stock && a.model && done.insert(a.hardpoint).second)
                shown_->insert(a.key);
        }
    }
    return *shown_;
}

bool Document::attachment_shown(const std::string &key) const
{
    return shown_attachments().count(key) > 0;
}

void Document::show_attachment(const std::string &key, bool shown)
{
    std::set<std::string> s = shown_attachments();
    if (shown ? !s.insert(key).second : !s.erase(key))
        return;
    shown_ = std::move(s);
    if (view_) {
        auto v = std::make_shared<View>(*view_);   // shares the mesh
        attach(*v);
        view_ = v;
    }
    project_->notify({Change::Type::View, file(), {file()}});
}

bool Document::attachments_use(const std::string &file) const
{
    const Asset *a = project_->assets_->by_file(file);
    if (!a)
        return false;
    std::string k = a->kind();
    if (k == "template" || k == "template_fragment")
        return true;
    if (k != "model" && k != "rigid_model")
        return false;
    for (const Attachment &at : attachments().value)
        if (attachment_shown(at.key) && project_->our_model(at.model) == a)
            return true;
    return false;
}

void Document::attach(View &v) const
{
    v.attachments.clear();
    if (v.error.empty())
        for (const Attachment &a : attachments().value) {
            if (!a.model || !attachment_shown(a.key))
                continue;
            int node = -1;
            for (int i = int(v.nodes.size()) - 1; i >= 0 && node < 0; i--)
                if (v.nodes[std::size_t(i)].hash == a.hardpoint)
                    node = i;
            std::shared_ptr<const Preview> mesh = node >= 0 ? project_->model_preview(a.model) : nullptr;
            if (!mesh)
                continue;
            ViewAttachment va;
            va.key = a.key;
            va.hardpoint = v.node_names[std::size_t(node)];
            va.node = node;
            va.local = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
            if (a.local)
                for (const PreviewNode &n : mesh->nodes)
                    if (n.hash == a.local)
                        va.local = inverse_affine(n.rest);
            va.mesh = std::move(mesh);
            v.attachments.push_back(std::move(va));
        }
    // every texture drawn
    auto add = [&](const Preview &p) {
        for (const PreviewMaterial &m : p.materials)
            if (m.texture && !v.textures.count(m.texture))
                if (auto t = project_->texture(m.texture))
                    v.textures.emplace(m.texture, std::move(t));
    };
    if (v.mesh)
        add(*v.mesh);
    for (const ViewAttachment &a : v.attachments)
        add(*a.mesh);
}

}  // namespace mc2vr::editor
