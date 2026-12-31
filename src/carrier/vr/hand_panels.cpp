// In-world hand panels — see hand_panels.hpp.

#include "vr/hand_panels.hpp"

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>

#include "game/animation.hpp"
#include "game/player.hpp"
#include "game/weapons.hpp"
#include "log.hpp"
#include "vr/body_slot.hpp"
#include "vr/full_body.hpp"
#include "vr/gui_layers.hpp"
#include "vr/satellite_designator.hpp"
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

constexpr uint32_t kHeadBone = game::bone_name_hash("Bone_Head");

// conf (hand_panels.hpp), metres (for kGun panels).
float g_back = 0.25f, g_side = 0.07f, g_up = 0.0f;

// Quad half-extents, metres (8x4 cm for gun & secondary, 16x8 cm for support).
constexpr float kGunHalfW = 0.04f;
constexpr float kGunHalfH = 0.02f;
constexpr float kSecondaryHalfW = 0.04f;
constexpr float kSecondaryHalfH = 0.02f;
constexpr float kSupportHalfW = 0.08f;
constexpr float kSupportHalfH = 0.04f;

// Billboard offsets beside kPalm[hand], metres (inward toward centerline, up).
constexpr float kSecondarySideOffset = 0.11f;
constexpr float kSecondaryUpOffset = 0.05f;
constexpr float kSupportSideOffset = 0.15f;
constexpr float kSupportUpOffset = 0.06f;

struct Wanted {
    Kind kind = Kind::kNone;
    uint32_t human = 0;
    uint32_t parent = 0;      // gun handle (kGun) or human handle (kSecondary/kSupport)
    uint32_t failed_gun = 0;  // gun with no muzzle hardpoint (log once, skip until gun changes)
};
Wanted g_want[kHands];

// Single writer (update thread), any reader (render thread): seqlock.
std::atomic<uint32_t> g_seq{0};
Snapshot g_snap{};

struct Window {
    uint64_t active[kHands];
    uint32_t fallback_gun;
    uint32_t failed;
};
WindowReport<Window> g_window;

gui_layers::Layer layer_for(Kind kind, int hand)
{
    switch (kind) {
    case Kind::kGun: return hand == weapons::kLeftHand ? gui_layers::kGunLeft : gui_layers::kGunRight;
    case Kind::kSecondary: return gui_layers::kSecondary;
    case Kind::kSupport: return gui_layers::kSupport;
    default: return gui_layers::kNone;
    }
}

bool hidden(uint32_t obj)
{
    const uint8_t *rec = game::Object_GetSceneInstance(obj);
    return rec != nullptr && (*reinterpret_cast<const uint16_t *>(rec + game::kInstanceFlags) & 1) != 0;
}

void publish(const Snapshot &s)
{
    const uint32_t seq = g_seq.load(std::memory_order_relaxed);
    g_seq.store(seq + 1, std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_release);
    std::memcpy(&g_snap, &s, sizeof(Snapshot));
    g_seq.store(seq + 2, std::memory_order_release);
}

