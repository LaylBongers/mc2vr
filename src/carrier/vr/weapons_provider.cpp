// VR weapons, the interaction provider — see weapons.hpp (interaction_provider)
// and docs/weapons.md: the hands' weapon interactions on the VR interaction
// core (vr/interaction.hpp). What a hand can grab (the other hand's gun as
// its support, a slot's gun from its shoulder zone, a ground gun), what each
// release does (ammo add, stow, drop), the hands it suspends, and each hand's
// fire on its gun. The engine calls are weapons.cpp's (vr/weapons_engine.hpp).

#include <cstdio>

#include "debug/weapon_nodes.hpp"
#include "game/animation.hpp"
#include "game/player.hpp"
#include "game/weapons.hpp"
#include "log.hpp"
#include "vr/body_zones.hpp"
#include "vr/interaction.hpp"
#include "vr/interaction_game.hpp"
#include "vr/support_grip.hpp"
#include "vr/vec_math.hpp"
#include "vr/weapons.hpp"
#include "vr/weapons_engine.hpp"

namespace mc2vr::weapons {

namespace {

using namespace game;
using namespace engine;
using math::Quat;
using math::Vec3;

constexpr float kReach = 0.30f;  // m from the palm hardpoint to a gun's origin (its grip); doubled 2026-12-22 (comfort)
constexpr int kMaxNearby = 32;

// The interactions this provider publishes and holds. Priorities: a hand at
// the other hand's barrel means the gun in front of it (support), then a slot
// draw, then the nearest ground gun.
enum Kind : uint16_t {
    kHeldGun = 1,  // hold: a VR slot gun in the hand
    kSupport,      // hold / interactable: the other hand's gun, gripped as its support hand
    kGroundGun,    // interactable: an unowned gun within reach (grab)
    kSlotGun,      // interactable: the gun in the slot whose zone the hand is in (draw)
    kStow,         // prompt: releasing stows into the zone's slot
    kAmmo,         // prompt: releasing adds the ammo to a same-type slotted gun
};
constexpr int kPrioritySupport = 30, kPrioritySlot = 20, kPriorityGround = 10;

// ---- two-handed grip (docs/weapons.md "Two-handed grip") -----------------------
// Where a support hand grips the other hand's gun: vr/support_grip.hpp (none
// for a one-handed class, else an off-hand point, else the barrel segment).
//
// The gun's class (Equipment +0x04): Lti_LazyNameHash of a category word.
// support_grip::kOneHandedClasses hashed once; and the words known or guessed,
// to name a class in the log (unknown ones are logged as hex).
struct ClassHashes {
    uint32_t h[sizeof support_grip::kOneHandedClasses / sizeof support_grip::kOneHandedClasses[0]];
    ClassHashes()
    {
        for (size_t i = 0; i < sizeof h / sizeof h[0]; i++) h[i] = bone_name_hash(support_grip::kOneHandedClasses[i]);
    }
};
const ClassHashes kOneHandedHashes;
constexpr const char *kClassWords[] = {
    "rifle", "rocket", "pistol", "smg", "shotgun", "sniper",
    "machinegun", "mg", "grenadelauncher", "launcher", "submachinegun", "handgun",
};

bool one_handed_class(uint32_t cls)
{
    for (const uint32_t h : kOneHandedHashes.h) {
        if (cls == h) return true;
    }
    return false;
}

// The class word, or its hash in hex (buf) when unknown.
const char *class_name(uint32_t cls, char *buf, size_t n)
{
    for (const char *word : kClassWords) {
        if (bone_name_hash(word) == cls) return word;
    }
    snprintf(buf, n, "unknown %08X", cls);
    return buf;
}

// The gun's off-hand point, by its hardpoint hash: the Equipment's Offhand
// Local (+0x14; 0 on every gun seen so far), else the first of these node
// names / hashes that resolves on the gun (Object_GetHardpointLocalMatrix).
// No constant off-hand hash exists in the code (the stock left hand follows
// its animated offset from the right hand, the "Hand Fixup" node,
// docs/reverse_engineering/weapon_attachment.md), so these are candidates:
// add the node debug_weapon_nodes reports at the foregrip as
// {"<label>", 0x<hash>}.
struct OffhandNode {
    const char *name;
    uint32_t hash;  // 0 = bone_name_hash(name)
};
constexpr OffhandNode kOffhandNodes[] = {
    {"Offhand", 0},          {"Hardpoint_Offhand", 0}, {"HP_Offhand", 0},  {"OffhandGrip", 0},
    {"Offhand_Grip", 0},     {"Foregrip", 0},          {"HP_Foregrip", 0}, {"Hardpoint_Foregrip", 0},
    {"Bone_Foregrip", 0},    {"LeftHand", 0},          {"Left_Hand", 0},   {"HP_LeftHand", 0},
    {"Hardpoint_LeftHand", 0}, {"SupportHand", 0},
};
// The support grip held: the support hand, the gun (in the other hand), the
// grab point (weapon space; fixed along the segment while held).
struct Support {
    bool on;
    int hand;
    uint32_t gun;
    Vec3 grab;
    unsigned long long since;
};
Support g_support{};

// The gun's support geometry (vr/support_grip.hpp), cached for the last few
// guns; logged once per gun template.
const support_grip::Geometry &support_geometry(uint32_t gun)
{
    struct Entry {
        uint32_t gun;
        support_grip::Geometry g;
    };
    static Entry cache[4];
    static int next = 0;
    static uint32_t logged[32];
    static int n_logged = 0;
    for (const Entry &e : cache) {
        if (e.gun == gun) return e.g;
    }
    Vec3 point{}, muzzle{};
    const char *source = nullptr;
    const uint32_t point_hash = offhand_point(gun, &point.x, &source);
    const uint8_t *wc = find(g_Store_WeaponComponent, gun);
    const uint32_t muzzle_hash = wc != nullptr ? u32(wc, weapon_component::kMuzzleHash) : 0;
    const bool has_muzzle = hardpoint_local(gun, muzzle_hash, &muzzle);
    const uint8_t *eq = find(g_Store_Equipment, gun);
    const uint32_t cls = eq != nullptr ? u32(eq, equipment::kClass) : 0;
    const bool one_handed = one_handed_class(cls);
    Entry &e = cache[next];
    next = (next + 1) % 4;
    e = {gun, support_grip::classify(one_handed, point_hash != 0, point, has_muzzle, muzzle)};

    const uint32_t tmpl = gun_template(gun);
    bool seen = false;
    for (int i = 0; i < n_logged && !seen; i++) seen = logged[i] == tmpl;
    if (!seen) {
        if (n_logged < 32) logged[n_logged++] = tmpl;
        char pt[96] = "none";
        if (point_hash != 0)
            snprintf(pt, sizeof(pt), "%08X (%s) (%.3f %.3f %.3f)", point_hash, source, point.x, point.y, point.z);
        char hex[24];
        MC2VR_LOG("weapons: support grip of %08X (template %08X): class %s (%08X)%s: %s%s | off-hand point %s | muzzle "
                  "%08X%s (%.3f %.3f %.3f) %.3f m",
                  gun, tmpl, class_name(cls, hex, sizeof hex), cls, one_handed ? ", one-handed" : "",
                  support_grip::kind_name(e.g.kind), e.g.kind == support_grip::Kind::kNone ? ": no two-handed grip" : "",
                  pt, muzzle_hash, has_muzzle ? "" : " (unresolved)", muzzle.x, muzzle.y, muzzle.z,
                  math::length(muzzle));
    }
    return e.g;
}

// ---- the hands ------------------------------------------------------------------

// A hand this frame (body_zones) and the slot whose shoulder zone it is in.
struct HandView {
    body_zones::HandView v;
    int zone;  // the slot (1 right shoulder, 2 left shoulder), 0 = none
};
HandView g_view[kHands] = {};    // this frame's, set by each update pass
uint32_t g_hands[kHands] = {};   // the VR slot gun in each hand, set by each update pass

HandView read_view(const interaction::Frame &f, int hand)
{
    HandView r{};
    r.v = body_zones::read_view(f, hand);
    const body_zones::Shoulder s = body_zones::shoulder(r.v);
    r.zone = s == body_zones::kRightShoulder ? 1 : s == body_zones::kLeftShoulder ? 2 : 0;
    return r;
}

const char *zone_name(int zone) { return zone == 1 ? "slot 1 (right)" : zone == 2 ? "slot 2 (left)" : "none"; }

// The support hand's palm against the gun's support geometry (weapon space).
struct SupportHit {
    support_grip::Hit h;
    support_grip::Kind kind;
    bool valid;  // measured (palm, geometry and gun pose known)
};
SupportHit support_hit(const HandView &f, uint32_t gun)
{
    SupportHit r{};
    if (!f.v.palm_ok || gun == 0) return r;
    const support_grip::Geometry &g = support_geometry(gun);
    r.kind = g.kind;
    if (g.kind == support_grip::Kind::kNone) return r;
    Pose pose{};
    if (!PoseStore_GetPoseByHandle(gun, &pose)) return r;
    const Quat q = math::normalized({pose.quat[0], pose.quat[1], pose.quat[2], pose.quat[3]});
    const Vec3 palm = math::rotate(math::conj(q), f.v.palm - math::load3(pose.pos));
    r.h = support_grip::hit(g, palm);
    r.valid = true;
    return r;
}

void start_support(const HandView &f, uint32_t gun, const SupportHit &hit)
{
    const int hand = f.v.hand;
    g_support = {true, hand, gun, hit.h.grab, frame()};
    window().two_hand_starts[hand]++;
    char where[64];
    if (hit.kind == support_grip::Kind::kSegment)
        snprintf(where, sizeof(where), "%.2f of grip->muzzle (%.2f..%.2f)", hit.h.t, support_grip::kSegmentStart,
                 support_grip::kSegmentEnd);
    else
        snprintf(where, sizeof(where), "fixed");
    MC2VR_LOG("weapons: two-hand grip start: %s hand supports the %s hand's %08X on its %s | grab point (%.3f %.3f "
              "%.3f) m weapon space, %s | palm %.3f m from it (reach %.2f) | frame %llu",
              kHandName[hand], kHandName[1 - hand], gun, support_grip::kind_name(hit.kind), hit.h.grab.x,
              hit.h.grab.y, hit.h.grab.z, where, hit.h.dist, hit.h.reach, frame());
}

void end_support(const char *why)
{
    if (!g_support.on) return;
    MC2VR_LOG("weapons: two-hand grip end (%s): %s hand off the %s hand's %08X after %llu frames | frame %llu", why,
              kHandName[g_support.hand], kHandName[1 - g_support.hand], g_support.gun, frame() - g_support.since,
              frame());
    g_support = Support{};
    window().two_hand_ends++;
}

// Releasing a hand's gun: ammo add, stow, or drop. A held trigger is let go
// first (the hand let go of the gun; the stock switch does the same).
void release_gun(uint32_t human, uint8_t *inv, const HandView &f, uint32_t held)
{
    const int hand = f.v.hand;
    release_trigger(held);
    if (f.zone != 0) {
        uint32_t slotted = 0;
        if (const int same = same_type_slot(human, held, f.zone, &slotted)) {
            if (add_ammo(human, inv, held, same, slotted, hand)) return;
        } else if (slot_weapon(human, f.zone) == 0) {
            if (stow(human, inv, f.zone, held, hand)) return;
        }
    }
    // Never left in an open hand: a refused ammo add / stow drops too.
    drop(human, inv, held, hand);
}

// What releasing the hand's gun would do now (the release preview): kind 0 =
// a drop (no prompt).
Kind release_preview(uint32_t human, const HandView &f, uint32_t held, uint32_t *target)
{
    if (f.zone == 0) return Kind(0);
    uint32_t slotted = 0;
    if (same_type_slot(human, held, f.zone, &slotted) != 0) {
        *target = slotted;
        return kAmmo;
    }
    if (slot_weapon(human, f.zone) == 0) {
        *target = held;
        return kStow;
    }
    return Kind(0);
}

// The prompt's display text: literal words around the gun's name tag
// (docs/reverse_engineering/context_action.md: the expander copies text
// outside brackets verbatim and resolves a top-level [0x<hash>] name tag).
// nullptr = no text (no prompt).
const char *prompt_text(uint16_t kind, uint32_t target, char *out, size_t n)
{
    const char *verb = nullptr;
    switch (kind) {
    case kStow: verb = "Stow"; break;
    case kSlotGun: verb = "Draw"; break;
    case kGroundGun: verb = "Grab"; break;
    case kAmmo: return "Take ammo";
    default: return nullptr;
    }
    const auto *rec = reinterpret_cast<const uint32_t *>(find(g_Store_DisplayName, target));
    if (rec != nullptr && *rec != 0) snprintf(out, n, "%s [0x%08X]", verb, *rec);
    else snprintf(out, n, "%s", verb);
    return out;
}

// ---- the provider ------------------------------------------------------------------

class Provider final : public interaction::Provider {
public:
    Provider() : interaction::Provider("weapons") {}

