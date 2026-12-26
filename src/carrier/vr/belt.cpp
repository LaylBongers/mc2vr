// VR belt items — see belt.hpp and docs/belt.md.

#include "vr/belt.hpp"

#include <cstdio>

#include "game/camera.hpp"
#include "game/weapons.hpp"
#include "log.hpp"
#include "reimpl/weapons/inventory_holster.hpp"
#include "vr/interaction.hpp"
#include "vr/interaction_game.hpp"
#include "vr/vec_math.hpp"

namespace mc2vr::belt {

namespace {

using namespace game;
using interaction::kHands;
using math::Vec3;

constexpr float kReach = 0.20f;  // m, palm to the item's origin
constexpr int kPriority = 15;    // between a slot draw (20) and a ground gun (10)
constexpr int kMaxOwned = 16;
constexpr uint32_t kPalm[kHands] = {human_hardpoint::kLeftPalm, human_hardpoint::kRightPalm};

enum Kind : uint16_t {
    kDocked = 1,  // interactable: a secondary on its dock
    kHeld,        // hold: a belt item in the hand
};

uint8_t *find(uintptr_t store, uint32_t handle)
{
    return ComponentStore_FindData(reinterpret_cast<const void *>(store), handle);
}
uint32_t u32(const uint8_t *p, uintptr_t off) { return *reinterpret_cast<const uint32_t *>(p + off); }

uint8_t *equipment_link(uint32_t weapon, uint32_t human)
{
    return static_cast<uint8_t *>(
        Relation_FindRecord(reinterpret_cast<const void *>(g_Rel_RuntimeEquipmentLink), weapon, human));
}
const PhysicalLinkRecord *physical_link(uint32_t weapon, uint32_t human)
{
    return static_cast<const PhysicalLinkRecord *>(
        Relation_FindRecord(reinterpret_cast<const void *>(g_Rel_RuntimePhysicalLink), weapon, human));
}
bool hidden(uint32_t weapon)
{
    const uint8_t *inst = Object_GetSceneInstance(weapon);
    return inst == nullptr || (*reinterpret_cast<const uint16_t *>(inst + kInstanceFlags) & 1) != 0;
}

// Every weapon the human owns (its EquipmentLink records), as
// LuaHuman_GetAllWeapons walks them.
int owned_weapons(uint32_t human, uint32_t *out, int max)
{
    RelationIter it{};
    RelationIter_Begin(human, &it, reinterpret_cast<const void *>(g_Rel_RuntimeEquipmentLink), 0, 1);
    int n = 0;
    while (it.index >= 0) {
        if (n < max) out[n++] = RelationIter_Child(it);
        RelationIter_Next(&it);
    }
    RelationIter_End(it);
    return n;
}

// A belt item: an owned secondary (Equipment type 1, not a temporary link)
// with a dock (EquipmentLink +4 != 0).
struct Item {
    uint32_t weapon;
    uint32_t dock;
    uint32_t parent;  // its physical link's parent hardpoint now
};
// Logged once per weapon: a secondary seen without a dock (the template
// patch or the rig record missing), and each item's first dock (whether the
// record resolves on the character, and the item's distance from it).
bool first_time(uint32_t weapon)
{
    static uint32_t seen[32];
    static int n = 0;
    for (int i = 0; i < n; i++) {
        if (seen[i] == weapon) return false;
    }
    if (n < 32) seen[n++] = weapon;
    return true;
}

void log_dock(uint32_t human, uint32_t weapon, uint32_t dock, uint32_t parent)
{
    alignas(16) float m[16] = {};
    const int found = Object_GetHardpointWorldMatrix(human, dock, m);
    Pose pose{};
    const bool posed = PoseStore_GetPoseByHandle(weapon, &pose);
    const float d = posed && found ? math::distance(math::load3(m + 12), math::load3(pose.pos)) : -1.0f;
    MC2VR_LOG("belt: %08X on dock %08X (link parent %08X%s): hardpoint %s on the character at (%.3f %.3f %.3f) | item at "
              "(%.3f %.3f %.3f)%s, %.3f m from it",
              weapon, dock, parent, hidden(weapon) ? ", hidden" : "", found ? "resolves" : "DOESN'T resolve", m[12],
              m[13], m[14], pose.pos[0], pose.pos[1], pose.pos[2], posed ? "" : " (no pose)", d);
}

int belt_items(uint32_t human, Item *out, int max)
{
    uint32_t owned[kMaxOwned];
    const int n = owned_weapons(human, owned, kMaxOwned);
    int k = 0;
    for (int i = 0; i < n && i < kMaxOwned && k < max; i++) {
        const uint8_t *eq = find(g_Store_Equipment, owned[i]);
        const uint8_t *link = equipment_link(owned[i], human);
        if (eq == nullptr || link == nullptr || u32(eq, equipment::kType) != 1) continue;
        if (link[equipment_link::kFlags] & equipment_link::kTemporary) continue;
        const uint32_t dock = u32(link, equipment_link::kHardpoint);
        if (dock == 0) {
            if (first_time(owned[i]))
                MC2VR_LOG("belt: secondary %08X has no dock (EquipmentLink +4 = 0%s): not on the belt", owned[i],
                          hidden(owned[i]) ? ", hidden" : "");
            continue;
        }
        const PhysicalLinkRecord *pl = physical_link(owned[i], human);
        out[k++] = {owned[i], dock, pl != nullptr ? pl->parent_hash : 0};
        if (first_time(owned[i] ^ dock)) log_dock(human, owned[i], dock, out[k - 1].parent);
    }
    return k;
}

// The physical link to the human's hardpoint `parent`, identity local (the
// record write fires the link listener, so this frame's attachment pass
// composes it).
void link_to(uint32_t human, uint32_t weapon, uint32_t parent)
{
    PhysicalLinkRecord rec{};
    if (const PhysicalLinkRecord *old = physical_link(weapon, human)) rec.local.serial = old->local.serial + 1;
    rec.parent_hash = parent;
    rec.child = weapon;
    rec.local.quat[3] = 1.0f;
    Relation_Set(reinterpret_cast<const void *>(g_Rel_RuntimePhysicalLink), human, weapon, weapon, &rec);
}

// Back to its dock: the holster placement by link +4 (the dock).
bool return_to_dock(uint32_t human, uint32_t weapon, const char *why)
{
    uint8_t *link = equipment_link(weapon, human);
    if (link == nullptr) return false;
    reimpl::Inventory_AttachToHolster(weapon, human, link);
    const PhysicalLinkRecord *pl = physical_link(weapon, human);
    MC2VR_LOG("belt: %08X back to its dock %08X (%s): link parent %08X%s", weapon, u32(link, equipment_link::kHardpoint),
              why, pl != nullptr ? pl->parent_hash : 0, hidden(weapon) ? ", hidden" : "");
    return true;
}

const char *prompt_text(uint32_t target, char *out, size_t n)
{
    const auto *rec = reinterpret_cast<const uint32_t *>(find(g_Store_DisplayName, target));
    if (rec != nullptr && *rec != 0) snprintf(out, n, "Grab [0x%08X]", *rec);
    else snprintf(out, n, "Grab");
    return out;
}

class Provider final : public interaction::Provider {
public:
    Provider() : interaction::Provider("belt") {}

