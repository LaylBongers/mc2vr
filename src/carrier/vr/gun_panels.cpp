// The gun panels — see gun_panels.hpp.

#include "vr/gun_panels.hpp"

#include <cstdint>
#include <cstdlib>

#include "game/objects.hpp"
#include "game/player.hpp"
#include "game/weapons.hpp"
#include "hooks/frame_tick.hpp"
#include "log.hpp"
#include "vr/gui_layers.hpp"
#include "vr/vec_math.hpp"
#include "vr/weapons.hpp"
#include "window_report.hpp"

namespace mc2vr::gun_panels {

namespace {

using math::Quat;
using math::Vec3;

constexpr int kHands = 2;  // tracking's indices (weapons::kLeftHand, kRightHand)
const char *const kHandName[kHands] = {"left", "right"};
// Our templates "MC2VR Gun Panel Left" / "Right" (assets/templates/gun_panels/, from scratch:
// Name + ModelName = the hand's panel model, no physics; keep the ids).
constexpr uint32_t kTemplate[kHands] = {0x8000f000u, 0x8000f002u};
// Their models mc2vr_gun_panel_left / _right (assets/models/mc2vr_gun_panel_*.toml; keep the
// names): how a live panel is recognised.
constexpr uint32_t kModelHash[kHands] = {0x16786d77u, 0x45baf8f6u};
const char *const kModelName[kHands] = {"mc2vr_gun_panel_left", "mc2vr_gun_panel_right"};
// After the engine removed a wanted panel, wait this many frames before spawning again.
constexpr uint64_t kRespawnFrames = 90;

// conf (gun_panels.hpp), metres.
float g_back = 0.25f, g_side = 0.07f, g_up = 0.0f;

struct Panel {
    uint32_t handle = 0;
    uint32_t gun = 0;
    uint32_t muzzle = 0;     // the parent hardpoint (the gun's muzzle hash)
    game::Pose local{};      // the panel in the muzzle's frame
    uint32_t serial = 0;
    uint64_t lost_frame = 0; // the frame the engine's removal was noticed
};
Panel g_panel[kHands];
bool g_model_checked[kHands] = {};

struct Window {
    uint64_t attached[kHands];
    uint32_t spawns, removes, lost, failed;
};
WindowReport<Window> g_window;

bool alive(const Panel &p, int hand)
{
    using namespace game;
    return p.handle != 0 && ComponentStore_FindData(reinterpret_cast<const void *>(g_Store_SceneObject), p.handle) &&
           Object_GetModelHash(p.handle) == kModelHash[hand];
}

void remove(int hand, const char *why)
{
    using namespace game;
    Panel &p = g_panel[hand];
    if (alive(p, hand)) {
        PhysicalLink_DetachChild(p.handle);
        Object_DestroyPickup(p.handle);
        g_window.w.removes++;
        MC2VR_LOG("gun panels: %s panel %08X removed from gun %08X (%s)", kHandName[hand], p.handle, p.gun, why);
    }
    const uint64_t lost = p.lost_frame;
    p = Panel{};
    p.lost_frame = lost;
}

bool hidden(uint32_t gun)
{
    const uint8_t *rec = game::Object_GetSceneInstance(gun);
    return rec != nullptr && (*reinterpret_cast<const uint16_t *>(rec + game::kInstanceFlags) & 1) != 0;
}

// The model must be in a mounted package (ours: mc2vr.wad); no degraded mode.
void check_model(int hand)
{
    using namespace game;
    if (g_model_checked[hand]) return;
    const uint32_t key[2] = {kModelHash[hand], kResourceTypeModel};
    const uint32_t state =
        ResourcePackages_GetAssetState(g_ResourcePackages::get(), key, 3);
    if (state == kAssetInNoPackage) {
        fatal("gun panels: model %s (%08X) is in no mounted package: mc2vr.wad missing or stale (build the "
              "mc2vr_wad target; launch.sh deploys it)",
              kModelName[hand], kModelHash[hand]);
    }
    g_model_checked[hand] = true;
}

// The panel's pose in the muzzle hardpoint's frame. muzzle: the hardpoint's
// matrix in weapon space (row vectors: rows 0-2 its axes, row 3 its origin).
// Weapon space is right-handed: barrel = the muzzle's +Z (Pose_Forward, the
// shot axis), up = weapon +Y made square to it, left = up x barrel (weapon +X
// for a level muzzle).
game::Pose local_pose(const float muzzle[16], int hand)
{
    Vec3 mx = math::load3(&muzzle[0]), my = math::load3(&muzzle[4]), mz = math::load3(&muzzle[8]);
    math::normalize(mx, &mx);
    math::normalize(my, &my);
    math::normalize(mz, &mz);
    const Vec3 origin = math::load3(&muzzle[12]);
    const Vec3 barrel = mz;
    Vec3 up;
    if (!math::normalize(math::reject(Vec3{0.0f, 1.0f, 0.0f}, barrel), &up, 1e-3f)) up = my;
    const Vec3 left = math::cross(up, barrel);
    // Toward the body: left of a right-hand gun, right of a left-hand gun.
    const Vec3 side = hand == weapons::kRightHand ? left : -left;
    const Vec3 pos = origin - barrel * g_back + side * g_side + up * g_up;
    // Model +Z (the front) back along the barrel, +Y up, +X the viewer's right.
    const Quat panel = math::quat_from_basis(-left, up, -barrel);
    const Quat qm = math::normalized(math::quat_from_basis(mx, my, mz));
    const Quat q = math::normalized(math::conj(qm) * panel);
    game::Pose p{};
    math::store3(p.pos, math::rotate(math::conj(qm), pos - origin));
    p.quat[0] = q.x;
    p.quat[1] = q.y;
    p.quat[2] = q.z;
    p.quat[3] = q.w;
    return p;
}

// The hand's panel template spawned at the muzzle (World_SpawnObject; its ModelName gives the model).
bool spawn(int hand, uint32_t gun)
{
    using namespace game;
    Panel &p = g_panel[hand];
    void *const world = g_World::get();
    if (world == nullptr) return false;
    const uint8_t *wc = ComponentStore_FindData(reinterpret_cast<const void *>(g_Store_WeaponComponent), gun);
    const uint32_t muzzle = wc != nullptr ? *reinterpret_cast<const uint32_t *>(wc + weapon_component::kMuzzleHash) : 0;
    alignas(16) float local[16];
    alignas(16) float world_m[16];
    if (muzzle == 0 || Object_GetHardpointLocalMatrix(muzzle, gun, local) == 0 ||
        Object_GetHardpointWorldMatrix(gun, muzzle, world_m) < 1) {
        // No muzzle (a thrown weapon, a gun without the hardpoint): no panel.
        g_window.w.failed++;
        MC2VR_LOG("gun panels: %s hand gun %08X has no muzzle hardpoint (%08X): no panel", kHandName[hand], gun,
                  muzzle);
        p.gun = gun;  // don't retry every frame for this gun
        p.muzzle = 0;
        return false;
    }
    check_model(hand);
    Pose pose{};
    Pose_SetIdentity(&pose, 0);
    math::store3(pose.pos, math::load3(&world_m[12]));
    pose.serial++;
    const uint32_t handle = World_SpawnObject(world, kTemplate[hand], &pose, 0);
    if (handle == 0) {
        g_window.w.failed++;
        p.lost_frame = hooks::frame_count();  // retry after kRespawnFrames
        MC2VR_LOG("gun panels: ERROR spawn of template %08X failed (%s hand, gun %08X; mc2vr.wad stale?)",
                  kTemplate[hand], kHandName[hand], gun);
        return false;
    }
    uint8_t *const so = ComponentStore_FindData(reinterpret_cast<const void *>(g_Store_SceneObject), handle);
    if (so != nullptr) so[kSceneObjectFlags] |= kSceneObjectDynamic;
    if (Object_GetModelHash(handle) != kModelHash[hand])
        MC2VR_LOG("gun panels: ERROR template %08X spawned %08X with model %08X, not %s (%08X)", kTemplate[hand],
                  handle, Object_GetModelHash(handle), kModelName[hand], kModelHash[hand]);
    p.handle = handle;
    p.gun = gun;
    p.muzzle = muzzle;
    p.local = local_pose(local, hand);
    g_window.w.spawns++;
    // The muzzle's axes in weapon space, logged: the pose assumes its +Z is
    // the barrel and weapon +Y is up.
    MC2VR_LOG("gun panels: %s panel %08X (%s) spawned on gun %08X muzzle %08X at (%.3f %.3f %.3f) weapon space, axes "
              "x (%.2f %.2f %.2f) y (%.2f %.2f %.2f) z (%.2f %.2f %.2f) | local (%.3f %.3f %.3f) q (%.3f %.3f %.3f "
              "%.3f) | back %.3f side %.3f up %.3f%s",
              kHandName[hand], handle, kModelName[hand], gun, muzzle, local[12], local[13], local[14], local[0],
              local[1], local[2], local[4], local[5], local[6], local[8], local[9], local[10], p.local.pos[0],
              p.local.pos[1], p.local.pos[2], p.local.quat[0], p.local.quat[1], p.local.quat[2], p.local.quat[3],
              g_back, g_side, g_up, so != nullptr ? "" : " (no SceneObject record)");
    return true;
}

void report()
{
    Window win;
    if (!g_window.take(&win)) return;
    const bool any = g_panel[0].handle != 0 || g_panel[1].handle != 0;
    if (!any && win.attached[0] == 0 && win.attached[1] == 0 && win.spawns == 0 && win.removes == 0 &&
        win.lost == 0 && win.failed == 0) {
        return;
    }
    MC2VR_LOG("gun panels: window attached frames L=%llu R=%llu | spawns %u removes %u lost %u failed %u | now L "
              "%08X on %08X, R %08X on %08X",
              (unsigned long long)win.attached[0], (unsigned long long)win.attached[1], win.spawns, win.removes,
              win.lost, win.failed, g_panel[0].handle, g_panel[0].gun, g_panel[1].handle, g_panel[1].gun);
}

bool parse(const char *value, float lo, float hi, float *out)
{
    char *end = nullptr;
    const double v = strtod(value, &end);
    if (end == value || *end != 0 || !(v >= lo && v <= hi)) return false;
    *out = (float)v;
    return true;
}

} // namespace

void on_frame()
{
    using namespace game;
    report();
    const uint8_t *player = Player_GetByIndex(0);
    const uint32_t human = player != nullptr ? *reinterpret_cast<const uint32_t *>(player + player::kHuman) : 0;
    const bool layers = gui_layers::active();
    for (int hand = 0; hand < kHands; hand++) {
        Panel &p = g_panel[hand];
        // One the engine removed itself (teardown, a load, its parent's removal) is only forgotten.
        if (p.handle != 0 && !alive(p, hand)) {
            g_window.w.lost++;
            MC2VR_LOG("gun panels: %s panel %08X is gone (removed by the engine); forgotten", kHandName[hand],
                      p.handle);
            p = Panel{};
            p.lost_frame = hooks::frame_count();
        }
        const uint32_t gun = layers && human != 0 ? weapons::gun_in_hand(human, hand) : 0;
        const bool want = gun != 0 && !hidden(gun);
        if (!want) {
            if (p.handle != 0) remove(hand, gun == 0 ? (layers ? "gun left the hand" : "layers inactive") : "gun hidden");
            p.gun = 0;
            continue;
        }
        if (p.handle != 0 && gun != p.gun) remove(hand, "another gun in the hand");
        if (p.handle == 0) {
            if (p.gun == gun && p.muzzle == 0) continue;  // this gun has no muzzle
            if (p.lost_frame != 0 && hooks::frame_count() - p.lost_frame < kRespawnFrames) continue;
            if (!spawn(hand, gun)) continue;
        }
        PhysicalLinkRecord rec{};
        rec.parent_hash = p.muzzle;
        rec.child = p.handle;
        rec.local = p.local;
        rec.local.serial = ++p.serial;
        Relation_Set(reinterpret_cast<const void *>(g_Rel_RuntimePhysicalLink), p.gun, p.handle, p.handle, &rec);
        g_window.w.attached[hand]++;
    }
}

bool set_back(const char *value) { return parse(value, -0.3f, 1.0f, &g_back); }
bool set_side(const char *value) { return parse(value, -0.3f, 0.3f, &g_side); }
bool set_up(const char *value) { return parse(value, -0.3f, 0.3f, &g_up); }

void report_window() { g_window.request(); }

} // namespace mc2vr::gun_panels
