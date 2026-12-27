// Animation documents (docs/editor.md "Animation editor"): a stock clip shown on a model, posed at
// the document's time, optionally seated in a vehicle (the seat preview); and what the seat preview
// reads from the stock data (Project::vehicle_seats).
#include <algorithm>
#include <cstdlib>

#include "assets/animation.hpp"
#include "assets/animation_table.hpp"
#include "assets/templates.hpp"
#include "assets/wad.hpp"
#include "editor/model/project.hpp"

namespace mc2vr::editor {

using namespace assets;

namespace {

using Mat = std::array<double, 16>;

Mat mul(const Mat &a, const Mat &b)
{
    Mat out{};
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++)
            for (int k = 0; k < 4; k++)
                out[std::size_t(4 * r + c)] += a[std::size_t(4 * r + k)] * b[std::size_t(4 * k + c)];
    return out;
}

// A hash-valued template field as decoded (8 hex digits, or an integer); 0 if absent.
std::uint32_t hash_value(const std::vector<std::pair<std::uint32_t, Value>> &row, const char *field)
{
    std::uint32_t h = name_hash(field);
    for (const auto &[k, v] : row)
        if (k == h) {
            if (v.is_string() && is_hex8(v.s))
                return std::uint32_t(std::strtoul(v.s.c_str(), nullptr, 16));
            if (v.is_number())
                return std::uint32_t(std::int64_t(v.number()));
        }
    return 0;
}

// The first row of a single-row component of a template, decoded (empty if it has none).
std::vector<std::pair<std::uint32_t, Value>> first_row(const World &w, const char *comp, std::uint32_t tid)
{
    if (const Comp *c = w.comp(comp)) {
        std::vector<Bytes> rows = c->rows(tid);
        if (!rows.empty())
            return c->decode(rows.front());
    }
    return {};
}

// The rider clips the seat preview offers: the action and its label
// (docs/reverse_engineering/vehicle_seat_animations.md "Seat -> clip").
const std::pair<const char *, std::uint32_t> SEAT_ACTIONS[] = {
    {"idle", ACTION_IDLE},       {"steer L2", 0x6AC757B5}, {"steer L1", 0x31884D47},
    {"steer R1", 0x1B83964E},    {"steer R2", 0x41560D60}, {"steer (analog)", 0xC915BF18},
};

}  // namespace

// ---- Project ------------------------------------------------------------------------------------

std::shared_ptr<const Animation> Project::animation(std::uint32_t hash) const
{
    if (auto it = animations_.find(hash); it != animations_.end())
        return it->second;
    if (game_wads().empty())
        throw AssetError("animations need the game data directory");
    std::optional<Bytes> file = game_wads().front()->find_file(hash, TYPE_ANIMATION);
    if (!file)
        throw AssetError("no animation " + names_.label(hash) + " in vz.wad");
    std::shared_ptr<const Animation> a;
    try {
        a = std::make_shared<const Animation>(Animation::read(*file));
    } catch (const std::exception &e) {
        throw AssetError(names_.label(hash) + ": " + e.what());
    }
    animations_[hash] = a;
    return a;
}

const AnimationTable &Project::animation_table(std::uint32_t hash) const
{
    auto it = animation_tables_.find(hash);
    if (it == animation_tables_.end()) {
        if (game_wads().empty())
            throw AssetError("animation tables need the game data directory");
        std::optional<AnimationTable> t = find_animation_table(*game_wads().front(), hash);
        if (!t)
            throw AssetError("no AnimationTable " + hex8(hash) + " in vz.wad");
        it = animation_tables_.emplace(hash, std::make_shared<const AnimationTable>(std::move(*t))).first;
    }
    return *it->second;
}

std::vector<VehicleSeat> Project::vehicle_seats(const std::string &vehicle) const
{
    const World *w = world();
    if (!w)
        throw AssetError("the seat preview needs the game data directory");
    auto it = w->names.find(vehicle);
    if (it == w->names.end())
        throw AssetError("no stock template named " + vehicle);
    std::uint32_t tid = it->second.front();
    auto set = first_row(*w, "VehicleAnimationSet", tid);
    std::uint32_t model = hash_value(first_row(*w, "ModelName", tid), "Model");
    std::uint32_t vclass = hash_value(set, "VehicleClass"), vname = hash_value(set, "VehicleName");
    const AnimationTable &actions = animation_table(ACTION_TABLE), &vehicles = animation_table(VEHICLE_ANIMATION_TABLE);
    std::vector<VehicleSeat> out;
    const Comp *links = w->comp("SeatLink");
    for (const Bytes &row : links ? links->rows(tid) : std::vector<Bytes>{}) {
        auto f = links->decode(row);
        VehicleSeat s;
        s.name_hash = hash_value(f, "NAME");
        const std::string *n = names_.find(s.name_hash);
        s.name = n ? *n : hex8(s.name_hash);
        s.hardpoint = hash_value(f, "Hardpoint");
        s.model = model;
        s.vehicle_class = vclass;
        s.vehicle_name = vname;
        for (const auto &[label, action] : SEAT_ACTIONS) {
            SeatClip c = seat_clip(actions, vehicles, vclass, vname, s.name_hash, action);
            // the idle always (the default clip where nothing matches); another action only from the
            // seat's own row, resolved for this vehicle (else the idle stays)
            if (action == ACTION_IDLE || (c.own && !c.fallback))
                s.clips.emplace_back(label, c.clip);
        }
        out.push_back(std::move(s));
    }
    return out;
}

