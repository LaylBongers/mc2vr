#include "assets/seat_fit.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>

#include "assets/animation.hpp"
#include "assets/animation_table.hpp"
#include "assets/layer.hpp"
#include "assets/model.hpp"
#include "assets/preview.hpp"
#include "assets/templates.hpp"
#include "assets/toml_writer.hpp"
#include "assets/wad.hpp"

namespace mc2vr::assets::seat_fit {

std::string seat_hips_name(std::uint32_t seat_hardpoint)
{
    return "HP_VR_SeatHips_" + hex8(seat_hardpoint);
}

namespace {

using Row = std::vector<std::pair<std::uint32_t, Value>>;
using Mat = std::array<double, 16>;
using W = wheel_fit::Wheel<double>;

constexpr std::uint32_t PALM_LEFT = 0xFA761573, PALM_RIGHT = 0xF450ED0D;   // bones 61 / 83
constexpr std::uint32_t CLASS_MOTORCYCLE = 0xA14A4912;
// The analog steer event: bikes play its one clip at normalized time (steer/45 deg + 1)/2, the
// middle frame the centred pose (docs/reverse_engineering/vehicle_seat_animations.md).
constexpr std::uint32_t ACTION_ANALOG = 0xC915BF18;
constexpr double PI = 3.14159265358979323846;
// Two fits of one model agree within these (else the model is a conflict).
constexpr double SAME_M = 0.005, SAME_DOT = 0.9999;

// A 32-bit field as decoded (8 hex digits or a number); `absent` if the row lacks it.
std::uint32_t u32(const Row &row, std::uint32_t field, std::uint32_t absent = 0)
{
    for (const auto &[k, v] : row)
        if (k == field) {
            if (v.is_string() && is_hex8(v.s))
                return std::uint32_t(std::strtoul(v.s.c_str(), nullptr, 16));
            if (v.is_number())
                return std::uint32_t(std::int64_t(v.number()));
        }
    return absent;
}
std::uint32_t u32(const Row &row, const char *field) { return u32(row, name_hash(field)); }

Row first_row(const Comp *c, std::uint32_t tid)
{
    if (c) {
        std::vector<Bytes> rows = c->rows(tid);
        if (!rows.empty())
            return c->decode(rows.front());
    }
    return {};
}

V3 point(const Mat &m, const V3 &p)   // row vector p x m
{
    return {p[0] * m[0] + p[1] * m[4] + p[2] * m[8] + m[12], p[0] * m[1] + p[1] * m[5] + p[2] * m[9] + m[13],
            p[0] * m[2] + p[1] * m[6] + p[2] * m[10] + m[14]};
}
wheel_fit::V3<double> dir(const Mat &m, const wheel_fit::V3<double> &d)
{
    return {d.x * m[0] + d.y * m[4] + d.z * m[8], d.x * m[1] + d.y * m[5] + d.z * m[9],
            d.x * m[2] + d.y * m[6] + d.z * m[10]};
}
double dot(const wheel_fit::V3<double> &a, const wheel_fit::V3<double> &b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
double dist(const wheel_fit::V3<double> &a, const wheel_fit::V3<double> &b)
{
    return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z));
}
bool same(const W &a, const W &b)
{
    return dist(a.centre, b.centre) < SAME_M && dot(a.right, b.right) > SAME_DOT && dot(a.normal, b.normal) > SAME_DOT;
}

// Rounded for the asset file (0.1 mm, 0.01 deg); no -0.
double round_to(double x, double step)
{
    double r = std::round(x / step) * step;
    r = std::round(r * 1e6) / 1e6;   // drop the binary residue of the step
    return r == 0.0 ? 0.0 : r;
}

// XYZ Euler degrees of rows (right, up, normal) as rigs::hardpoint_rest composes them
// (Rx * Ry * Rz, row vectors). Of the two solutions, the one with the smaller |x| + |z| (a wheel
// facing back reads (-25, 180, 0), not (155, 0, 180)).
V3 euler_xyz(const W &w)
{
    double m00 = w.right.x, m01 = w.right.y, m02 = w.right.z;
    double m12 = w.up.z, m22 = w.normal.z;
    double y = std::asin(std::clamp(-m02, -1.0, 1.0));
    double x = std::atan2(m12, m22), z = std::atan2(m01, m00);
    auto wrap = [](double a) { return a > PI ? a - 2 * PI : a <= -PI ? a + 2 * PI : a; };
    double x2 = wrap(x + PI), y2 = wrap(PI - y), z2 = wrap(z + PI);
    if (std::fabs(x2) + std::fabs(z2) < std::fabs(x) + std::fabs(z)) {
        x = x2;
        y = y2;
        z = z2;
    }
    return {x * 180.0 / PI, y * 180.0 / PI, z * 180.0 / PI};
}

std::string vec_text(const wheel_fit::V3<double> &v)
{
    char b[96];
    std::snprintf(b, sizeof b, "(%.3f, %.3f, %.3f)", v.x, v.y, v.z);
    return b;
}
std::string vec_text(const V3 &v) { return vec_text(wheel_fit::V3<double>{v[0], v[1], v[2]}); }

Value floats(std::initializer_list<double> xs)
{
    std::vector<Value> out;
    for (double x : xs)
        out.push_back(Value::real(x));
    return Value::array(std::move(out));
}

}  // namespace

SeatedClip seated_clip(const AnimationTable &actions, const AnimationTable &vehicles, std::uint32_t vehicle_class,
                       std::uint32_t vehicle_name, std::uint32_t seat_name, bool driver, bool car_seat)
{
    SeatClip c = seat_clip(actions, vehicles, vehicle_class, vehicle_name, seat_name, ACTION_IDLE);
    SeatedClip out{c.clip, false, c.fallback || c.clip == DEFAULT_RIDER_CLIP};
    if (driver && (vehicle_class == CLASS_MOTORCYCLE || !car_seat)) {
        SeatClip a = seat_clip(actions, vehicles, vehicle_class, vehicle_name, seat_name, ACTION_ANALOG);
        if (!a.fallback && a.clip != DEFAULT_RIDER_CLIP)
            out = {a.clip, true, false};
    }
    return out;
}

V3 seated_pelvis(const std::vector<PreviewNode> &skeleton, const std::vector<PreviewNode> &posed)
{
    const std::uint32_t bone_root = name_hash("Bone_Root"), bone_hips = name_hash("Bone_Hips");
    int hi = -1;
    for (std::size_t i = 0; i < skeleton.size() && hi < 0; i++)
        if (skeleton[i].hash == bone_hips)
            hi = int(i);
    if (hi < 0 || skeleton[std::size_t(hi)].parent < 0 || skeleton[std::size_t(skeleton[std::size_t(hi)].parent)].hash != bone_root ||
        posed.size() != skeleton.size())
        throw AssetError("the skeleton has no Bone_Hips under Bone_Root");
    const std::size_t h = std::size_t(hi), r = std::size_t(skeleton[h].parent);
    const PreviewNode &ref = skeleton[h];
    const wheel_fit::V3<double> off = dir(posed[r].rest, {ref.local[12], ref.local[13], ref.local[14]});
    return {posed[h].rest[12] - off.x, posed[h].rest[13] - off.y, posed[h].rest[14] - off.z};
}

