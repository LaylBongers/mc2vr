// The visible steering wheel — see steering_wheel_object.hpp.

#include "vr/steering_wheel_object.hpp"

#include <cmath>
#include <cstdint>

#include "game/animation.hpp"  // bone_name_hash
#include "game/objects.hpp"
#include "game/weapons.hpp"
#include "hooks/frame_tick.hpp"
#include "hooks/vr_components.hpp"
#include "log.hpp"
#include "vr/seat_view.hpp"
#include "vr/steering_wheel.hpp"
#include "vr/vec_math.hpp"
#include "window_report.hpp"

namespace mc2vr::steering_wheel_object {

namespace {

using math::Vec3;

constexpr float kPi = 3.14159265f;
constexpr uint32_t kWheelHardpoint = game::bone_name_hash("HP_VR_SteeringWheel");  // F67213DF
using vr_components::VrSteeringWheel;
// A vehicle found without a wheel is searched again this often (frames).
constexpr uint64_t kSearchFrames = 60;

struct State {
    uint32_t vehicle = 0;  // the vehicle searched
    uint32_t wheel = 0;    // its wheel, 0 = none
    float radius = 0.0f;   // m, from the control's VrSteeringWheel.RimHardpoint
    float lock = 0.0f;     // radians, VrSteeringWheel.LockAngle
    uint64_t searched = 0;  // the frame of the last search
    bool logged = false;    // the vehicle's wheel (or its absence) has been logged
    bool unloaded_logged = false;  // logged: a control on HP_VR_SteeringWheel without its rim (model not loaded)
    bool turned = false;    // the wheel's link carries our rotation
    bool unaddressed = false;  // logged: the relation can't update the record in place
    uint32_t serial = 0;
};
State g;

struct Window {
    uint64_t turned = 0, no_wheel = 0, no_frame = 0, unaddressed = 0;
    float angle_min = 0.0f, angle_max = 0.0f;
    uint32_t lost = 0;
};
WindowReport<Window> g_window;

const void *link_relation() { return reinterpret_cast<const void *>(game::g_Rel_RuntimePhysicalLink); }

uint32_t template_of(uint32_t handle)
{
    using namespace game;
    const uint8_t *so = ComponentStore_FindData(reinterpret_cast<const void *>(g_Store_SceneObject), handle);
    return so != nullptr ? *reinterpret_cast<const uint32_t *>(so + scene_object::kTemplate) : 0u;
}

// A control's rim radius (m): its rim hardpoint's distance from its origin in
// the wheel plane, in the control's own space. False while the child has no
// such hardpoint (its model not loaded yet: no pose record; or a bad RimHardpoint).
bool rim_radius(uint32_t child, uint32_t rim, float *radius)
{
    alignas(16) float m[16];
    // the pose record first: the lookup resolves hardpoints against it (docs/reverse_engineering/pose_records.md)
    if (game::PoseStore_GetOwnerObject(child) == nullptr) return false;
    if (game::Object_GetHardpointLocalMatrix(rim, child, m) == 0) return false;
    *radius = std::sqrt(m[12] * m[12] + m[13] * m[13]);
    return *radius > 0.0f;
}

// The vehicle's RuntimePhysicalLink records on HP_VR_SteeringWheel (want = 0:
// the first whose child's template has VrSteeringWheel and whose rim is found,
// the steering control; else only the child want, the rim not looked up
// again). *pending: a control on the hardpoint whose rim isn't found (yet). With include_template the walk also visits the
// vehicle's template ancestors' records. Records are read from the iteration itself: the template spawn keys
// its links by the template record's +4, not by the child, so
// Relation_FindRecord(child, vehicle) doesn't find them (live 2026-12-27: a
// crash on the first seated frame; RelationIter_Key).
struct Found {
    uint32_t child = 0;
    const VrSteeringWheel *control = nullptr;  // want = 0 only
    float radius = 0.0f;  // m (want = 0 only)
    const game::PhysicalLinkRecord *rec = nullptr;
    uint32_t key = 0;  // the record's key: (vehicle, key) is what Relation_Set rewrites
};
bool find_link(uint32_t vehicle, uint32_t want, bool include_template, Found *out, int *children,
               bool *pending = nullptr)
{
    using namespace game;
    *out = Found{};
    if (pending != nullptr) *pending = false;
    int n = 0;
    RelationIter it{};
    RelationIter_Begin(vehicle, &it, link_relation(), include_template ? 1u : 0u, 1);
    while (it.index >= 0) {
        n++;
        const uint32_t child = RelationIter_Child(it);
        const auto *rec = reinterpret_cast<const PhysicalLinkRecord *>(RelationIter_Record(it));
        if (out->child == 0 && rec != nullptr && rec->parent_hash == kWheelHardpoint) {
            float radius = 0.0f;
            const VrSteeringWheel *control = want == 0 ? hooks::vr_components::find<VrSteeringWheel>(child) : nullptr;
            if (want != 0 ? child == want : control != nullptr && rim_radius(child, control->rim_hardpoint, &radius))
                *out = Found{child, control, radius, rec, RelationIter_Key(it)};
            else if (control != nullptr && pending != nullptr)
                *pending = true;
        }
        RelationIter_Next(&it);
    }
    RelationIter_End(it);
    if (children != nullptr) *children = n;
    return out->child != 0;
}

// A vehicle hardpoint's world frame: origin and unit axes (rows; the matrix may carry scale).
bool hardpoint_frame(uint32_t vehicle, uint32_t hash, Vec3 *o, Vec3 s[3])
{
    alignas(16) float m[16];
    if (game::Object_GetHardpointWorldMatrix(vehicle, hash, m) < 1) return false;
    for (int i = 0; i < 3; i++) math::normalize(math::load3(&m[4 * i]), &s[i]);
    *o = math::load3(&m[12]);
    return true;
}

// The wheel in seat space: HP_VR_SteeringWheel's frame in the seat frame (the
// rider link's hardpoint after the link's local pose, as seat_view composes it).
bool geometry(uint32_t vehicle, uint32_t rider, steering_wheel::Geometry *geo)
{
    using namespace game;
    const auto *link = static_cast<const PhysicalLinkRecord *>(Relation_FindRecord(link_relation(), rider, vehicle));
    Vec3 so, s[3], wo, w[3];
    if (link == nullptr || !hardpoint_frame(vehicle, link->parent_hash, &so, s) ||
        !hardpoint_frame(vehicle, kWheelHardpoint, &wo, w))
        return false;
    const auto to_world = [&](Vec3 v) { return s[0] * v.x + s[1] * v.y + s[2] * v.z; };
    const math::Quat lq =
        math::normalized({link->local.quat[0], link->local.quat[1], link->local.quat[2], link->local.quat[3]});
    so = so + to_world(math::load3(link->local.pos));
    const Vec3 l0 = to_world(math::rotate(lq, {1, 0, 0})), l1 = to_world(math::rotate(lq, {0, 1, 0})),
               l2 = to_world(math::rotate(lq, {0, 0, 1}));
    const auto to_seat = [&](Vec3 v) { return Vec3{math::dot(v, l0), math::dot(v, l1), math::dot(v, l2)}; };
    geo->centre = to_seat(wo - so);
    geo->right = to_seat(w[0]);
    geo->up = to_seat(w[1]);
    geo->normal = to_seat(w[2]);
    geo->radius = g.radius;
    geo->lock = g.lock;
    return true;
}

// The wheel's link with its local rotation the turn about +Z (the column).
void turn(uint32_t vehicle, uint32_t wheel, uint32_t key, const game::PhysicalLinkRecord &link, float angle)
{
    game::PhysicalLinkRecord rec = link;
    rec.local.quat[0] = 0.0f;
    rec.local.quat[1] = 0.0f;
    rec.local.quat[2] = std::sin(0.5f * angle);
    rec.local.quat[3] = std::cos(0.5f * angle);
    rec.local.serial = ++g.serial;
    game::Relation_Set(link_relation(), vehicle, wheel, key, &rec);
}

// Leaves the current vehicle's wheel: back to its authored (identity) local.
void leave()
{
    Found f;
    if (g.turned && g.wheel != 0 && find_link(g.vehicle, g.wheel, false, &f, nullptr))
        turn(g.vehicle, g.wheel, f.key, *f.rec, 0.0f);
    g.turned = false;
}

void report()
{
    Window win;
    if (!g_window.take(&win)) return;
    if (win.turned == 0 && win.no_wheel == 0 && win.no_frame == 0 && win.lost == 0 && win.unaddressed == 0) return;
    MC2VR_LOG("wheel object: window turned frames %llu | angle %.0f..%.0f deg | no wheel frames %llu, no seat frame "
              "%llu, not updatable %llu, lost %u | now vehicle %08X wheel %08X radius %.3f",
              (unsigned long long)win.turned, win.angle_min * 180.0f / kPi, win.angle_max * 180.0f / kPi,
              (unsigned long long)win.no_wheel, (unsigned long long)win.no_frame, (unsigned long long)win.unaddressed, win.lost, g.vehicle, g.wheel,
              g.radius);
}

} // namespace

void on_frame()
{
    using namespace game;
    report();
    uint32_t vehicle = 0, rider = 0;
    if (!seat_view::seat_objects(&vehicle, &rider) || !seat_view::driver_seat()) {
        leave();
        steering_wheel::set_geometry(nullptr);
        return;
    }
    if (vehicle != g.vehicle) {
        leave();
        g = State{};
        g.vehicle = vehicle;
    }
    // The wheel the engine spawned for the vehicle's template: its instance
    // link record (vehicle -> wheel), looked up every frame.
    Found inst;
    if (g.wheel != 0 && !find_link(vehicle, g.wheel, false, &inst, nullptr)) {
        g_window.w.lost++;
        MC2VR_LOG("wheel object: wheel %08X is no longer linked on vehicle %08X's HP_VR_SteeringWheel", g.wheel, vehicle);
        g.wheel = 0;
        g.turned = false;
    }
    if (g.wheel == 0 && (g.searched == 0 || hooks::frame_count() - g.searched >= kSearchFrames)) {
        g.searched = hooks::frame_count();
        int children = 0;
        bool pending = false;
        if (find_link(vehicle, 0, false, &inst, &children, &pending)) {
            g.wheel = inst.child;
            g.radius = inst.radius;
            g.lock = inst.control->lock_angle * kPi / 180.0f;
            g.logged = false;
            MC2VR_LOG("wheel object: vehicle %08X (template %08X, model %08X) wheel %08X (template %08X, model %08X) "
                      "on HP_VR_SteeringWheel: VrSteeringWheel %s, radius %.3f m from RimHardpoint %08X, lock %.0f deg "
                      "(record key %08X, +4 %08X), local pos (%.3f %.3f %.3f)",
                      vehicle, template_of(vehicle), Object_GetModelHash(vehicle), inst.child, template_of(inst.child),
                      Object_GetModelHash(inst.child),
                      inst.control->control_type == static_cast<int32_t>(vr_components::ControlType::Handlebars)
                          ? "handlebars"
                          : inst.control->control_type == 0 ? "wheel" : "unknown control type",
                      inst.radius, inst.control->rim_hardpoint, inst.control->lock_angle, inst.key, inst.rec->child,
                      inst.rec->local.pos[0], inst.rec->local.pos[1], inst.rec->local.pos[2]);
        } else if (pending) {
            // A control on the hardpoint whose rim isn't found yet (its model not
            // loaded: no pose record): no wheel this frame, looked up again next frame.
            g.searched = 0;
            if (!g.unloaded_logged) {
                g.unloaded_logged = true;
                MC2VR_LOG("wheel object: vehicle %08X has a VrSteeringWheel child on HP_VR_SteeringWheel without its "
                          "RimHardpoint (model not loaded yet?): no wheel until it has one",
                          vehicle);
            }
        } else if (!g.logged) {
            g.logged = true;
            // Diagnostic: a wheel record only among the template ancestors'.
            Found tmpl;
            int all = 0;
            const bool in_template = find_link(vehicle, 0, true, &tmpl, &all);
            MC2VR_LOG("wheel object: vehicle %08X (template %08X, model %08X) has no engine-spawned wheel (%d "
                      "RuntimePhysicalLink records, %d with the template's): no VR wheel",
                      vehicle, template_of(vehicle), Object_GetModelHash(vehicle), children, all);
            if (in_template)
                MC2VR_LOG("wheel object: a wheel record under the template walk: key %08X child %08X template %08X "
                          "radius %.3f",
                          tmpl.key, tmpl.child, template_of(tmpl.child), tmpl.radius);
        }
    }
    const PhysicalLinkRecord *const link = g.wheel != 0 ? inst.rec : nullptr;
    steering_wheel::Geometry geo;
    if (g.wheel == 0 || link == nullptr) {
        g_window.w.no_wheel++;
        steering_wheel::set_geometry(nullptr);
        return;
    }
    if (!geometry(vehicle, rider, &geo)) {
        g_window.w.no_frame++;
        steering_wheel::set_geometry(nullptr);
        return;
    }
    steering_wheel::set_geometry(&geo);
    if (!g.logged) {
        g.logged = true;
        MC2VR_LOG("wheel object: wheel %08X in seat space centre (%.3f, %.3f, %.3f) normal (%.2f, %.2f, %.2f) up "
                  "(%.2f, %.2f, %.2f) radius %.2f",
                  g.wheel, geo.centre.x, geo.centre.y, geo.centre.z, geo.normal.x, geo.normal.y, geo.normal.z,
                  geo.up.x, geo.up.y, geo.up.z, geo.radius);
    }

    // Relation_Set updates the (vehicle, key) record in place only on a
    // relation with several records per parent (flag bit 0); otherwise it
    // would insert a second link.
    if ((reinterpret_cast<const uint8_t *>(link_relation())[8] & 1) == 0) {
        g_window.w.unaddressed++;
        if (!g.unaddressed) {
            g.unaddressed = true;
            MC2VR_LOG("wheel object: ERROR RuntimePhysicalLink has no multi-record flag: wheel %08X not turned", g.wheel);
        }
        return;
    }
    const float angle = steering_wheel::angle();
    turn(vehicle, g.wheel, inst.key, *link, angle);
    g.turned = true;
    Window &w = g_window.w;
    if (w.turned == 0 || angle < w.angle_min) w.angle_min = angle;
    if (w.turned == 0 || angle > w.angle_max) w.angle_max = angle;
    w.turned++;
}

void report_window() { g_window.request(); }

} // namespace mc2vr::steering_wheel_object