SeatRef Project::driver_seat(const std::string &vehicle) const
{
    std::vector<VehicleSeat> seats = vehicle_seats(vehicle);
    for (std::size_t i = 0; i < seats.size(); i++)
        if (seats[i].name_hash == name_hash("seat_driver"))
            return {vehicle, i};
    return {vehicle, 0};
}

// ---- Document -----------------------------------------------------------------------------------

std::shared_ptr<const Animation> Document::animation() const
{
    if (!stock_ || stock_->kind != "animation")
        throw AssetError(file() + " is not an animation");
    return project_->animation(hash_of(stock_->name));
}

void Document::set_skeleton(const std::string &model)
{
    if (model == skeleton_)
        return;
    skeleton_ = model;
    view_.reset();
    project_->notify({Change::Type::View, file(), {file()}});
}

void Document::set_seat(const std::optional<SeatRef> &seat)
{
    project_->last_seat_ = seat;
    if (seat == seat_)
        return;
    seat_ = seat;
    view_.reset();
    project_->notify({Change::Type::View, file(), {file()}});
}

void Document::set_time(double t)
{
    std::shared_ptr<const Animation> clip;
    try {
        clip = animation();
    } catch (const std::exception &) {
        return;
    }
    t = std::clamp(t, 0.0, clip->duration());
    if (t == time_ && view_)
        return;
    time_ = t;
    if (!view_ || !view_->posed)
        return;   // nothing posed to move (the next build poses at time_)
    auto v = std::make_shared<View>(*view_);
    pose(*v);
    view_ = v;
    project_->notify({Change::Type::Preview, file(), {file()}});
}

void Document::set_root_motion(bool on)
{
    if (on == root_motion_)
        return;
    root_motion_ = on;
    if (!view_ || !view_->posed)
        return;
    auto v = std::make_shared<View>(*view_);
    pose(*v);
    view_ = v;
    project_->notify({Change::Type::Preview, file(), {file()}});
}

void Document::pose(View &v) const
{
    std::shared_ptr<const Animation> clip = animation();
    std::vector<QsTransform> tracks = clip->sample(time_);
    if (int r = clip->root_track(); !root_motion_ && r >= 0 && std::size_t(r) < tracks.size())
        tracks[std::size_t(r)].t = clip->frame(0)[std::size_t(r)].t;
    v.nodes = pose_nodes(v.mesh->nodes, *clip, tracks);
    if (seat_rest_)   // seated: in the vehicle's space (the rider's pose x the seat hardpoint's rest)
        for (PreviewNode &n : v.nodes)
            n.rest = mul(n.rest, *seat_rest_);
}

std::shared_ptr<View> Document::build_animation_view() const
{
    auto v = std::make_shared<View>();
    v->mesh = std::make_shared<Preview>();
    v->label = skeleton_;
    seat_rest_.reset();
    try {
        std::shared_ptr<const Preview> mesh = project_->model_preview(hash_of(skeleton_));
        if (!mesh)
            throw AssetError("no model " + skeleton_ + " to show the clip on");
        std::shared_ptr<const Preview> car;
        if (seat_) {
            std::vector<VehicleSeat> seats = project_->vehicle_seats(seat_->vehicle);
            if (seat_->seat >= seats.size())
                throw AssetError(seat_->vehicle + " has no seat " + std::to_string(seat_->seat));
            const VehicleSeat &s = seats[seat_->seat];
            car = s.model ? project_->model_preview(s.model) : nullptr;
            if (!car)
                throw AssetError(seat_->vehicle + ": no vehicle model to show");
            for (const PreviewNode &n : car->nodes)
                if (n.hash == s.hardpoint)
                    seat_rest_ = n.rest;
            if (!seat_rest_)
                throw AssetError(seat_->vehicle + ": its model has no seat hardpoint " + project_->names_.label(s.hardpoint));
            v->label = skeleton_ + " in " + seat_->vehicle + " · " + s.name;
        }
        v->mesh = mesh;
        for (const PreviewNode &n : mesh->nodes) {
            const std::string *known = project_->names_.find(n.hash);
            v->node_names.push_back(known ? *known : hex8(n.hash));
        }
        v->posed = true;
        pose(*v);
        attach(*v);   // the rider's textures
        if (car) {
            // the vehicle at the origin of its own space, unposed
            ViewAttachment va;
            va.key = "seat";
            va.node = -1;
            va.local = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
            va.mesh = car;
            v->attachments.push_back(va);
            for (const PreviewMaterial &m : car->materials)
                if (m.texture && !v->textures.count(m.texture))
                    if (auto t = project_->texture(m.texture))
                        v->textures.emplace(m.texture, std::move(t));
        }
    } catch (const std::exception &e) {
        seat_rest_.reset();
        auto empty = std::make_shared<View>();
        empty->mesh = std::make_shared<Preview>();
        empty->label = v->label;
        empty->error = e.what();
        return empty;
    }
    return v;
}

}  // namespace mc2vr::editor