Result fit_seats(const Assets &assets, const Options &opt)
{
    Result r;
    r.names = opt.names;
    WadReader wad((opt.game_data / "vz.wad").string());
    World w(stock_world(opt.game_data), component_defs(assets));
    std::optional<AnimationTable> actions = find_animation_table(wad, ACTION_TABLE);
    std::optional<AnimationTable> vehicles = find_animation_table(wad, VEHICLE_ANIMATION_TABLE);
    if (!actions || !vehicles)
        throw AssetError("fit-seats: vz.wad lacks the action / vehicle animation tables");
    std::optional<Bytes> skel_file = wad.find_file(opt.skeleton);
    if (!skel_file)
        throw AssetError("fit-seats: no model " + opt.skeleton + " in vz.wad");
    const std::vector<PreviewNode> skeleton = preview_nodes(Model::read(*skel_file));
    const double tilt = opt.tilt_deg * (PI / 180.0);

    const Comp *seat_link = w.comp("SeatLink"), *seat_params = w.comp("SeatParameters");
    const Comp *anim_set = w.comp("VehicleAnimationSet"), *model_name = w.comp("ModelName");
    const Comp *physical = w.comp("PhysicalLink");
    if (!seat_link || !seat_params || !anim_set || !model_name || !physical)
        throw AssetError("fit-seats: the stock world lacks a seat / vehicle component");
    std::map<std::uint32_t, std::string> name_of;
    for (const auto &[n, ids] : w.names)
        for (std::uint32_t id : ids)
            name_of[id] = n;

    // What our files already hold (the hand-placement note)
    for (const Asset &a : assets.assets()) {
        if (a.kind() == "model")
            if (const Value *nodes = a.get("nodes"); nodes && nodes->is_table())
                for (const auto &[n, v] : nodes->table)
                    r.authored_nodes[hash_of(a.name)].insert(n);
        if (a.kind() == "template" && a.get(VR_SEAT))
            r.authored_vr_seats.insert(a.name);
    }
    if (!assets.find(WHEEL_PARENT, "template"))
        throw AssetError(std::string("fit-seats: the wheel base template ") + WHEEL_PARENT + " is missing");
    // The steering controls: our templates (the base aside) whose resolved template has
    // a VrSteeringWheel row and whose ModelName is a rigid_model with its RimHardpoint.
    const TemplateSchema schema(w, opt.field_names);
    const std::vector<ComponentDef> defs = component_defs(assets);
    const ComponentDef *wheel_def = find_def(defs, VR_STEERING_WHEEL);
    const ComponentDef *seat_def = find_def(defs, VR_SEAT);
    if (!wheel_def || !seat_def)
        throw AssetError(std::string("fit-seats: no component definition ") + (wheel_def ? VR_SEAT : VR_STEERING_WHEEL) +
                         " (assets/components/)");
    seat_def->require("HasHips");
    wheel_def->require("RimHardpoint");
    const std::int32_t handlebars = wheel_def->require("ControlType").value("Handlebars");
    const Comp *vr_wheel = w.comp(VR_STEERING_WHEEL);
    const Comp *model_comp = w.comp("ModelName");
    const TemplateRef no_links = [](const std::string &s) -> std::uint32_t {
        throw ValueError("a steering control template has no links (" + s + ")");
    };
    for (const Asset &a : assets.assets()) {
        if (a.kind() != "template" || a.name == WHEEL_PARENT)
            continue;
        const Table t = resolve(a, schema, assets);
        const std::vector<Bytes> rows = encode_rows(*vr_wheel, t.table(Key::of(vr_wheel->name)), false, nullptr, no_links);
        const std::vector<Bytes> models = encode_rows(*model_comp, t.table(Key::of(model_comp->name)), false, nullptr, no_links);
        if (rows.empty() || models.empty())
            continue;
        auto field_of = [&](const char *name) {   // a VrSteeringWheel field of the row (u32)
            std::uint32_t v = 0;
            if (const Comp::Field *f = vr_wheel->field(name_hash(name)); f && f->byte() + 4 <= rows.front().size())
                std::memcpy(&v, rows.front().data() + f->byte(), 4);
            return v;
        };
        const std::uint32_t rim_hardpoint = field_of("RimHardpoint");
        const bool is_handlebars = std::int32_t(field_of("ControlType")) == handlebars;
        std::uint32_t model_hash = 0;
        if (const Comp::Field *f = model_comp->field(name_hash("Model")); f && f->byte() + 4 <= models.front().size())
            std::memcpy(&model_hash, models.front().data() + f->byte(), 4);
        const Asset *m = nullptr;
        for (const Asset &x : assets.assets())
            if (x.kind() == "rigid_model" && hash_of(x.name) == model_hash)
                m = &x;
        if (!m)
            throw AssetError("fit-seats: steering control template " + a.name + ": its ModelName " + hex8(model_hash) + " isn't one of our rigid_models");
        bool found = false;
        for (const PreviewNode &n : preview_nodes(build_rigid(assets.model(*m, opt.glb_dir, opt.game_data))))
            if (n.hash == rim_hardpoint) {
                r.wheels.push_back({a.name, m->name, std::hypot(n.rest[12], n.rest[13], n.rest[14]), is_handlebars});
                found = true;
                break;
            }
        if (!found)
            throw AssetError("fit-seats: steering control template " + a.name + ": its model " + m->name +
                             " has no node " + hex8(rim_hardpoint) + " (VrSteeringWheel.RimHardpoint)");
    }
    if (r.wheels.empty())
        throw AssetError(std::string("fit-seats: no steering control templates: none of our templates has a ") +
                         VR_STEERING_WHEEL + " row");
    std::stable_sort(r.wheels.begin(), r.wheels.end(), [](const auto &a, const auto &b) { return a.radius < b.radius; });
    // The nearest radius (a tie: the larger) among the bike's handlebars (none: the wheels) or the car's wheels.
    const bool any_handlebars = std::any_of(r.wheels.begin(), r.wheels.end(), [&](const WheelTemplate &x) {
        return x.handlebars;
    });
    auto choose = [&](double radius, bool bike) {
        const bool want = bike && any_handlebars;
        std::size_t best = r.wheels.size();
        for (std::size_t i = 0; i < r.wheels.size(); i++)
            if (r.wheels[i].handlebars == want &&
                (best == r.wheels.size() ||
                 std::abs(r.wheels[i].radius - radius) <= std::abs(r.wheels[best].radius - radius)))
                best = i;
        if (best == r.wheels.size())
            throw AssetError(std::string("fit-seats: no ") + (want ? "handlebar" : "wheel") +
                             " templates (VrSteeringWheel.ControlType)");
        return best;
    };

    // The car models' nodes (model-space rest) and split state, read once.
    struct CarModel {
        bool found = false, split = false;
        std::vector<PreviewNode> nodes;
    };
    std::map<std::uint32_t, CarModel> cars;
    auto car = [&](std::uint32_t hash) -> const CarModel & {
        auto it = cars.find(hash);
        if (it != cars.end())
            return it->second;
        CarModel c;
        std::vector<Bytes> files = wad.find_files(hash);
        if (!files.empty()) {
            c.found = true;
            c.split = files.size() > 1;
            c.nodes = preview_nodes(Model::read(files.front()));
        }
        return cars.emplace(hash, std::move(c)).first->second;
    };
    // The seated palms and pelvis (seat space = the rider's model space) per clip, posed once: at
    // frame 0, or at the clip's middle (`mid`: a bike's analog steer clip, centred); the pelvis:
    // seated_pelvis (the effective pelvis, as the carrier's seated body solve takes it).
    seated_pelvis(skeleton, skeleton);   // the skeleton has what it needs
    struct Posed {
        std::array<V3, 2> palm{};
        V3 pelvis{};
    };
    std::map<std::pair<std::uint32_t, bool>, Posed> posed_of;
    auto posed_clip = [&](std::uint32_t clip, bool mid) -> const Posed & {
        auto it = posed_of.find({clip, mid});
        if (it != posed_of.end())
            return it->second;
        std::optional<Bytes> file = wad.find_file(clip, TYPE_ANIMATION);
        if (!file)
            throw AssetError("fit-seats: no animation " + hex8(clip) + " in vz.wad");
        Animation a = Animation::read(*file);
        std::vector<PreviewNode> posed = pose_nodes(skeleton, a, a.sample(mid ? a.duration() / 2 : 0.0));
        Posed p;
        int found = 0;
        for (const PreviewNode &n : posed)
            for (int s = 0; s < 2; s++)
                if (n.hash == (s ? PALM_RIGHT : PALM_LEFT) && !(found & (1 << s))) {
                    p.palm[std::size_t(s)] = {n.rest[12], n.rest[13], n.rest[14]};
                    found |= 1 << s;
                }
        if (found != 3)
            throw AssetError("fit-seats: " + opt.skeleton + " lacks a palm helper");
        p.pelvis = seated_pelvis(skeleton, posed);
        return posed_of.emplace(std::make_pair(clip, mid), p).first->second;
    };
    // Reference seat-space wheel from BOAT_WHEEL_REFERENCE ("Phoenix (racing)"), relative to its
    // driver hips, copied onto boats as a placeholder steering wheel.
    bool have_boat_ref = false;
    W boat_ref_wheel{};
    wheel_fit::V3<double> boat_ref_from_hips{};

    // Every template with a first-person car driver seat (docs/vehicle_first_person.md
    // "Generated placements"): SeatParameters bIsDriverSeat, not bIsRiderInvisible, a
    // ControllerCar seat. Motorcycle-class vehicles too: their wheel stands in for the handlebar.
    for (std::uint32_t tid : w.flgs_order) {
        std::vector<Bytes> links = seat_link->rows(tid);
        std::vector<std::pair<std::uint32_t, std::uint32_t>> drivers;   // (NAME, Hardpoint), distinct
        std::vector<std::uint32_t> seat_templates;
        for (const Bytes &b : links) {
            Row link = seat_link->decode(b);
            std::uint32_t child = u32(link, LINK_CHILD);
            Row params = first_row(seat_params, child);
            if (params.empty() || !w.has_flag(child, "ControllerCar") || u32(params, "bIsDriverSeat") != 1 ||
                u32(params, "bIsRiderInvisible") == 1)
                continue;
            std::pair<std::uint32_t, std::uint32_t> key{u32(link, "NAME"), u32(link, "Hardpoint")};
            if (std::find(drivers.begin(), drivers.end(), key) == drivers.end())
                drivers.push_back(key);
            if (std::find(seat_templates.begin(), seat_templates.end(), child) == seat_templates.end())
                seat_templates.push_back(child);
        }
        if (drivers.empty())
            continue;
        Row set = first_row(anim_set, tid);
        Seat s;
        s.id = tid;
        s.name = name_of.count(tid) ? name_of[tid] : hex8(tid);
        s.seat_name = drivers.front().first;
        s.hardpoint = drivers.front().second;
        s.seat_templates = seat_templates;
        s.model = u32(first_row(model_name, tid), "Model");
        s.vehicle_class = u32(set, "VehicleClass");
        s.vehicle_name = u32(set, "VehicleName");
        s.stock_links = int(physical->rows(tid).size());
        s.bike = !set.empty() && s.vehicle_class == CLASS_MOTORCYCLE;
        r.bikes += s.bike;
        if (drivers.size() > 1)
            s.skip = std::to_string(drivers.size()) + " distinct driver seats";
        else if (set.empty())
            s.skip = "no VehicleAnimationSet";
        else if (!s.model)
            s.skip = "no ModelName";
        if (s.skip.empty()) {
            SeatClip c = seat_clip(*actions, *vehicles, s.vehicle_class, s.vehicle_name, s.seat_name, ACTION_IDLE);
            if (s.bike) {   // what plays seated: the analog steer clip, centred (else the idle)
                SeatClip a = seat_clip(*actions, *vehicles, s.vehicle_class, s.vehicle_name, s.seat_name, ACTION_ANALOG);
                if (!a.fallback && a.clip != DEFAULT_RIDER_CLIP) {
                    c = a;
                    s.mid = true;
                }
            }
            s.clip = c.clip;
            if (c.fallback || c.clip == DEFAULT_RIDER_CLIP)
                s.skip = "the default clip " + hex8(DEFAULT_RIDER_CLIP);
        }
        const CarModel *cm = s.skip.empty() ? &car(s.model) : nullptr;
        const Mat *seat_rest = nullptr;
        if (cm && !cm->found)
            s.skip = "model " + hex8(s.model) + " not in vz.wad";
        else if (cm)
            for (const PreviewNode &n : cm->nodes)
                if (n.hash == s.hardpoint && !seat_rest)
                    seat_rest = &n.rest;
        if (cm && cm->found && !seat_rest)
            s.skip = "seat hardpoint " + hex8(s.hardpoint) + " not in its model";
        if (s.skip.empty()) {
            const Posed &posed = posed_clip(s.clip, s.mid);
            const std::array<V3, 2> &p = posed.palm;
            const wheel_fit::V3<double> seat_palm[2] = {{p[0][0], p[0][1], p[0][2]}, {p[1][0], p[1][1], p[1][2]}};
            W fit;
            bool ok = wheel_fit::fit(seat_palm, tilt, &fit);
            s.palm = {point(*seat_rest, p[0]), point(*seat_rest, p[1])};
            V3 c = point(*seat_rest, {fit.centre.x, fit.centre.y, fit.centre.z});
            s.wheel.centre = {c[0], c[1], c[2]};
            s.wheel.radius = fit.radius;
            if (!ok) {
                char b[64];
                std::snprintf(b, sizeof b, "radius %.3f outside %.2f..%.2f m", fit.radius, wheel_fit::kMinRadius,
                              wheel_fit::kMaxRadius);
                s.skip = b;
            } else {
                s.wheel.right = dir(*seat_rest, fit.right);
                s.wheel.up = dir(*seat_rest, fit.up);
                s.wheel.normal = dir(*seat_rest, fit.normal);
                if (s.name == BOAT_WHEEL_REFERENCE) {
                    have_boat_ref = true;
                    boat_ref_wheel = fit;
                    boat_ref_from_hips = {fit.centre.x - posed.pelvis[0], fit.centre.y - posed.pelvis[1],
                                          fit.centre.z - posed.pelvis[2]};
                }
            }
        }
        if (s.skip.empty()) {
            if (w.names[s.name].size() != 1)
                s.no_override = "its Name is shared by " + std::to_string(w.names[s.name].size()) + " stock templates";
        }
        r.seats.push_back(std::move(s));
    }

    // Every first-person seat of every vehicle (a SeatLink row whose seat isn't bIsRiderInvisible;
    // helicopters aside: third person) and its seated pelvis: the seat's idle clip for the
    // vehicle's VehicleAnimationSet and the link's NAME (a driver steering through the analog event,
    // a bike's or a boat's: that clip at its middle) posed. Seat space is the rider's model space.
    // the vehicle seat controllers (a car's, a boat's, a tank's, a turret's, a helicopter's)
    const char *const controllers[] = {"ControllerCar", "ControllerBoat", "ControllerTank", "ControllerTurret",
                                       "ControllerHelicopter"};
    for (std::uint32_t tid : w.flgs_order) {
        std::vector<Bytes> links = seat_link->rows(tid);
        if (links.empty())
            continue;
        bool helicopter = false;
        for (const Bytes &b : links)
            helicopter = helicopter || w.has_flag(u32(seat_link->decode(b), LINK_CHILD), "ControllerHelicopter");
        Row set = first_row(anim_set, tid);
        const std::uint32_t vclass = u32(set, "VehicleClass"), vname = u32(set, "VehicleName");
        const std::uint32_t model = u32(first_row(model_name, tid), "Model");
        // A vehicle: a seat with a vehicle seat controller; buildings' ladder and window seats and
        // the lifestyle chairs have none. A
        // template without a model (a class base) seats no one itself.
        bool driven = false;
        for (const Bytes &b : links)
            for (const char *c : controllers)
                driven = driven || w.has_flag(u32(seat_link->decode(b), LINK_CHILD), c);
        if (!model || !driven) {
            (model ? r.non_vehicles : r.no_model)++;
            continue;
        }
        for (const Bytes &b : links) {
            Row link = seat_link->decode(b);
            SeatUse u;
            u.name = name_of.count(tid) ? name_of[tid] : hex8(tid);
            u.vehicle = tid;
            u.model = model;
            u.seat_name = u32(link, "NAME");
            u.hardpoint = u32(link, "Hardpoint");
            u.seat_template = u32(link, LINK_CHILD);
            u.seat_template_name = name_of.count(u.seat_template) ? name_of[u.seat_template] : hex8(u.seat_template);
            Row params = first_row(seat_params, u.seat_template);
            if (u32(params, "bIsRiderInvisible") == 1)
                continue;
            if (helicopter) {
                r.helicopter_seats++;
                continue;
            }
            if (std::any_of(r.uses.begin(), r.uses.end(), [&](const SeatUse &o) {
                    return o.vehicle == tid && o.seat_name == u.seat_name && o.hardpoint == u.hardpoint;
                }))
                continue;   // a duplicate row
            const bool driver = u32(params, "bIsDriverSeat") == 1;
            const bool car_seat = w.has_flag(u.seat_template, "ControllerCar");
            u.kind = driver ? "driver" : w.has_flag(u.seat_template, "ControllerTurret") ? "gunner" : "passenger";
            if (set.empty()) {
                u.none = "no VehicleAnimationSet";
            } else {
                const SeatedClip c = seated_clip(*actions, *vehicles, vclass, vname, u.seat_name, driver, car_seat);
                u.clip = c.clip;
                u.mid = c.mid;
                const CarModel &cm = car(model);
                if (!cm.found)
                    u.none = "model " + hex8(model) + " not in vz.wad";
                else if (std::none_of(cm.nodes.begin(), cm.nodes.end(), [&](const PreviewNode &n) { return n.hash == u.hardpoint; }))
                    u.none = "seat hardpoint not in its model";
                else if (c.fallback)
                    u.none = "the default clip";
                if (u.none.empty()) {
                    u.posed = true;
                    u.pelvis = posed_clip(c.clip, u.mid).pelvis;
                }
            }
            r.uses.push_back(u);
        }
    }

    // Per model and seat hardpoint one hips hardpoint, from the clip most of the templates seated
    // there play (others past SAME_M are a reported conflict); it also serves the templates seated
    // there without a clip of their own (the default clip).
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::size_t> hips_index;
    for (std::size_t i = 0; i < r.uses.size(); i++) {
        const SeatUse &u = r.uses[i];
        if (!u.posed)
            continue;
        auto [it, fresh] = hips_index.emplace(std::make_pair(u.model, u.hardpoint), r.hips.size());
        if (fresh) {
            Hips h;
            h.model = u.model;
            h.seat = u.hardpoint;
            h.name = seat_hips_name(u.hardpoint);
            r.hips.push_back(h);
        }
        r.hips[it->second].uses.push_back(i);
    }
    for (std::size_t i = 0; i < r.uses.size(); i++) {
        const SeatUse &u = r.uses[i];
        auto it = hips_index.find({u.model, u.hardpoint});
        if (!u.posed && it != hips_index.end() && u.none == "the default clip")
            r.hips[it->second].unposed.push_back(i);
    }
    for (Hips &h : r.hips) {
        std::vector<std::pair<std::size_t, int>> variants;   // (a use, count): distinct (clip, mid)
        for (std::size_t i : h.uses) {
            const SeatUse &u = r.uses[i];
            auto v = std::find_if(variants.begin(), variants.end(), [&](const auto &x) {
                return r.uses[x.first].clip == u.clip && r.uses[x.first].mid == u.mid;
            });
            if (v == variants.end())
                variants.emplace_back(i, 1);
            else
                v->second++;
        }
        std::stable_sort(variants.begin(), variants.end(), [](const auto &a, const auto &b) { return a.second > b.second; });
        const SeatUse &lead = r.uses[variants.front().first];
        h.pelvis = lead.pelvis;
        h.clip = lead.clip;
        h.mid = lead.mid;
        for (std::size_t k = 1; k < variants.size(); k++) {
            const SeatUse &o = r.uses[variants[k].first];
            const double d = dist({lead.pelvis[0], lead.pelvis[1], lead.pelvis[2]}, {o.pelvis[0], o.pelvis[1], o.pelvis[2]});
            char b[160];
            std::snprintf(b, sizeof b, "%s (%s, %d templates) %.1f cm off", hex8(o.clip).c_str(),
                          name_of.count(o.vehicle) ? name_of[o.vehicle].c_str() : hex8(o.vehicle).c_str(), variants[k].second,
                          100.0 * d);
            std::string &into = d < SAME_M ? h.note : h.conflict;
            into += (into.empty() ? "" : "; ") + std::string(b);
        }
        if (!h.conflict.empty())
            h.conflict = "vs clip " + hex8(lead.clip) + ": " + h.conflict;
        const CarModel &cm = car(h.model);
        for (const PreviewNode &n : cm.nodes) {
            if (n.hash == name_hash(h.name))
                h.skip = "the stock model has a " + h.name + " already";
            if (n.hash == h.seat) {
                // parent = the seat hardpoint: offset = the pelvis in model axes, rotation = the seat's axes
                const Mat &m = n.rest;
                W axes;
                axes.right = dir(m, {1, 0, 0});
                axes.up = dir(m, {0, 1, 0});
                axes.normal = dir(m, {0, 0, 1});
                for (wheel_fit::V3<double> *a : {&axes.right, &axes.up, &axes.normal}) {
                    const double l = std::sqrt(dot(*a, *a));
                    *a = {a->x / l, a->y / l, a->z / l};
                }
                const wheel_fit::V3<double> o = {axes.right.x * h.pelvis[0] + axes.up.x * h.pelvis[1] + axes.normal.x * h.pelvis[2],
                                                 axes.right.y * h.pelvis[0] + axes.up.y * h.pelvis[1] + axes.normal.y * h.pelvis[2],
                                                 axes.right.z * h.pelvis[0] + axes.up.z * h.pelvis[1] + axes.normal.z * h.pelvis[2]};
                h.offset = {round_to(o.x, 1e-4), round_to(o.y, 1e-4), round_to(o.z, 1e-4)};
                V3 e = euler_xyz(axes);
                h.rotation = {round_to(e[0], 0.01), round_to(e[1], 0.01), round_to(e[2], 0.01)};
            }
        }
    }

    // Boats: placeholder steering wheels copying BOAT_WHEEL_REFERENCE's wheel offset (relative to
    // driver hips, so seated, offset, and standing boat helms all sit at the same chest/arm reach
    // as Phoenix (racing)) and orientation onto every first-person ControllerBoat driver seat.
    if (!have_boat_ref)
        throw AssetError(std::string("fit-seats: boat wheel reference ") + BOAT_WHEEL_REFERENCE + " was not fitted");
    for (std::uint32_t tid : w.flgs_order) {
        std::vector<Bytes> links = seat_link->rows(tid);
        std::vector<std::pair<std::uint32_t, std::uint32_t>> drivers;   // (NAME, Hardpoint), distinct
        std::vector<std::uint32_t> seat_templates;
        for (const Bytes &b : links) {
            Row link = seat_link->decode(b);
            std::uint32_t child = u32(link, LINK_CHILD);
            Row params = first_row(seat_params, child);
            if (params.empty() || !w.has_flag(child, "ControllerBoat") || u32(params, "bIsDriverSeat") != 1 ||
                u32(params, "bIsRiderInvisible") == 1)
                continue;
            std::pair<std::uint32_t, std::uint32_t> key{u32(link, "NAME"), u32(link, "Hardpoint")};
            if (std::find(drivers.begin(), drivers.end(), key) == drivers.end())
                drivers.push_back(key);
            if (std::find(seat_templates.begin(), seat_templates.end(), child) == seat_templates.end())
                seat_templates.push_back(child);
        }
        if (drivers.empty())
            continue;
        Row set = first_row(anim_set, tid);
        Seat s;
        s.id = tid;
        s.name = name_of.count(tid) ? name_of[tid] : hex8(tid);
        s.seat_name = drivers.front().first;
        s.hardpoint = drivers.front().second;
        s.seat_templates = seat_templates;
        s.model = u32(first_row(model_name, tid), "Model");
        s.vehicle_class = u32(set, "VehicleClass");
        s.vehicle_name = u32(set, "VehicleName");
        s.stock_links = int(physical->rows(tid).size());
        s.boat = true;
        r.boats++;
        if (drivers.size() > 1)
            s.skip = std::to_string(drivers.size()) + " distinct driver seats";
        else if (!s.model)
            s.skip = "no ModelName";
        const CarModel *cm = s.skip.empty() ? &car(s.model) : nullptr;
        const Mat *seat_rest = nullptr;
        if (cm && !cm->found)
            s.skip = "model " + hex8(s.model) + " not in vz.wad";
        else if (cm)
            for (const PreviewNode &n : cm->nodes)
                if (n.hash == s.hardpoint && !seat_rest)
                    seat_rest = &n.rest;
        if (cm && cm->found && !seat_rest)
            s.skip = "seat hardpoint " + hex8(s.hardpoint) + " not in its model";
        const Hips *h = nullptr;
        if (s.skip.empty()) {
            auto hi = hips_index.find({s.model, s.hardpoint});
            if (hi == hips_index.end())
                s.skip = "no derived driver hips";
            else
                h = &r.hips[hi->second];
        }
        if (s.skip.empty()) {
            s.clip = h->clip;
            s.mid = h->mid;
            const V3 seat_centre = {h->pelvis[0] + boat_ref_from_hips.x, h->pelvis[1] + boat_ref_from_hips.y,
                                    h->pelvis[2] + boat_ref_from_hips.z};
            const V3 c = point(*seat_rest, seat_centre);
            s.wheel.centre = {c[0], c[1], c[2]};
            s.wheel.radius = boat_ref_wheel.radius;
            s.wheel.right = dir(*seat_rest, boat_ref_wheel.right);
            s.wheel.up = dir(*seat_rest, boat_ref_wheel.up);
            s.wheel.normal = dir(*seat_rest, boat_ref_wheel.normal);
        }
        if (s.skip.empty()) {
            if (w.names[s.name].size() != 1)
                s.no_override = "its Name is shared by " + std::to_string(w.names[s.name].size()) + " stock templates";
        }
        r.seats.push_back(std::move(s));
    }

    // Per model: the fitted templates' placements must agree (one hardpoint per model).
    std::map<std::uint32_t, std::size_t> model_index;
    for (std::size_t i = 0; i < r.seats.size(); i++) {
        const Seat &s = r.seats[i];
        if (!s.skip.empty())
            continue;
        auto [it, fresh] = model_index.emplace(s.model, r.models.size());
        if (fresh) {
            Placement p;
            p.model = s.model;
            r.models.push_back(p);
        }
        r.models[it->second].seats.push_back(i);
    }
    for (Placement &p : r.models) {
        // the variants (distinct clip + seat hardpoint), the most used first
        std::vector<std::pair<std::size_t, int>> variants;   // (a seat, count)
        for (std::size_t i : p.seats) {
            const Seat &s = r.seats[i];
            auto v = std::find_if(variants.begin(), variants.end(), [&](const auto &x) {
                return r.seats[x.first].clip == s.clip && r.seats[x.first].hardpoint == s.hardpoint;
            });
            if (v == variants.end())
                variants.emplace_back(i, 1);
            else
                v->second++;
        }
        std::stable_sort(variants.begin(), variants.end(), [](const auto &a, const auto &b) { return a.second > b.second; });
        const Seat &lead = r.seats[variants.front().first];
        for (std::size_t k = 1; k < variants.size(); k++) {
            const Seat &o = r.seats[variants[k].first];
            std::string what = "clip " + hex8(o.clip) + " seat " + hex8(o.hardpoint) + " (" + o.name + ", " +
                               std::to_string(variants[k].second) + " templates)";
            if (!same(lead.wheel, o.wheel) || choose(lead.wheel.radius, lead.bike) != choose(o.wheel.radius, lead.bike)) {
                for (std::size_t i : p.seats) {
                    Seat &x = r.seats[i];
                    if (x.clip == o.clip && x.hardpoint == o.hardpoint && x.no_override.empty())
                        x.no_override = "its fit conflicts with the model's placement";
                }
                char b[160];
                std::snprintf(b, sizeof b, ": centre %.1f cm off, radius %.3f vs %.3f",
                              100.0 * dist(lead.wheel.centre, o.wheel.centre), o.wheel.radius, lead.wheel.radius);
                p.conflict += (p.conflict.empty() ? "" : "; ") + what + b;
            } else {
                p.note += (p.note.empty() ? "" : "; ") + what + " agrees";
            }
        }
        if (!p.conflict.empty())
            p.conflict = "vs clip " + hex8(lead.clip) + " seat " + hex8(lead.hardpoint) + ": " + p.conflict;
        const CarModel &cm = car(p.model);
        p.split = cm.split;
        p.clip = lead.clip;
        p.wheel = lead.wheel;
        p.choice = choose(lead.wheel.radius, lead.bike);
        for (const PreviewNode &n : cm.nodes)
            if (n.hash == lead.hardpoint) {
                const PreviewNode &parent = cm.nodes[std::size_t(n.parent >= 0 ? n.parent : 0)];
                p.parent = parent.hash;
                p.offset = {round_to(p.wheel.centre.x - parent.rest[12], 1e-4),
                            round_to(p.wheel.centre.y - parent.rest[13], 1e-4),
                            round_to(p.wheel.centre.z - parent.rest[14], 1e-4)};
                break;
            }
        V3 e = euler_xyz(p.wheel);
        p.rotation = {round_to(e[0], 0.01), round_to(e[1], 0.01), round_to(e[2], 0.01)};
        for (const PreviewNode &n : cm.nodes)
            if (n.hash == name_hash(HARDPOINT))
                p.skip = "the stock model has a " + std::string(HARDPOINT) + " already";
    }

    // The seat templates seated where there are hips: a VrSeat row (the marker; the hardpoint is
    // found by the seat's own hardpoint, so a template shared by several models needs nothing more).
    std::map<std::uint32_t, std::size_t> seat_template_index;
    for (std::size_t i = 0; i < r.hips.size(); i++) {
        if (!r.hips[i].skip.empty())
            continue;
        for (const std::vector<std::size_t> *list : {&r.hips[i].uses, &r.hips[i].unposed})
            for (std::size_t ui : *list) {
                const std::uint32_t st = r.uses[ui].seat_template;
                auto [it, fresh] = seat_template_index.emplace(st, r.seat_templates.size());
                if (fresh) {
                    SeatTemplate t;
                    t.id = st;
                    t.name = name_of.count(st) ? name_of[st] : hex8(st);
                    r.seat_templates.push_back(t);
                }
                std::vector<std::size_t> &hs = r.seat_templates[it->second].hips;
                if (std::find(hs.begin(), hs.end(), i) == hs.end())
                    hs.push_back(i);
            }
    }
    for (SeatTemplate &t : r.seat_templates) {
        if (!name_of.count(t.id) || w.names[t.name].size() != 1)
            t.skip = "its Name is shared by several stock templates";
        else if (w.comp(VR_SEAT) && !w.comp(VR_SEAT)->rows(t.id).empty())
            t.skip = "the stock template has a VrSeat row";
    }

    // The edits: per seat template its VrSeat row; per model its hardpoints (the wheel, the seat
    // hips); per car template the wheel's link.
    std::set<std::string> template_files;
    auto template_edit = [&](const std::string &name, const char *what) {
        bootstrap::Edit e;
        e.file = bootstrap::file_for(assets, name, "template", TEMPLATE_DIR);
        if (!template_files.insert(e.file).second)
            throw AssetError("fit-seats: " + std::string(what) + " template " + name + " is also a car or seat template");
        e.header = Value::make_table({{"inherits", Value::string(name)}, {"kind", Value::string("template")}});
        e.keys = Value::make_table();
        return e;
    };
    for (const SeatTemplate &t : r.seat_templates) {
        if (!t.skip.empty())
            continue;
        bootstrap::Edit e = template_edit(t.name, "seat");
        e.keys.set(VR_SEAT, Value::make_table({{"HasHips", Value::integer(1)}}));
        r.edits.push_back(std::move(e));
    }
    std::map<std::uint32_t, Value> model_nodes;
    auto nodes_of = [&](std::uint32_t model) -> Value & { return model_nodes.try_emplace(model, Value::make_table()).first->second; };
    for (const Hips &h : r.hips)
        if (h.skip.empty())
            nodes_of(h.model).set(h.name, Value::make_table({{"offset", floats({h.offset[0], h.offset[1], h.offset[2]})},
                                                             {"parent", Value::string(hex8(h.seat))},
                                                             {"rotation", floats({h.rotation[0], h.rotation[1], h.rotation[2]})}}));
    for (const Placement &p : r.models) {
        if (!p.skip.empty())
            continue;
        nodes_of(p.model).set(HARDPOINT,
                                 Value::make_table({{"offset", floats({p.offset[0], p.offset[1], p.offset[2]})},
                                                    {"parent", Value::string(hex8(p.parent))},
                                                    {"rotation", floats({p.rotation[0], p.rotation[1], p.rotation[2]})}}));
        for (std::size_t i : p.seats) {
            const Seat &s = r.seats[i];
            if (!s.no_override.empty())
                continue;
            bootstrap::Edit e = template_edit(s.name, "car");
            e.rows = "PhysicalLink";
            for (const Bytes &b : physical->rows(s.id)) {   // the stock rows, restated where the file has none
                Value row = Value::make_table();
                for (const auto &[h, v] : physical->decode(b))
                    row.set(physical->field_name(h, opt.field_names), v);
                e.base.push_back(sorted(row));
            }
            e.row = Value::make_table({{"Hardpoint", Value::string(HARDPOINT)},
                                       {"NAME", Value::string(LINK_NAME)},
                                       {"child", Value::string(r.wheels[p.choice].name)},
                                       {"position", floats({0, 0, 0, 0, 0, 0, 0, 1})}});
            e.match = "NAME";
            r.edits.push_back(std::move(e));
        }
    }
    // Per model its hardpoints, in its override: ours of that name, else a new one in MODEL_DIR named
    // by the model's name where the name table knows it, else its hash.
    for (auto &[hash, nodes] : model_nodes) {
        const std::string *known = opt.names.find(hash);
        const std::string model = known ? *known : hex8(hash);
        r.model_names[hash] = model;
        bootstrap::Edit e;
        e.file = bootstrap::file_for(assets, model, "model", MODEL_DIR);
        e.header = Value::make_table({{"inherits", Value::string(model)}, {"kind", Value::string("model")}});
        e.keys = Value::make_table({{"nodes", sorted(nodes)}});
        r.edits.push_back(std::move(e));
    }
    return r;
}