    // On foot only for now: in a seat the on-foot inventory isn't the
    // player's controls (later: emplaced guns, firing from a seat).
    bool serves(uint32_t situation) const override { return situation == interaction::kSituationOnFoot; }

    // The one state pass: the hands' views, suspensions, the support grip's
    // end conditions, holds with their release previews, interactables.
    void update(const interaction::Frame &f, interaction::Publisher &out) override
    {
        if (!f.active) {
            end_support("hands inactive");
            return;
        }
        const uint32_t human = f.character;
        for (int h = 0; h < kHands; h++) g_view[h] = read_view(f, h);
        hand_guns(human, g_hands);

        // Suspensions (VR-only policy; the engine's own input gate, cinematic
        // mode included, is the frame's enables): no inventory suspends both;
        // the designator (a temporary weapon in hand, the stock controller's)
        // suspends the hand holding it.
        const char *suspended[kHands] = {};
        auto suspend = [&](uint8_t hands, interaction::Suspension why, const char *text) {
            out.suspend(hands, why, text);
            for (int h = 0; h < kHands; h++) {
                if ((hands & (1u << h)) && suspended[h] == nullptr) suspended[h] = text;
            }
        };
        const uint8_t *inv = find(g_Store_RuntimeInventory, human);
        if (inv == nullptr) {
            suspend(interaction::kBothHands, interaction::Suspension::kOther, "no inventory");
        } else if (const uint8_t *link = temporary_in_hand(human, inv)) {
            suspend((uint8_t)(1u << link_hand(link)), interaction::Suspension::kStockItem, "temporary weapon in hand");
        }

        // The two-handed grip ends with its gun leaving the main hand (dropped,
        // stowed, a scene), a suspension of either hand, or either hand's
        // tracking.
        if (g_support.on) {
            const int sh = g_support.hand, mh = 1 - sh;
            const char *why = nullptr;
            if (suspended[sh] != nullptr) why = suspended[sh];
            else if (suspended[mh] != nullptr) why = suspended[mh];
            else if (g_hands[mh] != g_support.gun) why = "the gun left the main hand";
            else if (g_hands[sh] != 0) why = "the support hand holds a gun";
            else if (!g_view[sh].v.stage_ok || !g_view[mh].v.stage_ok) why = "tracking lost";
            if (why != nullptr) end_support(why);
        }

        // Holds.
        for (int h = 0; h < kHands; h++) {
            if (g_hands[h] != 0) {
                uint32_t target = 0;
                const Kind preview = release_preview(human, g_view[h], g_hands[h], &target);
                out.hold(h, kHeldGun, g_hands[h], preview, target);
            } else if (g_support.on && g_support.hand == h) {
                out.hold(h, kSupport, g_support.gun);
            }
        }

        // The other hand's gun: its support geometry (none for one-handed classes).
        for (int m = 0; m < kHands; m++) {
            if (g_hands[m] != 0) publish_support(out, m, g_hands[m]);
        }
        // The slots' guns, drawn by a hand in the slot's zone (no world point:
        // the zones are relative to the head, no ring).
        for (int s = 1; s <= kSlots; s++) {
            const uint32_t gun = slot_weapon(human, s);
            if (gun == 0) continue;
            interaction::Interactable it;
            it.kind = kSlotGun;
            it.id = gun;
            it.priority = kPrioritySlot;
            it.prompt = true;
            for (int h = 0; h < kHands; h++) it.hand[h].ok = g_view[h].zone == s;
            out.add(it);
        }
        // Ground guns, at their grip (the object's origin).
        const uint8_t *player = Player_GetByIndex(0);
        int n = player != nullptr ? *reinterpret_cast<const int *>(player + player::kNearbyCount) : 0;
        if (n > kMaxNearby) n = kMaxNearby;
        const uint32_t *nearby = n > 0 ? reinterpret_cast<const uint32_t *>(player + player::kNearby) : nullptr;
        for (int i = 0; i < n; i++) {
            const uint32_t gun = nearby[i];
            Pose pose{};
            if (!ground_gun(gun) || !PoseStore_GetPoseByHandle(gun, &pose)) continue;
            interaction::Interactable it;
            it.kind = kGroundGun;
            it.id = gun;
            it.priority = kPriorityGround;
            it.has_point = true;
            it.point = math::load3(pose.pos);
            it.indicator = true;
            it.prompt = true;
            it.reach = kReach;
            for (int h = 0; h < kHands; h++) {
                if (!g_view[h].v.palm_ok) continue;
                it.hand[h].dist = math::distance(it.point, g_view[h].v.palm);
                it.hand[h].ok = it.hand[h].dist < kReach;
                it.hand[h].has_point = true;
                it.hand[h].point = it.point;
            }
            out.add(it);
        }
    }

