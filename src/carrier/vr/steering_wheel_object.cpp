// The visible steering wheel — see steering_wheel_object.hpp.

#include "vr/steering_wheel_object.hpp"

#include <windows.h>

#include <cmath>
#include <cstdint>

#include "game/objects.hpp"
#include "game/render_shell.hpp"
#include "game/texture.hpp"
#include "game/weapons.hpp"
#include "hooks/frame_tick.hpp"
#include "log.hpp"
#include "vr/seat_view.hpp"
#include "vr/steering_wheel.hpp"
#include "vr/vec_math.hpp"
#include "window_report.hpp"

namespace mc2vr::steering_wheel_object {

namespace {

using math::Quat;
using math::Vec3;

constexpr float kPi = 3.14159265f;
// "Action Hijack Prop (Pistol)": a template with only ModelName and Name (no
// physics, AI or effects), made to be spawned and attached to a hand
// hardpoint by the hijack animations. Its own model is replaced at once.
constexpr uint32_t kTemplate = 0x800075e3u;
// The wheel models, rim radius 14..26 cm (tools/mc2vr_assets (assets/models/mc2vr_steering_wheel.toml), docs/mod_assets.md).
constexpr int kMinCm = 14, kMaxCm = 26;
constexpr uint32_t kModelHash[kMaxCm - kMinCm + 1] = {
    0x7d58eea1u, 0x0355effcu, 0xdd537593u, 0xfb516636u, 0xe54f04fdu, 0x7b4c1f88u, 0xd0e81f84u,
    0xeaea8709u, 0x48e2cc3eu, 0x6ae5405bu, 0x68f20928u, 0x52f4251du, 0xd0ec9cb2u,
};
// After the engine removed a wanted wheel, wait this many frames before spawning again.
constexpr uint64_t kRespawnFrames = 90;

struct State {
    uint32_t handle = 0;
    uint32_t vehicle = 0;
    uint32_t hardpoint = 0;
    uint32_t model = 0;
    int radius_cm = 0;
    uint32_t serial = 0;
    int registry_state = -2;  // the model's registry entry state (-1 = no entry), as last logged
    uint64_t lost_frame = 0;  // the frame the engine's removal was noticed
};
State g;

struct Window {
    uint64_t attached = 0;
    float angle_min = 0.0f, angle_max = 0.0f;
    uint32_t spawns = 0, removes = 0, lost = 0, failed = 0, no_link = 0;
};
WindowReport<Window> g_window;

// The model's resource registry entry state, -1 = none (no reference taken:
// the engine's own request owns it).
int registry_state(uint32_t model)
{
    using namespace game;
    const uint64_t key = ((uint64_t)kResourceTypeModel << 32) | model;
    void *const table = g_TextureRegistry::get();
    if (table == nullptr) return -1;
    EnterCriticalSection(texture_registry_lock());
    const TextureRegistryEntry *const entry = HashTable_FindByHash64(table, &key);
    const int state = entry != nullptr ? (int)entry->kind : -1;
    LeaveCriticalSection(texture_registry_lock());
    return state;
}

// Our object still exists: its SceneObject record, and its model is ours
// (handles come from a counter, but a new world may count again).
bool alive()
{
    using namespace game;
    return g.handle != 0 && ComponentStore_FindData(reinterpret_cast<const void *>(g_Store_SceneObject), g.handle) &&
           Object_GetModelHash(g.handle) == g.model;
}

void remove(const char *why)
{
    using namespace game;
    if (alive()) {
        PhysicalLink_DetachChild(g.handle);
        Object_DestroyPickup(g.handle);
        g_window.w.removes++;
        MC2VR_LOG("wheel object: removed %08X (%s)", g.handle, why);
    }
    const uint64_t lost = g.lost_frame;
    g = State{};
    g.lost_frame = lost;
}

// The wheel's pose in the vehicle hardpoint's frame: the rider link's local
// pose (seat space -> hardpoint) after the wheel's pose in seat space.
game::Pose link_pose(const game::PhysicalLinkRecord &rider, const steering_wheel::Geometry &geo, float angle)
{
    const Quat basis = math::quat_from_basis(geo.right, geo.up, geo.normal);
    const Quat turn = {0.0f, 0.0f, std::sin(0.5f * angle), std::cos(0.5f * angle)};
    const Quat wheel = basis * turn;  // the turn about model +Z, then model -> seat axes
    const Quat lq = math::normalized({rider.local.quat[0], rider.local.quat[1], rider.local.quat[2],
                                      rider.local.quat[3]});
    const Vec3 pos = math::load3(rider.local.pos) + math::rotate(lq, geo.centre);
    const Quat q = math::normalized(lq * wheel);
    game::Pose p{};
    math::store3(p.pos, pos);
    p.serial = ++g.serial;
    p.quat[0] = q.x;
    p.quat[1] = q.y;
    p.quat[2] = q.z;
    p.quat[3] = q.w;
    return p;
}

// Junk.SpawnWithModel's recipe (LuaJunk_SpawnWithModel's plate).
bool spawn(uint32_t vehicle, uint32_t hardpoint, int radius_cm, const steering_wheel::Geometry &geo)
{
    using namespace game;
    void *const world = g_World::get();
    if (world == nullptr) return false;
    Pose pose{};
    Pose_SetIdentity(&pose, 0);
    Vec3 at;
    if (seat_view::seat_to_world(geo.centre, &at)) math::store3(pose.pos, at);
    pose.serial++;
    const uint32_t handle = World_SpawnObject(world, kTemplate, &pose, 0);
    if (handle == 0) {
        g_window.w.failed++;
        MC2VR_LOG("wheel object: ERROR spawn of template %08X failed", kTemplate);
        return false;
    }
    uint8_t *const so = ComponentStore_FindData(reinterpret_cast<const void *>(g_Store_SceneObject), handle);
    if (so != nullptr) so[kSceneObjectFlags] |= kSceneObjectDynamic;
    const uint32_t model = kModelHash[radius_cm - kMinCm];
    Relation_Set(reinterpret_cast<const void *>(g_Rel_ObjectModel), handle, 0, 0, &model);
    g.handle = handle;
    g.vehicle = vehicle;
    g.hardpoint = hardpoint;
    g.model = model;
    g.radius_cm = radius_cm;
    g.registry_state = registry_state(model);
    g_window.w.spawns++;
    MC2VR_LOG("wheel object: spawned %08X template %08X model mc2vr_steering_wheel_r%d (%08X, registry %d) on "
              "vehicle %08X hardpoint %08X (fit radius %.3f m)%s",
              handle, kTemplate, radius_cm, model, g.registry_state, vehicle, hardpoint, geo.radius,
              so != nullptr ? "" : " (no SceneObject record)");
    return true;
}

void report()
{
    Window win;
    if (!g_window.take(&win)) return;
    if (g.handle == 0 && win.spawns == 0 && win.removes == 0 && win.lost == 0 && win.failed == 0) return;
    MC2VR_LOG("wheel object: window attached frames %llu | angle %.0f..%.0f deg | spawns %u removes %u lost %u "
              "failed %u no rider link %u | now %08X r%d registry %d",
              (unsigned long long)win.attached, win.angle_min * 180.0f / kPi, win.angle_max * 180.0f / kPi,
              win.spawns, win.removes, win.lost, win.failed, win.no_link, g.handle, g.radius_cm, g.registry_state);
}

} // namespace

void on_frame()
{
    using namespace game;
    report();
    // An object the engine removed itself (teardown, a load, its parent's
    // removal) is only forgotten.
    if (g.handle != 0 && !alive()) {
        g_window.w.lost++;
        MC2VR_LOG("wheel object: %08X is gone (removed by the engine); forgotten", g.handle);
        g = State{};
        g.lost_frame = hooks::frame_count();
    }

    steering_wheel::Geometry geo;
    uint32_t vehicle = 0, rider = 0;
    const bool want = steering_wheel::geometry(&geo) && seat_view::seat_objects(&vehicle, &rider);
    if (!want) {
        if (g.handle != 0) remove("no wheel");
        return;
    }
    // The rider's link to the vehicle: the seat hardpoint and seat space.
    const auto *link = static_cast<const PhysicalLinkRecord *>(
        Relation_FindRecord(reinterpret_cast<const void *>(g_Rel_RuntimePhysicalLink), rider, vehicle));
    if (link == nullptr) {
        g_window.w.no_link++;
        if (g.handle != 0) remove("no rider link");
        return;
    }
    int radius_cm = (int)std::lround(geo.radius * 100.0f);
    radius_cm = radius_cm < kMinCm ? kMinCm : radius_cm > kMaxCm ? kMaxCm : radius_cm;
    if (g.handle != 0 && (vehicle != g.vehicle || link->parent_hash != g.hardpoint || radius_cm != g.radius_cm)) {
        remove("seat or fit changed");
    }
    if (g.handle == 0) {
        if (g.lost_frame != 0 && hooks::frame_count() - g.lost_frame < kRespawnFrames) return;
        if (!spawn(vehicle, link->parent_hash, radius_cm, geo)) return;
    }

    const float angle = steering_wheel::angle();
    PhysicalLinkRecord rec{};
    rec.parent_hash = g.hardpoint;
    rec.child = g.handle;
    rec.local = link_pose(*link, geo, angle);
    Relation_Set(reinterpret_cast<const void *>(g_Rel_RuntimePhysicalLink), g.vehicle, g.handle, g.handle, &rec);

    Window &w = g_window.w;
    if (w.attached == 0 || angle < w.angle_min) w.angle_min = angle;
    if (w.attached == 0 || angle > w.angle_max) w.angle_max = angle;
    w.attached++;
    const int state = registry_state(g.model);
    if (state != g.registry_state) {
        MC2VR_LOG("wheel object: model mc2vr_steering_wheel_r%d registry state %d -> %d (frame %llu)", g.radius_cm,
                  g.registry_state, state, (unsigned long long)hooks::frame_count());
        g.registry_state = state;
    }
}

void report_window() { g_window.request(); }

} // namespace mc2vr::steering_wheel_object