// Compute this frame's exact zero-lag world-space quad for a held gun panel.
// Composes palm_world * link->local * muzzle_local so it tracks this frame's
// full_body::on_pose palm bones even before AttachSys updates gun's world pose.
// Weapon space is right-handed: barrel = muzzle +Z, up = weapon +Y made square
// to barrel, left = up x barrel. Quad front = cross(right, up) = -barrel
// (facing back along the barrel toward the shooter).
bool compute_gun_quad(uint32_t human, int hand, uint32_t gun, WorldQuad *out)
{
    using namespace game;
    const uint8_t *wc = ComponentStore_FindData(reinterpret_cast<const void *>(g_Store_WeaponComponent), gun);
    const uint32_t muzzle = wc != nullptr ? *reinterpret_cast<const uint32_t *>(wc + weapon_component::kMuzzleHash) : 0;
    alignas(16) float muzzle_local[16];
    if (muzzle == 0 || Object_GetHardpointLocalMatrix(muzzle, gun, muzzle_local) == 0) {
        if (g_want[hand].failed_gun != gun) {
            g_want[hand].failed_gun = gun;
            g_window.w.failed++;
            MC2VR_LOG("hand panels: %s hand gun %08X has no muzzle hardpoint (%08X): no panel", kHandName[hand], gun,
                      muzzle);
        }
        return false;
    }

    // Proven barrel-relative panel geometry in weapon space.
    Vec3 my = math::load3(&muzzle_local[4]);
    Vec3 barrel = math::load3(&muzzle_local[8]);
    if (!math::normalize(barrel, &barrel, 1e-4f)) return false;
    if (!math::normalize(my, &my, 1e-4f)) my = Vec3{0.0f, 1.0f, 0.0f};
    Vec3 up_w;
    if (!math::normalize(math::reject(Vec3{0.0f, 1.0f, 0.0f}, barrel), &up_w, 1e-3f)) up_w = my;
    const Vec3 left_w = math::cross(up_w, barrel);
    // Toward the body: left of a right-hand gun, right of a left-hand gun.
    const Vec3 side_w = hand == weapons::kRightHand ? left_w : -left_w;
    const Vec3 origin_w = math::load3(&muzzle_local[12]);
    const Vec3 pos_w = origin_w - barrel * g_back + side_w * g_side + up_w * g_up;
    const Vec3 right_w = -left_w;  // viewer's right; cross(right_w, up_w) = -barrel (toward shooter)

    // Primary path: compose THIS frame's palm_world with RuntimePhysicalLink->local.
    const auto *link = static_cast<const PhysicalLinkRecord *>(
        Relation_FindRecord(reinterpret_cast<const void *>(g_Rel_RuntimePhysicalLink), gun, human));
    alignas(16) float palm_m[16];
    const uint32_t parent_hp = (link != nullptr && link->parent_hash != 0) ? link->parent_hash : body_slot::kPalm[hand];
    if (link != nullptr && Object_GetHardpointWorldMatrix(human, parent_hp, palm_m) >= 1) {
        Vec3 pmx = math::load3(&palm_m[0]);
        Vec3 pmy = math::load3(&palm_m[4]);
        if (math::normalize(pmx, &pmx, 1e-4f) && math::normalize(math::reject(pmy, pmx), &pmy, 1e-4f)) {
            const Vec3 pmz = math::cross(pmx, pmy);
            const Quat palm_q = math::normalized(math::quat_from_basis(pmx, pmy, pmz));
            const Vec3 palm_pos = math::load3(&palm_m[12]);
            const Quat gun_local_q = math::normalized(
                {link->local.quat[0], link->local.quat[1], link->local.quat[2], link->local.quat[3]});
            const Vec3 gun_pos = palm_pos + math::rotate(palm_q, math::load3(link->local.pos));
            const Quat gun_q = math::normalized(palm_q * gun_local_q);

            out->layer = layer_for(Kind::kGun, hand);
            out->center = gun_pos + math::rotate(gun_q, pos_w);
            out->right = math::rotate(gun_q, right_w);
            out->up = math::rotate(gun_q, up_w);
            out->half_w = kGunHalfW;
            out->half_h = kGunHalfH;
            out->one_sided = true;
            return true;
        }
    }

    // Fallback when no RuntimePhysicalLink is found: read muzzle world matrix directly.
    alignas(16) float world_m[16];
    if (Object_GetHardpointWorldMatrix(gun, muzzle, world_m) < 1) return false;
    Vec3 wm_y = math::load3(&world_m[4]);
    Vec3 wm_z = math::load3(&world_m[8]);
    if (!math::normalize(wm_z, &wm_z, 1e-4f)) return false;
    if (!math::normalize(math::reject(wm_y, wm_z), &wm_y, 1e-4f)) return false;
    const Vec3 wm_left = math::cross(wm_y, wm_z);
    const Vec3 wm_side = hand == weapons::kRightHand ? wm_left : -wm_left;
    const Vec3 wm_origin = math::load3(&world_m[12]);

    g_window.w.fallback_gun++;
    out->layer = layer_for(Kind::kGun, hand);
    out->center = wm_origin - wm_z * g_back + wm_side * g_side + wm_y * g_up;
    out->right = -wm_left;
    out->up = wm_y;
    out->half_w = kGunHalfW;
    out->half_h = kGunHalfH;
    out->one_sided = true;
    return true;
}

// Compute this frame's head-facing world-space billboard quad beside kPalm[hand].
// Basis: right = viewer's right (world_up x pz), up = pz x right,
// front = cross(right, up) = pz (toward head_pos).
bool compute_billboard_quad(uint32_t human, int hand, Kind kind, const float palm_m[16], WorldQuad *out)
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

    out->layer = layer_for(kind, hand);
    out->center = panel_pos;
    out->right = rx;
    out->up = ry;
    out->half_w = (kind == Kind::kSupport) ? kSupportHalfW : kSecondaryHalfW;
    out->half_h = (kind == Kind::kSupport) ? kSupportHalfH : kSecondaryHalfH;
    out->one_sided = true;
    return true;
}

void report()
{
    Window win;
    if (!g_window.take(&win)) return;
    const bool any = g_want[0].kind != Kind::kNone || g_want[1].kind != Kind::kNone;
    if (!any && win.active[0] == 0 && win.active[1] == 0 && win.fallback_gun == 0 && win.failed == 0) {
        return;
    }
    MC2VR_LOG("hand panels: window active frames L=%llu R=%llu | gunFallback=%u failed=%u | now L %s (%08X), R %s "
              "(%08X)",
              (unsigned long long)win.active[0], (unsigned long long)win.active[1], win.fallback_gun, win.failed,
              kind_name(g_want[0].kind), g_want[0].parent, kind_name(g_want[1].kind), g_want[1].parent);
}

