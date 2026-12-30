// In-world hand panels — see hand_panels.hpp.

#include "vr/hand_panels.hpp"

#include <cstdint>
#include <cstdlib>

#include "game/animation.hpp"
#include "game/lti.hpp"
#include "game/objects.hpp"
#include "game/player.hpp"
#include "game/weapons.hpp"
#include "hooks/frame_tick.hpp"
#include "log.hpp"
#include "vr/body_slot.hpp"
#include "vr/full_body.hpp"
#include "vr/gui_layers.hpp"
#include "vr/support_slot.hpp"
#include "vr/tracking.hpp"
#include "vr/vec_math.hpp"
#include "vr/weapons.hpp"
#include "window_report.hpp"

namespace mc2vr::hand_panels {

namespace {

using math::Quat;
using math::Vec3;

constexpr int kHands = 2;  // tracking's indices (weapons::kLeftHand, kRightHand)
const char *const kHandName[kHands] = {"left", "right"};

enum class Kind : uint8_t { kNone, kGun, kSecondary, kSupport };

const char *kind_name(Kind k)
{
    switch (k) {
    case Kind::kGun: return "gun";
    case Kind::kSecondary: return "secondary";
    case Kind::kSupport: return "support";
    default: return "none";
    }
}

enum ModelId : int {
    kModelGunLeft = 0,
    kModelGunRight = 1,
    kModelSecondary = 2,
    kModelSupport = 3,
    kModelCount = 4,
};

struct PanelAsset {
    uint32_t template_id;
    const char *model_name;
};

// Our templates under assets/templates/hand_panels/ (from scratch: Name +
// ModelName = the panel model, no physics; keep the ids and model names).
constexpr PanelAsset kAssets[kModelCount] = {
    {0x8000f000u, "mc2vr_gun_panel_left"},
    {0x8000f002u, "mc2vr_gun_panel_right"},
    {0x8000f00fu, "mc2vr_secondary_panel"},
    {0x8000f010u, "mc2vr_support_panel"},
};

constexpr uint32_t kHeadBone = game::bone_name_hash("Bone_Head");
// After the engine removed a wanted panel, wait this many frames before spawning again.
constexpr uint64_t kRespawnFrames = 90;

// conf (hand_panels.hpp), metres (for kGun panels).
float g_back = 0.25f, g_side = 0.07f, g_up = 0.0f;

// Billboard offsets beside kPalm[hand], metres (inward toward centerline, up).
constexpr float kSecondarySideOffset = 0.11f;
constexpr float kSecondaryUpOffset = 0.05f;
constexpr float kSupportSideOffset = 0.15f;
constexpr float kSupportUpOffset = 0.06f;

struct Panel {
    Kind kind = Kind::kNone;
    uint32_t handle = 0;
    uint32_t parent = 0;      // gun handle (kGun) or human handle (kSecondary/kSupport)
    uint32_t hardpoint = 0;   // muzzle hash (kGun) or kPalm[hand] (kSecondary/kSupport)
    uint32_t model_hash = 0;  // expected Object_GetModelHash for alive()
    game::Pose local{};       // panel pose in the parent hardpoint's frame
    uint32_t serial = 0;
    uint32_t failed_gun = 0;  // gun with no muzzle hardpoint (don't retry every frame)
    uint64_t lost_frame = 0;  // the frame the engine's removal was noticed
};
Panel g_panel[kHands];
bool g_model_checked[kModelCount] = {};
uint32_t g_model_hash[kModelCount] = {};

struct Window {
    uint64_t attached[kHands];
    uint32_t spawns, removes, lost, failed;
};
WindowReport<Window> g_window;

int asset_id(Kind kind, int hand)
{
    switch (kind) {
    case Kind::kGun: return hand == weapons::kLeftHand ? kModelGunLeft : kModelGunRight;
    case Kind::kSecondary: return kModelSecondary;
    case Kind::kSupport: return kModelSupport;
    default: return -1;
    }
}

gui_layers::Layer layer_for(Kind kind, int hand)
{
    switch (kind) {
    case Kind::kGun: return hand == weapons::kLeftHand ? gui_layers::kGunLeft : gui_layers::kGunRight;
    case Kind::kSecondary: return gui_layers::kSecondary;
    case Kind::kSupport: return gui_layers::kSupport;
    default: return gui_layers::kNone;
    }
}

bool alive(const Panel &p)
{
    using namespace game;
    return p.handle != 0 && ComponentStore_FindData(reinterpret_cast<const void *>(g_Store_SceneObject), p.handle) &&
           Object_GetModelHash(p.handle) == p.model_hash;
}

void write_link(Panel &p)
{
    using namespace game;
    PhysicalLinkRecord rec{};
    rec.parent_hash = p.hardpoint;
    rec.child = p.handle;
    rec.local = p.local;
    rec.local.serial = ++p.serial;
    Relation_Set(reinterpret_cast<const void *>(g_Rel_RuntimePhysicalLink), p.parent, p.handle, p.handle, &rec);
}

void remove(int hand, const char *why)
{
    using namespace game;
    Panel &p = g_panel[hand];
    if (alive(p)) {
        PhysicalLink_DetachChild(p.handle);
        Object_DestroyPickup(p.handle);
        g_window.w.removes++;
        MC2VR_LOG("hand panels: %s %s panel %08X removed from %08X (%s)", kHandName[hand], kind_name(p.kind),
                  p.handle, p.parent, why);
    }
    const uint64_t lost = p.lost_frame;
    p = Panel{};
    p.lost_frame = lost;
}

bool hidden(uint32_t obj)
{
    const uint8_t *rec = game::Object_GetSceneInstance(obj);
    return rec != nullptr && (*reinterpret_cast<const uint16_t *>(rec + game::kInstanceFlags) & 1) != 0;
}

// The model must be in a mounted package (ours: mc2vr.wad); no degraded mode.
uint32_t check_model(int id)
{
    using namespace game;
    if (g_model_checked[id]) return g_model_hash[id];
    const uint32_t hash = Lti_LazyNameHash(kAssets[id].model_name);
    const uint32_t key[2] = {hash, kResourceTypeModel};
    const uint32_t state = ResourcePackages_GetAssetState(g_ResourcePackages::get(), key, 3);
    if (state == kAssetInNoPackage) {
        fatal("hand panels: model %s (%08X) is in no mounted package: mc2vr.wad missing or stale (build the "
              "mc2vr_wad target; launch.sh deploys it)",
              kAssets[id].model_name, hash);
    }
    g_model_hash[id] = hash;
    g_model_checked[id] = true;
    return hash;
}

// The gun panel's pose in the muzzle hardpoint's frame. muzzle: the hardpoint's
// matrix in weapon space (row vectors: rows 0-2 its axes, row 3 its origin).
// Weapon space is right-handed: barrel = the muzzle's +Z (Pose_Forward, the
// shot axis), up = weapon +Y made square to it, left = up x barrel (weapon +X
// for a level muzzle).
game::Pose gun_local_pose(const float muzzle[16], int hand)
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

// Computes the head-facing billboard pose beside kPalm[hand] in palm local space
// (and optionally outputs the world position & rotation for initial spawn).
// Basis convention (matching gun_panel.blend and quat_from_basis):
//   +X = viewer's right (world_up x +Z), +Y = up (+Z x +X), +Z = front facing viewer.
bool billboard_local_pose(uint32_t human, int hand, Kind kind, const float palm_m[16], game::Pose *out_local,
                          Vec3 *out_world_pos = nullptr, Quat *out_world_q = nullptr)
{
    using namespace game;
    const Vec3 palm_pos = math::load3(&palm_m[12]);

    // Eye / head world position: from StageFrame when tracked, else Bone_Head.
    Vec3 head_pos{};
    full_body::StageFrame sf;
    if (full_body::stage_frame(&sf) && (sf.head.flags & tracking::kPosValid) &&
        (sf.grip[hand].flags & tracking::kPosValid)) {
        head_pos = palm_pos + math::rotate(sf.stage_to_world, sf.head.pos - sf.grip[hand].pos) * sf.scale;
    } else {
        alignas(16) float head_m[16];
        if (Object_GetHardpointWorldMatrix(human, kHeadBone, head_m) < 1) return false;
        head_pos = math::load3(&head_m[12]);
    }

    // Viewer-aligned frame at the palm: +view_dir toward eye, +px viewer's right, +py up.
    Vec3 view_dir;
    if (!math::normalize(head_pos - palm_pos, &view_dir, 1e-4f)) return false;
    Vec3 px;
    if (!math::normalize(math::cross(Vec3{0.0f, 1.0f, 0.0f}, view_dir), &px, 1e-3f)) {
        if (!math::normalize(math::cross(Vec3{0.0f, 0.0f, 1.0f}, view_dir), &px, 1e-3f)) {
            px = Vec3{1.0f, 0.0f, 0.0f};
        }
    }
    const Vec3 py = math::cross(view_dir, px);

    // Offset inward toward the centerline and slightly up.
    const Vec3 inward = (hand == weapons::kRightHand) ? -px : px;
    const float side_off = (kind == Kind::kSupport) ? kSupportSideOffset : kSecondarySideOffset;
    const float up_off = (kind == Kind::kSupport) ? kSupportUpOffset : kSecondaryUpOffset;
    const Vec3 panel_pos = palm_pos + inward * side_off + py * up_off;

    // Orientation aimed directly at head_pos from panel_pos.
    Vec3 pz;
    if (!math::normalize(head_pos - panel_pos, &pz, 1e-4f)) pz = view_dir;
    Vec3 rx;
    if (!math::normalize(math::cross(Vec3{0.0f, 1.0f, 0.0f}, pz), &rx, 1e-3f)) {
        if (!math::normalize(math::cross(Vec3{0.0f, 0.0f, 1.0f}, pz), &rx, 1e-3f)) {
            rx = Vec3{1.0f, 0.0f, 0.0f};
        }
    }
    const Vec3 ry = math::cross(pz, rx);
    const Quat panel_q = math::normalized(math::quat_from_basis(rx, ry, pz));

    // Convert into kPalm[hand] local space via orthonormalized palm rows.
    Vec3 pmx = math::load3(&palm_m[0]);
    Vec3 pmy = math::load3(&palm_m[4]);
    if (!math::normalize(pmx, &pmx, 1e-4f)) return false;
    if (!math::normalize(math::reject(pmy, pmx), &pmy, 1e-4f)) return false;
    const Vec3 pmz = math::cross(pmx, pmy);
    const Quat palm_q = math::normalized(math::quat_from_basis(pmx, pmy, pmz));
    const Quat inv_palm = math::conj(palm_q);
    const Quat local_q = math::normalized(inv_palm * panel_q);

    game::Pose local{};
    math::store3(local.pos, math::rotate(inv_palm, panel_pos - palm_pos));
    local.quat[0] = local_q.x;
    local.quat[1] = local_q.y;
    local.quat[2] = local_q.z;
    local.quat[3] = local_q.w;
    *out_local = local;
    if (out_world_pos != nullptr) *out_world_pos = panel_pos;
    if (out_world_q != nullptr) *out_world_q = panel_q;
    return true;
}

// Spawn a gun panel attached to the gun's muzzle hardpoint.
bool spawn_gun(int hand, uint32_t gun)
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
        g_window.w.failed++;
        MC2VR_LOG("hand panels: %s hand gun %08X has no muzzle hardpoint (%08X): no panel", kHandName[hand], gun,
                  muzzle);
        p.failed_gun = gun;  // don't retry every frame for this gun
        return false;
    }
    const int id = asset_id(Kind::kGun, hand);
    const uint32_t model_hash = check_model(id);
    Pose pose{};
    Pose_SetIdentity(&pose, 0);
    math::store3(pose.pos, math::load3(&world_m[12]));
    pose.serial++;
    const uint32_t handle = World_SpawnObject(world, kAssets[id].template_id, &pose, 0);
    if (handle == 0) {
        g_window.w.failed++;
        p.lost_frame = hooks::frame_count();  // retry after kRespawnFrames
        MC2VR_LOG("hand panels: ERROR spawn of template %08X failed (%s gun, gun %08X; mc2vr.wad stale?)",
                  kAssets[id].template_id, kHandName[hand], gun);
        return false;
    }
    uint8_t *const so = ComponentStore_FindData(reinterpret_cast<const void *>(g_Store_SceneObject), handle);
    if (so != nullptr) so[kSceneObjectFlags] |= kSceneObjectDynamic;
    if (Object_GetModelHash(handle) != model_hash) {
        MC2VR_LOG("hand panels: ERROR template %08X spawned %08X with model %08X, not %s (%08X)",
                  kAssets[id].template_id, handle, Object_GetModelHash(handle), kAssets[id].model_name, model_hash);
    }
    p.kind = Kind::kGun;
    p.handle = handle;
    p.parent = gun;
    p.hardpoint = muzzle;
    p.model_hash = model_hash;
    p.local = gun_local_pose(local, hand);
    p.failed_gun = 0;
    g_window.w.spawns++;
    MC2VR_LOG("hand panels: %s gun panel %08X (%s) spawned on gun %08X muzzle %08X at (%.3f %.3f %.3f) weapon space, "
              "local (%.3f %.3f %.3f) q (%.3f %.3f %.3f %.3f) | back %.3f side %.3f up %.3f%s",
              kHandName[hand], handle, kAssets[id].model_name, gun, muzzle, local[12], local[13], local[14],
              p.local.pos[0], p.local.pos[1], p.local.pos[2], p.local.quat[0], p.local.quat[1], p.local.quat[2],
              p.local.quat[3], g_back, g_side, g_up, so != nullptr ? "" : " (no SceneObject record)");
    return true;
}