    bool serves(uint32_t situation) const override { return situation == interaction::kSituationOnFoot; }

    void update(const interaction::Frame &f, interaction::Publisher &out) override
    {
        if (!f.active) {
            // Not taking part: a held item goes back to its dock.
            for (int h = 0; h < kHands; h++) {
                if (held_[h] != 0 && human_ != 0) return_to_dock(human_, held_[h], "hands inactive");
                held_[h] = 0;
            }
            return;
        }
        human_ = f.character;
        Item items[kMaxOwned];
        const int n = belt_items(human_, items, kMaxOwned);

        // Holds: an item whose link is on this hand's palm. Anything else
        // (the engine re-placed it, it was thrown or removed) ends the hold.
        for (int h = 0; h < kHands; h++) {
            bool still = false;
            for (int i = 0; i < n && !still; i++) still = items[i].weapon == held_[h] && items[i].parent == kPalm[h];
            if (held_[h] != 0 && !still) {
                MC2VR_LOG("belt: %s hand's %08X left the hand (engine)", interaction::hand_name(h), held_[h]);
                held_[h] = 0;
            }
            if (held_[h] != 0) out.hold(h, kHeld, held_[h]);
        }

        // The docked items, at their world pose.
        for (int i = 0; i < n; i++) {
            const Item &it = items[i];
            if (it.parent != it.dock || hidden(it.weapon)) continue;
            Pose pose{};
            if (!PoseStore_GetPoseByHandle(it.weapon, &pose)) continue;
            interaction::Interactable x;
            x.kind = kDocked;
            x.id = it.weapon;
            x.priority = kPriority;
            x.has_point = true;
            x.point = math::load3(pose.pos);
            x.indicator = true;
            x.prompt = true;
            x.reach = kReach;
            for (int h = 0; h < kHands; h++) {
                if (!f.hand[h].palm_ok) continue;
                x.hand[h].dist = math::distance(x.point, f.hand[h].palm);
                x.hand[h].ok = x.hand[h].dist < kReach;
                x.hand[h].has_point = true;
                x.hand[h].point = x.point;
            }
            out.add(x);
        }
    }

    void activate(const interaction::Frame &f, int hand, const interaction::Interactable &it) override
    {
        if (it.kind != kDocked || equipment_link(it.id, f.character) == nullptr) return;
        link_to(f.character, it.id, kPalm[hand]);
        held_[hand] = it.id;
        MC2VR_LOG("belt: %s hand took %08X from its dock (palm %08X, %.3f m away) | frame %llu",
                  interaction::hand_name(hand), it.id, kPalm[hand], it.hand[hand].dist,
                  (unsigned long long)f.number);
    }

    void release(const interaction::Frame &f, int hand, const interaction::Hold &hold) override
    {
        if (hold.kind != kHeld) return;
        return_to_dock(f.character, hold.id, "released");
        if (held_[hand] == hold.id) held_[hand] = 0;
    }

    const char *describe(interaction::Text what, uint16_t kind, uint32_t id, char *buf, size_t n) const override
    {
        switch (what) {
        case interaction::Text::kKind: return kind == kDocked ? "belt item" : kind == kHeld ? "held belt item" : "?";
        case interaction::Text::kPrompt: return kind == kDocked ? prompt_text(id, buf, n) : nullptr;
        case interaction::Text::kHand: return nullptr;
        }
        return nullptr;
    }

private:
    uint32_t human_ = 0;
    uint32_t held_[kHands] = {};
};

Provider g_provider;

} // namespace

interaction::Provider &interaction_provider() { return g_provider; }

} // namespace mc2vr::belt