bool parse(const char *value, float lo, float hi, float *out)
{
    char *end = nullptr;
    const double v = strtod(value, &end);
    if (end == value || *end != 0 || !(v >= lo && v <= hi)) return false;
    *out = (float)v;
    return true;
}

}  // namespace

void on_frame()
{
    using namespace game;
    report();
    const uint8_t *player = Player_GetByIndex(0);
    const uint32_t human = player != nullptr ? *reinterpret_cast<const uint32_t *>(player + player::kHuman) : 0;
    const bool layers = gui_layers::active();
    const int sup_hand = support_slot::held_hand();
    const bool sup_cooking = support_slot::has_live_projectile();
    const bool sat_active = satellite_designator::active();

    uint32_t wanted_mask = 0;
    for (int hand = 0; hand < kHands; hand++) {
        Kind want_kind = Kind::kNone;
        uint32_t want_parent = 0;

        if (layers && human != 0) {
            const uint32_t gun = weapons::gun_in_hand(human, hand);
            const weapons::Held held = weapons::held(human, hand);
            if (gun != 0 && !hidden(gun)) {
                want_kind = Kind::kGun;
                want_parent = gun;
            } else if (held.source == weapons::Source::kSecondary && held.projectile == 0) {
                want_kind = Kind::kSecondary;
                want_parent = human;
            } else if (sup_hand == hand && !sup_cooking && !sat_active) {
                want_kind = Kind::kSupport;
                want_parent = human;
            }
        }

        Wanted &w = g_want[hand];
        if (want_kind != Kind::kGun || want_parent != w.failed_gun) {
            w.failed_gun = 0;
        }
        w.kind = want_kind;
        w.human = human;
        w.parent = want_parent;

        if (want_kind != Kind::kNone && !(want_kind == Kind::kGun && want_parent == w.failed_gun)) {
            const gui_layers::Layer layer = layer_for(want_kind, hand);
            if (layer != gui_layers::kNone) {
                wanted_mask |= (1u << static_cast<uint32_t>(layer));
            }
        }
    }

    constexpr gui_layers::Layer kHandPanelLayers[] = {
        gui_layers::kGunLeft,
        gui_layers::kGunRight,
        gui_layers::kSecondary,
        gui_layers::kSupport,
    };
    for (gui_layers::Layer layer : kHandPanelLayers) {
        gui_layers::set_layer_wanted(layer, (wanted_mask & (1u << static_cast<uint32_t>(layer))) != 0);
    }
    if (wanted_mask == 0) {
        publish(Snapshot{});
    }
}

void on_before_attachments()
{
    using namespace game;
    Snapshot snap{};
    for (int hand = 0; hand < kHands; hand++) {
        const Wanted &w = g_want[hand];
        if (w.kind == Kind::kNone || w.human == 0) continue;

        WorldQuad q{};
        bool ok = false;
        if (w.kind == Kind::kGun) {
            if (w.parent == 0 || w.parent == w.failed_gun) continue;
            ok = compute_gun_quad(w.human, hand, w.parent, &q);
        } else {
            alignas(16) float palm_m[16];
            if (Object_GetHardpointWorldMatrix(w.human, body_slot::kPalm[hand], palm_m) >= 1) {
                ok = compute_billboard_quad(w.human, hand, w.kind, palm_m, &q);
            }
        }
        if (ok && snap.count < kMaxQuads) {
            snap.quads[snap.count++] = q;
            g_window.w.active[hand]++;
        }
    }
    publish(snap);
}

bool latest(Snapshot *out)
{
    if (out == nullptr) return false;
    for (int attempt = 0; attempt < 4; attempt++) {
        const uint32_t s0 = g_seq.load(std::memory_order_acquire);
        if (s0 == 0 || (s0 & 1u) != 0) continue;
        Snapshot tmp{};
        std::memcpy(&tmp, &g_snap, sizeof(Snapshot));
        std::atomic_thread_fence(std::memory_order_acquire);
        if (g_seq.load(std::memory_order_relaxed) == s0) {
            if (tmp.count < 0) tmp.count = 0;
            if (tmp.count > kMaxQuads) tmp.count = kMaxQuads;
            *out = tmp;
            return true;
        }
    }
    out->count = 0;
    return false;
}

bool set_back(const char *value) { return parse(value, -0.3f, 1.0f, &g_back); }
bool set_side(const char *value) { return parse(value, -0.3f, 0.3f, &g_side); }
bool set_up(const char *value) { return parse(value, -0.3f, 0.3f, &g_up); }

void report_window() { g_window.request(); }

}  // namespace mc2vr::hand_panels
