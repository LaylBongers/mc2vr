#include "assets/seat_fit.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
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

std::string hips_hardpoint(std::uint32_t seat) { return "HP_VR_SeatHips_" + hex8(seat); }

bool generated(const std::string &file)
{
    std::size_t slash = file.rfind('/');
    if (slash == std::string::npos)
        return false;
    std::string dir = file.substr(0, slash);
    return dir == MODEL_DIR || dir == TEMPLATE_DIR;
}

Result fit_seats(const Assets &assets, const Options &opt)
{
    Result r;
    WadReader wad((opt.game_data / "vz.wad").string());
    World w(stock_world(opt.game_data));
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

    // Our own hand-made assets own their names (a hand-made override is never replaced).
    const std::string models_dir = std::string(MODEL_DIR) + "/", templates_dir = std::string(TEMPLATE_DIR) + "/";
    std::set<std::string> taken_templates;
    std::set<std::uint32_t> taken_models;
    for (const Asset &a : assets.assets()) {
        if (generated(a.file))
            continue;
        if (a.kind() == "template") {
            taken_templates.insert(a.name);
        } else if (a.kind() == "model" || a.kind() == "rigid_model") {
            taken_models.insert(hash_of(a.name));
        }
    }
    if (!taken_templates.count(WHEEL_PARENT))
        throw AssetError(std::string("fit-seats: the wheel base template ") + WHEEL_PARENT + " is missing");
    // The wheels: our templates inheriting the base whose model is a rigid_model with HP_VR_Rim.
    for (const Asset &a : assets.assets()) {
        const Value *inh = a.get("inherits");
        if (generated(a.file) || a.kind() != "template" || !inh || !inh->is_string() || inh->s != WHEEL_PARENT)
            continue;
        const Value *mn = a.get("ModelName");
        const Value *mv = mn ? mn->get("Model") : nullptr;
        const Asset *m = mv && mv->is_string() ? assets.find(mv->s, "rigid_model") : nullptr;
        if (!m)
            continue;
        const std::vector<PreviewNode> nodes = preview_nodes(build_rigid(assets.model(*m, opt.glb_dir, opt.game_data)));
        for (const PreviewNode &n : nodes)
            if (n.hash == name_hash(RIM_HARDPOINT)) {
                r.wheels.push_back({a.name, m->name, std::hypot(n.rest[12], n.rest[13], n.rest[14])});
                break;
            }
    }
    if (r.wheels.empty())
        throw AssetError(std::string("fit-seats: no wheel templates: none of our templates inheriting \"") + WHEEL_PARENT +
                         "\" names a rigid_model with " + RIM_HARDPOINT + " in its ModelName");
    std::stable_sort(r.wheels.begin(), r.wheels.end(), [](const auto &a, const auto &b) { return a.radius < b.radius; });
    // The nearest radius (a tie: the larger).
    auto choose = [&](double radius) {
        std::size_t best = 0;
        for (std::size_t i = 1; i < r.wheels.size(); i++)
            if (std::abs(r.wheels[i].radius - radius) <= std::abs(r.wheels[best].radius - radius))
                best = i;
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
    // frame 0, or at the clip's middle (`mid`: a bike's analog steer clip, centred). The pelvis is
    // the carrier's (full_body effective_pelvis): Bone_Hips' model position less its reference
    // offset under the Root, turned by the Root's model rotation; the seat clips move the Root, so
    // it is the posed Root's position whenever Bone_Hips keeps its reference translation.
    const std::uint32_t bone_root = name_hash("Bone_Root"), bone_hips = name_hash("Bone_Hips");
    V3 hips_ref{};
    {
        bool found = false;
        for (const PreviewNode &n : skeleton)
            if (n.hash == bone_hips && !found) {
                if (n.parent < 0 || skeleton[std::size_t(n.parent)].hash != bone_root)
                    throw AssetError("fit-seats: " + opt.skeleton + "'s Bone_Hips isn't the Root's child");
                hips_ref = {n.local[12], n.local[13], n.local[14]};
                found = true;
            }
        if (!found)
            throw AssetError("fit-seats: " + opt.skeleton + " lacks Bone_Hips");
    }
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
        const Mat *root = nullptr, *hips = nullptr;
        for (const PreviewNode &n : posed) {
            for (int s = 0; s < 2; s++)
                if (n.hash == (s ? PALM_RIGHT : PALM_LEFT) && !(found & (1 << s))) {
                    p.palm[std::size_t(s)] = {n.rest[12], n.rest[13], n.rest[14]};
                    found |= 1 << s;
                }
            if (n.hash == bone_root && !root)
                root = &n.rest;
            if (n.hash == bone_hips && !hips)
                hips = &n.rest;
        }
        if (found != 3)
            throw AssetError("fit-seats: " + opt.skeleton + " lacks a palm helper");
        if (!root || !hips)
            throw AssetError("fit-seats: " + opt.skeleton + " lacks Bone_Root / Bone_Hips");
        const wheel_fit::V3<double> off = dir(*root, {hips_ref[0], hips_ref[1], hips_ref[2]});
        p.pelvis = {(*hips)[12] - off.x, (*hips)[13] - off.y, (*hips)[14] - off.z};
        return posed_of.emplace(std::make_pair(clip, mid), p).first->second;
    };
    // The templates whose seat plays the default clip (they'd share a model's seat hips).
    std::vector<std::size_t> default_seats;

    // Every template with a first-person car driver seat (docs/vehicle_first_person.md
    // "Generated placements"): SeatParameters bIsDriverSeat, not bIsRiderInvisible, a
    // ControllerCar seat. Motorcycle-class vehicles too: their wheel stands in for the handlebar.
    for (std::uint32_t tid : w.flgs_order) {
        std::vector<Bytes> links = seat_link->rows(tid);
        std::vector<std::pair<std::uint32_t, std::uint32_t>> drivers;   // (NAME, Hardpoint), distinct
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
        }
        if (drivers.empty())
            continue;
        Row set = first_row(anim_set, tid);
        Seat s;
        s.id = tid;
        s.name = name_of.count(tid) ? name_of[tid] : hex8(tid);
        s.seat_name = drivers.front().first;
        s.hardpoint = drivers.front().second;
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
            if (c.fallback || c.clip == DEFAULT_RIDER_CLIP) {
                s.skip = "the default clip " + hex8(DEFAULT_RIDER_CLIP);
                default_seats.push_back(r.seats.size());
            }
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
            s.has_pelvis = true;
            s.pelvis = posed.pelvis;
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
            }
        }
        if (s.skip.empty()) {
            if (s.name.find('/') != std::string::npos)
                s.no_override = "its Name holds '/' (no file name)";
            else if (w.names[s.name].size() != 1)
                s.no_override = "its Name is shared by " + std::to_string(w.names[s.name].size()) + " stock templates";
            else if (taken_templates.count(s.name))
                s.no_override = "a hand-made template of that Name exists";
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
            if (!same(lead.wheel, o.wheel) || choose(lead.wheel.radius) != choose(o.wheel.radius)) {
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
        p.choice = choose(lead.wheel.radius);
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
        if (taken_models.count(p.model))
            p.skip = "a hand-made model file of " + hex8(p.model) + " exists";
        for (const PreviewNode &n : cm.nodes)
            if (n.hash == name_hash(HARDPOINT))
                p.skip = "the stock model has a " + std::string(HARDPOINT) + " already";
    }

    // Per model and seat hardpoint: the seated pelvis of every template seated there (the clip
    // posed; wheel fitted or not). One hardpoint serves them all, so their pelvises must agree, and
    // a template there playing the default clip (no pose of its own offline) leaves the seat
    // without one: the carrier derives those seats' pelvis from the animation.
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::size_t> hips_index;
    for (std::size_t i = 0; i < r.seats.size(); i++) {
        const Seat &s = r.seats[i];
        if (!s.has_pelvis)
            continue;
        auto [it, fresh] = hips_index.emplace(std::make_pair(s.model, s.hardpoint), r.hips.size());
        if (fresh) {
            Hips h;
            h.model = s.model;
            h.seat = s.hardpoint;
            r.hips.push_back(h);
        }
        r.hips[it->second].seats.push_back(i);
    }
    for (Hips &h : r.hips) {
        std::vector<std::pair<std::size_t, int>> variants;   // (a seat, count): distinct (clip, mid)
        for (std::size_t i : h.seats) {
            const Seat &s = r.seats[i];
            auto v = std::find_if(variants.begin(), variants.end(), [&](const auto &x) {
                return r.seats[x.first].clip == s.clip && r.seats[x.first].mid == s.mid;
            });
            if (v == variants.end())
                variants.emplace_back(i, 1);
            else
                v->second++;
        }
        std::stable_sort(variants.begin(), variants.end(), [](const auto &a, const auto &b) { return a.second > b.second; });
        const Seat &lead = r.seats[variants.front().first];
        h.pelvis = lead.pelvis;
        h.clip = lead.clip;
        h.mid = lead.mid;
        for (std::size_t k = 1; k < variants.size(); k++) {
            const Seat &o = r.seats[variants[k].first];
            const double d = dist({lead.pelvis[0], lead.pelvis[1], lead.pelvis[2]}, {o.pelvis[0], o.pelvis[1], o.pelvis[2]});
            char b[96];
            std::snprintf(b, sizeof b, " (%s, %d templates) %.1f cm off", o.name.c_str(), variants[k].second, 100.0 * d);
            std::string what = "clip " + hex8(o.clip) + b;
            if (d < SAME_M)
                h.note += (h.note.empty() ? "" : "; ") + what;
            else
                h.skip += (h.skip.empty() ? "pelvises disagree: vs clip " + hex8(lead.clip) + ": " : "; ") + what;
        }
        for (std::size_t i : default_seats)
            if (r.seats[i].model == h.model && r.seats[i].hardpoint == h.seat)
                h.skip += (h.skip.empty() ? "" : "; ") + r.seats[i].name + " plays the default clip";
        if (taken_models.count(h.model))
            h.skip = "a hand-made model file of " + hex8(h.model) + " exists";
        const CarModel &cm = car(h.model);
        for (const PreviewNode &n : cm.nodes) {
            if (n.hash == name_hash(hips_hardpoint(h.seat)))
                h.skip = "the stock model has a " + hips_hardpoint(h.seat) + " already";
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

    // The files: per model its generated hardpoints (the wheel, the seat hips).
    std::map<std::uint32_t, Value> model_nodes;
    auto nodes_of = [&](std::uint32_t model) -> Value & { return model_nodes.try_emplace(model, Value::make_table()).first->second; };
    for (const Hips &h : r.hips)
        if (h.skip.empty())
            nodes_of(h.model).set(hips_hardpoint(h.seat),
                                     Value::make_table({{"offset", floats({h.offset[0], h.offset[1], h.offset[2]})},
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
            std::vector<Value> rows;
            for (const Bytes &b : physical->rows(s.id)) {   // the stock rows, restated
                Value row = Value::make_table();
                for (const auto &[h, v] : physical->decode(b))
                    row.set(physical->field_name(h, opt.field_names), v);
                rows.push_back(sorted(row));
            }
            rows.push_back(Value::make_table({{"Hardpoint", Value::string(HARDPOINT)},
                                              {"NAME", Value::string(LINK_NAME)},
                                              {"child", Value::string(r.wheels[p.choice].name)},
                                              {"position", floats({0, 0, 0, 0, 0, 0, 0, 1})}}));
            r.files[templates_dir + s.name + ".toml"] = Value::make_table({{"PhysicalLink", Value::array(std::move(rows))},
                                                                    {"inherits", Value::string(s.name)},
                                                                    {"kind", Value::string("template")}});
        }
    }
    for (auto &[hash, nodes] : model_nodes) {
        // named when the name table knows the model (a file-name-safe name), else by its hash
        const std::string *known = opt.names.find(hash);
        std::string model = known && known->find_first_of("/\\:*?\"<>|") == std::string::npos ? *known : hex8(hash);
        r.files[models_dir + model + ".toml"] = Value::make_table(
            {{"inherits", Value::string(model)}, {"kind", Value::string("model")}, {"nodes", sorted(nodes)}});
    }
    return r;
}

std::string report(const Result &r)
{
    std::string out;
    char b[512];
    int fitted = 0, templates = 0, overrides = 0, models = 0, conflicts = 0, splits = 0;
    int bike_fitted = 0, bike_overrides = 0, bike_models = 0;
    std::map<std::size_t, int> per_wheel;
    out += "# Wheel templates (rim radius from the built model's HP_VR_Rim)\n";
    for (const WheelTemplate &wt : r.wheels) {
        std::snprintf(b, sizeof b, "%s: %s, radius %.3f\n", wt.name.c_str(), wt.model.c_str(), wt.radius);
        out += b;
    }
    out += "\n# Car models (model: clip; palms L / R in model space; fitted centre, radius -> wheel template; "
           "HP_VR_SteeringWheel parent, offset, rotation; templates)\n";
    for (const Placement &p : r.models) {
        const Seat &lead = r.seats[p.seats.front()];
        double tilt = std::asin(std::clamp(p.wheel.normal.y, -1.0, 1.0)) * 180.0 / PI;
        std::snprintf(b, sizeof b,
                      "%s%s%s: clip %s%s; palms %s / %s; centre %s radius %.3f -> %s (tilt %.1f deg); parent %s offset %s "
                      "rotation (%.2f, %.2f, %.2f)\n",
                      hex8(p.model).c_str(), p.split ? " (split)" : "", lead.bike ? " (bike)" : "", hex8(p.clip).c_str(),
                      lead.mid ? " (middle)" : "", vec_text(lead.palm[0]).c_str(),
                      vec_text(lead.palm[1]).c_str(), vec_text(p.wheel.centre).c_str(), p.wheel.radius, r.wheels[p.choice].name.c_str(), tilt,
                      hex8(p.parent).c_str(), vec_text(p.offset).c_str(), p.rotation[0], p.rotation[1], p.rotation[2]);
        out += b;
        std::string users;
        for (std::size_t i : p.seats) {
            const Seat &s = r.seats[i];
            users += (users.empty() ? "" : ", ") + s.name + (s.no_override.empty() ? "" : " [no override: " + s.no_override + "]");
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
        for (std::size_t i : p.seats) {
            bool fit = r.seats[i].no_override.rfind("its fit conflicts", 0) != 0, over = r.seats[i].no_override.empty();
            fitted += fit;
            overrides += over;
            bike_fitted += fit && r.seats[i].bike;
            bike_overrides += over && r.seats[i].bike;
        }
    }
    out += "\n# Seat hips (model / seat hardpoint: clip; the seated pelvis in seat space; HP_VR_SeatHips_<seat> offset, "
           "rotation; templates)\n";
    int hips = 0, hips_seats = 0, hips_bikes = 0;
    for (const Hips &h : r.hips) {
        std::snprintf(b, sizeof b, "%s / %s: clip %s%s; pelvis %s; offset %s rotation (%.2f, %.2f, %.2f); %zu templates\n",
                      hex8(h.model).c_str(), hex8(h.seat).c_str(), hex8(h.clip).c_str(), h.mid ? " (middle)" : "",
                      vec_text(h.pelvis).c_str(), vec_text(h.offset).c_str(), h.rotation[0], h.rotation[1], h.rotation[2],
                      h.seats.size());
        out += b;
        if (!h.note.empty())
            out += "  agreeing: " + h.note + "\n";
        if (!h.skip.empty()) {
            out += "  SKIPPED, no hips: " + h.skip + "\n";
            continue;
        }
        hips++;
        hips_seats += int(h.seats.size());
        for (std::size_t i : h.seats)
            hips_bikes += r.seats[i].bike;
    }
    std::snprintf(b, sizeof b, "%d seat hips on %d templates (%d Motorcycle-class)\n", hips, hips_seats, hips_bikes);
    out += b;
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
                  "\n# Summary: %d car templates with a first-person car driver seat (%d Motorcycle-class); %d fitted on "
                  "%d models (%d split), %d template overrides (bikes: %d fitted on %d models, %d overrides); %d "
                  "conflicting models; wheels:%s\n",
                  templates, r.bikes, fitted, models, splits, overrides, bike_fitted, bike_models, bike_overrides, conflicts,
                  hist.c_str());
    out += b;
    return out;
}

std::vector<std::string> write(const fs::path &assets_dir, const Result &r)
{
    std::vector<std::string> out;
    std::error_code ec;
    for (const char *d : {MODEL_DIR, TEMPLATE_DIR}) {
        fs::path dir = assets_dir / d;
        if (fs::is_directory(dir, ec))
            for (const auto &e : fs::directory_iterator(dir)) {
                std::string rel = std::string(d) + "/" + e.path().filename().string();
                if (e.is_regular_file() && e.path().extension() == ".toml" && !r.files.count(rel)) {
                    fs::remove(e.path());
                    out.push_back("removed " + rel);
                }
            }
    }
    int unchanged = 0;
    for (const auto &[rel, data] : r.files) {
        fs::path f = assets_dir / rel;
        if (fs::is_regular_file(f, ec) && identical(sorted(load_toml(f)), sorted(data))) {
            unchanged++;
            continue;
        }
        fs::create_directories(f.parent_path());
        save_toml(f, data);
        out.push_back("wrote " + rel);
    }
    out.push_back("unchanged: " + std::to_string(unchanged));
    return out;
}

}  // namespace mc2vr::assets::seat_fit