std::string report(const Result &r)
{
    std::string out;
    char b[512];
    int fitted = 0, templates = 0, overrides = 0, models = 0, conflicts = 0, splits = 0;
    int bike_fitted = 0, bike_overrides = 0, bike_models = 0;
    int boat_fitted = 0, boat_overrides = 0, boat_models = 0;
    std::map<std::size_t, int> per_wheel;
    out += "# Steering control templates (VrSteeringWheel; rim radius from the built model's RimHardpoint)\n";
    for (const WheelTemplate &wt : r.wheels) {
        std::snprintf(b, sizeof b, "%s: %s, radius %.3f, %s\n", wt.name.c_str(), wt.model.c_str(), wt.radius,
                      wt.handlebars ? "handlebars" : "wheel");
        out += b;
    }
    out += "\n# Vehicle models (model: clip; palms L / R or placeholder in model space; fitted centre, radius -> wheel template; "
           "HP_VR_SteeringWheel parent, offset, rotation; templates)\n";
    for (const Placement &p : r.models) {
        const Seat &lead = r.seats[p.seats.front()];
        double tilt = std::asin(std::clamp(p.wheel.normal.y, -1.0, 1.0)) * 180.0 / PI;
        const std::string src = lead.boat
                                    ? std::string("placeholder from ") + BOAT_WHEEL_REFERENCE
                                    : "palms " + vec_text(lead.palm[0]) + " / " + vec_text(lead.palm[1]);
        std::snprintf(b, sizeof b,
                      "%s%s%s: clip %s%s; %s; centre %s radius %.3f -> %s (tilt %.1f deg); parent %s offset %s "
                      "rotation (%.2f, %.2f, %.2f)\n",
                      hex8(p.model).c_str(), p.split ? " (split)" : "",
                      lead.bike ? " (bike)" : lead.boat ? " (boat)" : "", hex8(p.clip).c_str(),
                      lead.mid ? " (middle)" : "", src.c_str(), vec_text(p.wheel.centre).c_str(), p.wheel.radius,
                      r.wheels[p.choice].name.c_str(), tilt, hex8(p.parent).c_str(), vec_text(p.offset).c_str(),
                      p.rotation[0], p.rotation[1], p.rotation[2]);
        out += b;
        std::string users;
        for (std::size_t i : p.seats) {
            const Seat &s = r.seats[i];
            users += (users.empty() ? "" : ", ") + s.name + (s.no_override.empty() ? "" : " [no link: " + s.no_override + "]");
        }
        out += "  templates (" + std::to_string(p.seats.size()) + "): " + users + "\n";
        if (!p.note.empty())
            out += "  variants: " + p.note + "\n";
        if (!p.conflict.empty()) {
            out += "  CONFLICT (the first variant placed): " + p.conflict + "\n";
            conflicts++;
        }
        if (!p.skip.empty()) {
            out += "  SKIPPED, no wheel: " + p.skip + "\n";
            continue;
        }
        models++;
        splits += p.split;
        per_wheel[p.choice]++;
        bike_models += lead.bike;
        boat_models += lead.boat;
        for (std::size_t i : p.seats) {
            bool fit = r.seats[i].no_override.rfind("its fit conflicts", 0) != 0, over = r.seats[i].no_override.empty();
            fitted += fit;
            overrides += over;
            bike_fitted += fit && r.seats[i].bike;
            bike_overrides += over && r.seats[i].bike;
            boat_fitted += fit && r.seats[i].boat;
            boat_overrides += over && r.seats[i].boat;
        }
    }
    out += "\n# Seat hips (model / seat hardpoint: clip; the seated pelvis in seat space; HP_VR_SeatHips_<seat> offset, "
           "rotation; templates posed there + without a clip of their own)\n";
    int hips = 0;
    std::map<std::string, std::array<int, 2>> per_kind;   // kind -> {seats with hips, seats}
    for (const SeatUse &u : r.uses)
        per_kind[u.kind][1]++;
    for (const Hips &h : r.hips) {
        std::snprintf(b, sizeof b, "%s / %s: clip %s%s; pelvis %s; offset %s rotation (%.2f, %.2f, %.2f); %zu + %zu templates\n",
                      hex8(h.model).c_str(), hex8(h.seat).c_str(), hex8(h.clip).c_str(), h.mid ? " (middle)" : "",
                      vec_text(h.pelvis).c_str(), vec_text(h.offset).c_str(), h.rotation[0], h.rotation[1], h.rotation[2],
                      h.uses.size(), h.unposed.size());
        out += b;
        if (!h.note.empty())
            out += "  agreeing: " + h.note + "\n";
        if (!h.conflict.empty())
            out += "  CONFLICT (the most common clip placed): " + h.conflict + "\n";
        if (!h.skip.empty()) {
            out += "  SKIPPED, no hips: " + h.skip + "\n";
            continue;
        }
        hips++;
        for (const std::vector<std::size_t> *list : {&h.uses, &h.unposed})
            for (std::size_t i : *list)
                per_kind[r.uses[i].kind][0]++;
    }
    std::snprintf(b, sizeof b, "%d seat hips on %zu models; first-person seats (vehicle template, seat) with hips:", hips,
                  r.model_names.size());
    out += b;
    for (const auto &[kind, n] : per_kind)
        out += " " + kind + " " + std::to_string(n[0]) + " / " + std::to_string(n[1]) + ";";
    out += " helicopter seats (third person) not derived: " + std::to_string(r.helicopter_seats) +
           "; templates with seats left out: " + std::to_string(r.no_model) + " without a ModelName, " +
           std::to_string(r.non_vehicles) + " not vehicles (no seat with a vehicle seat controller: buildings, chairs)\n";
    out += "\n# Seat templates (VrSeat; the models they sit on with hips)\n";
    int vr_seats = 0;
    for (const SeatTemplate &t : r.seat_templates) {
        out += t.name + " (" + hex8(t.id) + "): " + std::to_string(t.hips.size()) + " seats with hips" +
               (t.skip.empty() ? "" : "; SKIPPED, no VrSeat: " + t.skip) + "\n";
        vr_seats += t.skip.empty();
    }
    std::snprintf(b, sizeof b, "%d seat templates with VrSeat of %zu\n", vr_seats, r.seat_templates.size());
    out += b;
    out += "\n# Needs hand placement (see docs/vehicle_seat_hips.md)\n" + hand_placement_note(r);
    std::map<std::string, std::vector<const Seat *>> skipped;
    for (const Seat &s : r.seats) {
        templates++;
        if (!s.skip.empty()) {
            std::string why = s.skip;
            if (why.rfind("radius ", 0) == 0)
                why = "radius outside 0.10..0.30 m";
            skipped[why].push_back(&s);
        }
    }
    out += "\n# Skipped templates (no wheel)\n";
    for (const auto &[why, list] : skipped) {
        out += why + " (" + std::to_string(list.size()) + "):";
        for (const Seat *s : list) {
            out += " " + s->name;
            if (s->clip)
                out += " [" + hex8(s->clip) + "]";
            if (s->skip.rfind("radius ", 0) == 0)
                out += " {" + s->skip.substr(7, 5) + "}";
            out += ";";
        }
        out += "\n";
    }
    std::string hist;
    for (const auto &[w, n] : per_wheel)
        hist += " " + r.wheels[w].name + " x" + std::to_string(n) + ";";
    std::snprintf(b, sizeof b,
                  "\n# Summary: %d vehicle templates with a first-person driver seat (%d Motorcycle-class, %d boats); %d fitted on "
                  "%d models (%d split), %d template overrides (bikes: %d fitted on %d models, %d overrides; boats: %d placed on %d "
                  "models, %d overrides); %d conflicting models; wheels:%s\n",
                  templates, r.bikes, r.boats, fitted, models, splits, overrides, bike_fitted, bike_models, bike_overrides,
                  boat_fitted, boat_models, boat_overrides, conflicts, hist.c_str());
    out += b;
    return out;
}