    void activate(const interaction::Frame &f, int hand, const interaction::Interactable &it) override
    {
        const uint32_t human = f.character;
        uint8_t *inv = find(g_Store_RuntimeInventory, human);
        if (inv == nullptr) return;
        switch (it.kind) {
        case kSupport: {
            const SupportHit hit = support_hit(g_view[hand], it.id);
            if (hit.h.ok) start_support(g_view[hand], it.id, hit);
            break;
        }
        case kSlotGun: draw(human, inv, g_view[hand].zone, it.id, hand); break;
        case kGroundGun: grab(human, inv, it.id, hand); break;
        default: break;
        }
    }

    void release(const interaction::Frame &f, int hand, const interaction::Hold &hold) override
    {
        if (hold.kind == kSupport) {
            end_support("released");
            return;
        }
        uint8_t *inv = find(g_Store_RuntimeInventory, f.character);
        if (hold.kind == kHeldGun && inv != nullptr) release_gun(f.character, inv, g_view[hand], hold.id);
    }

    bool hold_update(const interaction::Frame &, int hand, const interaction::Hold &hold,
                     const interaction::HandInput &in) override
    {
        // The trigger stays with the main hand's gun: a support hand's fire
        // does nothing. (An inactive frame's release edge: no inventory needed.)
        const uint32_t human = vr_player();
        update_trigger(human, find(g_Store_RuntimeInventory, human), hand, hold.kind == kHeldGun ? hold.id : 0,
                       in.fire);
        return false;
    }