// Spawn a secondary or support billboard panel attached to kPalm[hand].
bool spawn_hand_panel(int hand, uint32_t human, Kind kind)
{
    using namespace game;
    Panel &p = g_panel[hand];
    void *const world = g_World::get();
    if (world == nullptr) return false;
    const uint32_t palm = body_slot::kPalm[hand];
    alignas(16) float palm_m[16];
    if (Object_GetHardpointWorldMatrix(human, palm, palm_m) < 1) return false;

    const int id = asset_id(kind, hand);
    const uint32_t model_hash = check_model(id);

    game::Pose local{};
    Vec3 world_pos = math::load3(&palm_m[12]);
    Quat world_q{};
    const bool have_billboard = billboard_local_pose(human, hand, kind, palm_m, &local, &world_pos, &world_q);
    if (!have_billboard) {
        Pose_SetIdentity(&local, 0);
    }

    Pose spawn_pose{};
    Pose_SetIdentity(&spawn_pose, 0);
    math::store3(spawn_pose.pos, world_pos);
    spawn_pose.quat[0] = world_q.x;
    spawn_pose.quat[1] = world_q.y;
    spawn_pose.quat[2] = world_q.z;
    spawn_pose.quat[3] = world_q.w;
    spawn_pose.serial++;
    const uint32_t handle = World_SpawnObject(world, kAssets[id].template_id, &spawn_pose, 0);
    if (handle == 0) {
        g_window.w.failed++;
        p.lost_frame = hooks::frame_count();  // retry after kRespawnFrames
        MC2VR_LOG("hand panels: ERROR spawn of template %08X failed (%s %s, human %08X; mc2vr.wad stale?)",
                  kAssets[id].template_id, kHandName[hand], kind_name(kind), human);
        return false;
    }
    uint8_t *const so = ComponentStore_FindData(reinterpret_cast<const void *>(g_Store_SceneObject), handle);
    if (so != nullptr) so[kSceneObjectFlags] |= kSceneObjectDynamic;
    if (Object_GetModelHash(handle) != model_hash) {
        MC2VR_LOG("hand panels: ERROR template %08X spawned %08X with model %08X, not %s (%08X)",
                  kAssets[id].template_id, handle, Object_GetModelHash(handle), kAssets[id].model_name, model_hash);
    }
    p.kind = kind;
    p.handle = handle;
    p.parent = human;
    p.hardpoint = palm;
    p.model_hash = model_hash;
    p.local = local;
    p.failed_gun = 0;
    // Write an initial RuntimePhysicalLink immediately so the panel never flashes at origin.
    write_link(p);
    g_window.w.spawns++;
    MC2VR_LOG("hand panels: %s %s panel %08X (%s) spawned on human %08X palm %08X | local (%.3f %.3f %.3f) q (%.3f "
              "%.3f %.3f %.3f)%s",
              kHandName[hand], kind_name(kind), handle, kAssets[id].model_name, human, palm, p.local.pos[0],
              p.local.pos[1], p.local.pos[2], p.local.quat[0], p.local.quat[1], p.local.quat[2], p.local.quat[3],
              so != nullptr ? "" : " (no SceneObject record)");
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
    MC2VR_LOG("hand panels: window attached frames L=%llu R=%llu | spawns %u removes %u lost %u failed %u | now L %s "
              "%08X on %08X, R %s %08X on %08X",
              (unsigned long long)win.attached[0], (unsigned long long)win.attached[1], win.spawns, win.removes,
              win.lost, win.failed, kind_name(g_panel[0].kind), g_panel[0].handle, g_panel[0].parent,
              kind_name(g_panel[1].kind), g_panel[1].handle, g_panel[1].parent);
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
    const int sup_hand = support_slot::held_hand();
    const bool sup_cooking = support_slot::has_live_projectile();

    for (int hand = 0; hand < kHands; hand++) {
        Panel &p = g_panel[hand];
        // One the engine removed itself (teardown, a load, its parent's removal) is only forgotten.
        if (p.handle != 0 && !alive(p)) {
            g_window.w.lost++;
            MC2VR_LOG("hand panels: %s %s panel %08X is gone (removed by the engine); forgotten", kHandName[hand],
                      kind_name(p.kind), p.handle);
            p = Panel{};
            p.lost_frame = hooks::frame_count();
        }

        Kind want_kind = Kind::kNone;
        uint32_t want_parent = 0;
        const char *none_why = !layers ? "layers inactive" : human == 0 ? "no player" : "item left the hand";

        if (layers && human != 0) {
            const uint32_t gun = weapons::gun_in_hand(human, hand);
            const weapons::Held held = weapons::held(human, hand);
            if (gun != 0 && !hidden(gun)) {
                want_kind = Kind::kGun;
                want_parent = gun;
            } else if (held.source == weapons::Source::kSecondary && held.projectile == 0) {
                want_kind = Kind::kSecondary;
                want_parent = human;
            } else if (sup_hand == hand && !sup_cooking) {
                want_kind = Kind::kSupport;
                want_parent = human;
            } else if (gun != 0) {
                none_why = "gun hidden";
            } else if (held.source == weapons::Source::kSecondary && held.projectile != 0) {
                none_why = "cooking projectile";
            } else if (sup_hand == hand && sup_cooking) {
                none_why = "cooking projectile";
            }
        }

        if (want_kind == Kind::kNone) {
            if (p.handle != 0) remove(hand, none_why);
            p.failed_gun = 0;
            continue;
        }
        if (p.handle != 0 && (p.kind != want_kind || p.parent != want_parent)) {
            const char *why = p.kind != want_kind   ? "panel kind changed"
                              : p.kind == Kind::kGun ? "another gun in the hand"
                                                     : "parent changed";
            remove(hand, why);
        }
        if (p.handle == 0) {
            if (want_kind == Kind::kGun && p.failed_gun == want_parent) continue;  // this gun has no muzzle
            if (p.lost_frame != 0 && hooks::frame_count() - p.lost_frame < kRespawnFrames) continue;
            const bool spawned = want_kind == Kind::kGun ? spawn_gun(hand, want_parent)
                                                         : spawn_hand_panel(hand, want_parent, want_kind);
            if (!spawned) continue;
        }
        if (p.kind == Kind::kGun) {
            write_link(p);
            g_window.w.attached[hand]++;
        }
    }

    uint32_t wanted_mask = 0;
    for (int hand = 0; hand < kHands; hand++) {
        const Panel &p = g_panel[hand];
        if (p.handle != 0) {
            const gui_layers::Layer layer = layer_for(p.kind, hand);
            if (layer != gui_layers::kNone) {
                wanted_mask |= (1u << static_cast<uint32_t>(layer));
            }
        }
    }
    gui_layers::set_wanted_mask(wanted_mask);
}

void on_before_attachments()
{
    using namespace game;
    for (int hand = 0; hand < kHands; hand++) {
        Panel &p = g_panel[hand];
        if (p.handle == 0 || (p.kind != Kind::kSecondary && p.kind != Kind::kSupport)) continue;
        if (!alive(p)) continue;
        alignas(16) float palm_m[16];
        if (Object_GetHardpointWorldMatrix(p.parent, p.hardpoint, palm_m) < 1) continue;
        game::Pose local{};
        if (!billboard_local_pose(p.parent, hand, p.kind, palm_m, &local)) continue;
        p.local = local;
        write_link(p);
        g_window.w.attached[hand]++;
    }
}

bool set_back(const char *value) { return parse(value, -0.3f, 1.0f, &g_back); }
bool set_side(const char *value) { return parse(value, -0.3f, 0.3f, &g_side); }
bool set_up(const char *value) { return parse(value, -0.3f, 0.3f, &g_up); }

void report_window() { g_window.request(); }

} // namespace mc2vr::hand_panels