namespace {

// The (model, seat hardpoint) groups of seats without derived hips, by reason.
struct Missing {
    std::string reason;
    std::uint32_t model = 0, seat = 0;
    std::string kinds;
    std::vector<std::string> templates;
};

}  // namespace

std::string hand_placement_note(const Result &r)
{
    std::map<std::pair<std::uint32_t, std::uint32_t>, const Hips *> hips_at;
    for (const Hips &h : r.hips)
        hips_at[{h.model, h.seat}] = &h;
    std::set<std::uint32_t> vr_seat;
    for (const SeatTemplate &t : r.seat_templates)
        if (t.skip.empty())
            vr_seat.insert(t.id);
    std::vector<Missing> missing;
    auto add = [&](const std::string &reason, const SeatUse &u) {
        auto m = std::find_if(missing.begin(), missing.end(), [&](const Missing &x) {
            return x.reason == reason && x.model == u.model && x.seat == u.hardpoint;
        });
        if (m == missing.end()) {
            missing.push_back({reason, u.model, u.hardpoint, {}, {}});
            m = missing.end() - 1;
        }
        if (m->kinds.find(u.kind) == std::string::npos)
            m->kinds += (m->kinds.empty() ? "" : ", ") + u.kind;
        m->templates.push_back(u.name);
    };
    for (const SeatUse &u : r.uses) {
        auto h = hips_at.find({u.model, u.hardpoint});
        auto authored = r.authored_nodes.find(u.model);
        const bool has = (h != hips_at.end() && h->second->skip.empty()) ||
                         (authored != r.authored_nodes.end() && authored->second.count(seat_hips_name(u.hardpoint)));
        if (!has)
            add(h != hips_at.end() ? h->second->skip : u.none.empty() ? "no hips" : u.none, u);
        else if (!vr_seat.count(u.seat_template) && !r.authored_vr_seats.count(u.seat_template_name))
            add("seat template " + u.seat_template_name + " has no VrSeat", u);
    }
    std::stable_sort(missing.begin(), missing.end(), [](const Missing &a, const Missing &b) { return a.reason < b.reason; });
    auto model_text = [&](std::uint32_t m) {
        const std::string *n = r.names.find(m);
        return n ? *n + " (" + hex8(m) + ")" : hex8(m);
    };
    std::string out;
    out += "| reason | model | seat hardpoint | seats | vehicle templates |\n|---|---|---|---|---|\n";
    for (const Missing &m : missing) {
        std::string list;
        for (std::size_t k = 0; k < m.templates.size() && k < 4; k++)
            list += (k ? ", " : "") + m.templates[k];
        if (m.templates.size() > 4)
            list += " … (" + std::to_string(m.templates.size()) + ")";
        out += "| " + m.reason + " | " + model_text(m.model) + " | " + model_text(m.seat) + " | " + m.kinds +
               " | " + list + " |\n";
    }
    out += "\nConflicting clips (the most common one placed):\n\n";
    for (const Hips &h : r.hips)
        if (!h.conflict.empty() && h.skip.empty())
            out += "- " + model_text(h.model) + " / " + hex8(h.seat) + ": " + h.conflict + "\n";
    return out;
}

}  // namespace mc2vr::assets::seat_fit