    void end_frame(const interaction::Frame &f) override
    {
        const uint32_t player_human = vr_player();
        if (const uint8_t *inv = find(g_Store_RuntimeInventory, player_human)) log_inventory(player_human, inv);
        if (!f.active) return;
        Window &w = window();
        if (!f.stage) w.no_stage++;
        for (int h = 0; h < kHands; h++) {
            if (g_view[h].zone != 0) w.zone_frames[g_view[h].zone - 1]++;
        }
        if (g_support.on) w.two_hand_frames++;
        for (int h = 0; h < kHands; h++) {
            if (g_hands[h] == 0) {
                reset_trigger(h);  // an empty hand's trigger state starts afresh
                continue;
            }
            support_geometry(g_hands[h]);       // its support-grip rule, logged once per template
            weapon_nodes::observe(g_hands[h]);  // debug tap (off by default)
        }
    }

    const char *describe(interaction::Text what, uint16_t kind, uint32_t id, char *buf, size_t n) const override
    {
        switch (what) {
        case interaction::Text::kKind:
            switch (kind) {
            case kHeldGun: return "gun";
            case kSupport: return "support";
            case kGroundGun: return "grab";
            case kSlotGun: return "draw";
            case kStow: return "stow";
            case kAmmo: return "ammo";
            default: return "?";
            }
        case interaction::Text::kPrompt: return prompt_text(kind, id, buf, n);
        case interaction::Text::kHand: {
            if (id >= (uint32_t)kHands) return nullptr;
            const HandView &v = g_view[id];
            if (!v.v.stage_ok) return "no tracked frame";
            char where[160];
            body_zones::describe(v.v, where, sizeof where);
            snprintf(buf, n, "zone %s | %s", zone_name(v.zone), where);
            return buf;
        }
        }
        return nullptr;
    }

private:
    // The support interactable of the gun in hand m, for the other hand.
    static void publish_support(interaction::Publisher &out, int m, uint32_t gun)
    {
        const support_grip::Geometry &g = support_geometry(gun);
        if (g.kind == support_grip::Kind::kNone) return;
        Pose pose{};
        if (!PoseStore_GetPoseByHandle(gun, &pose)) return;
        const Quat q = math::normalized({pose.quat[0], pose.quat[1], pose.quat[2], pose.quat[3]});
        const Vec3 origin = math::load3(pose.pos);
        interaction::Interactable it;
        it.kind = kSupport;
        it.id = gun;
        it.priority = kPrioritySupport;
        it.has_point = true;
        // The representative point: the off-hand point, else the segment's middle.
        const Vec3 local = g.kind == support_grip::Kind::kPoint
                               ? g.point
                               : g.muzzle * (0.5f * (support_grip::kSegmentStart + support_grip::kSegmentEnd));
        it.point = origin + math::rotate(q, local);
        it.indicator = true;
        it.indicator_when_active = true;  // the support point shows only once the free hand is in reach
        it.reach = g.kind == support_grip::Kind::kPoint ? support_grip::kPointReach : support_grip::kSegmentReach;
        const int s = 1 - m;
        const SupportHit hit = support_hit(g_view[s], gun);
        if (hit.valid) {
            it.hand[s].ok = hit.h.ok;
            it.hand[s].dist = hit.h.dist;
            it.hand[s].has_point = true;
            it.hand[s].point = origin + math::rotate(q, hit.h.grab);
        }
        out.add(it);
    }
};

Provider g_provider;

}  // namespace

interaction::Provider &interaction_provider() { return g_provider; }

bool engine::support_on() { return g_support.on; }

uint32_t offhand_point(uint32_t gun, float out[3], const char **source)
{
    if (gun == 0) return 0;
    Vec3 p{};
    const uint8_t *eq = find(g_Store_Equipment, gun);
    const uint32_t off = eq != nullptr ? u32(eq, equipment::kOffhandLocal) : 0;
    uint32_t found = 0;
    const char *src = nullptr;
    if (hardpoint_local(gun, off, &p)) {
        found = off;
        src = "Equipment Offhand Local";
    } else {
        for (const OffhandNode &n : kOffhandNodes) {
            const uint32_t h = n.hash != 0 ? n.hash : bone_name_hash(n.name);
            if (!hardpoint_local(gun, h, &p)) continue;
            found = h;
            src = n.name;
            break;
        }
    }
    if (found == 0) return 0;
    out[0] = p.x;
    out[1] = p.y;
    out[2] = p.z;
    if (source != nullptr) *source = src;
    return found;
}

bool has_two_hand_grip(uint32_t gun)
{
    return support_geometry(gun).kind != support_grip::Kind::kNone;
}

bool two_hand_grip(TwoHandGrip *out)
{
    if (!g_support.on) return false;
    const int mh = 1 - g_support.hand;
    const uint32_t human = tracked_human();
    if (human == 0 || gun_in_hand(human, mh) != g_support.gun) return false;
    out->main = mh;
    out->gun = g_support.gun;
    out->grab[0] = g_support.grab.x;
    out->grab[1] = g_support.grab.y;
    out->grab[2] = g_support.grab.z;
    return true;
}

} // namespace mc2vr::weapons
