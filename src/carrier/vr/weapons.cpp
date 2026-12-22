// VR weapons — see weapons.hpp.

#include "vr/weapons.hpp"

#include <atomic>
#include <cmath>
#include <cstring>

#include "game/camera.hpp"
#include "game/player.hpp"
#include "game/weapons.hpp"
#include "hooks/frame_tick.hpp"
#include "log.hpp"
#include "vr/full_body.hpp"
#include "vr/tracking.hpp"

namespace mc2vr::weapons {

namespace {

using namespace game;

constexpr int kHand = 1;                // right: the weapons' hand hardpoint is the right palm (bone 83)
constexpr float kGripPress = 0.6f;      // grip value that closes the hand
constexpr float kGripRelease = 0.35f;   // and that opens it again (hysteresis)
constexpr float kReach = 0.15f;         // m from the palm hardpoint to a gun's origin (its grip)
constexpr int kMaxNearby = 32;

bool g_grip_down = false;

// Window stats (update thread).
struct Window {
    uint32_t presses, releases, grabs, drops, no_candidate;
    float nearest_miss;  // closest gun beyond reach at a press with nothing in reach (m), 0 = none seen
    uint32_t queued;
};
Window w{};

uint8_t *find(uintptr_t store, uint32_t handle)
{
    return handle != 0 ? ComponentStore_FindData(reinterpret_cast<const void *>(store), handle) : nullptr;
}

uint32_t tracked_human()
{
    uint8_t *player = Player_GetByIndex(0);
    if (player == nullptr) return 0;
    const uint32_t human = *reinterpret_cast<uint32_t *>(player + player::kHuman);
    return human != 0 && human == full_body::tracked_character() ? human : 0;
}

// The nearest unowned gun within reach of the palm, from the player's nearby
// pickup candidates (the list the stock pickup prompt reads).
uint32_t find_candidate(const uint8_t *player, uint32_t human)
{
    int n = *reinterpret_cast<const int *>(player + player::kNearbyCount);
    if (n <= 0) return 0;
    if (n > kMaxNearby) n = kMaxNearby;
    const uint32_t *nearby = reinterpret_cast<const uint32_t *>(player + player::kNearby);
    uint32_t best = 0;
    float best_d = kReach, miss = 0.0f;
    for (int i = 0; i < n; i++) {
        const uint32_t h = nearby[i];
        const auto *rw = reinterpret_cast<const RuntimeWeapon *>(find(g_Store_RuntimeWeapon, h));
        if (rw == nullptr || rw->owner != 0 || (rw->flags26 & 3) != 0) continue;  // owned, or not a gun
        const uint8_t *eq = find(g_Store_Equipment, h);
        if (eq == nullptr || *reinterpret_cast<const uint32_t *>(eq + equipment::kType) != 0) continue;  // primaries
        alignas(16) float palm[16];
        Pose pose{};
        if (Object_GetHardpointWorldMatrix(human, *reinterpret_cast<const uint32_t *>(eq + equipment::kRemoteHardpoint),
                                           palm) <= 0 ||
            !PoseStore_GetPoseByHandle(h, &pose)) {
            continue;
        }
        const float dx = pose.pos[0] - palm[12], dy = pose.pos[1] - palm[13], dz = pose.pos[2] - palm[14];
        const float d = sqrtf(dx * dx + dy * dy + dz * dz);
        if (d < best_d) {
            best_d = d;
            best = h;
        } else if (miss == 0.0f || d < miss) {
            miss = d;
        }
    }
    if (best == 0 && miss > 0.0f && (w.nearest_miss == 0.0f || miss < w.nearest_miss)) w.nearest_miss = miss;
    return best;
}

void grab(uint32_t human, uint32_t weapon)
{
    // Off the dynamic-object sweep's list while it's ours (the drop marks it again).
    SceneObject_ClearDynamicFlagTree(weapon);
    Inventory_AddWeapon(weapon, human);
    void *link = Relation_FindRecord(reinterpret_cast<const void *>(g_Rel_RuntimeEquipmentLink), weapon, human);
    if (link == nullptr) {
        MC2VR_LOG("weapons: grab %08X: no EquipmentLink after Inventory_AddWeapon", weapon);
        return;
    }
    Inventory_EquipWeapon(human, weapon, link);
    w.grabs++;
    MC2VR_LOG("weapons: grabbed %08X frame %llu", weapon, (unsigned long long)hooks::frame_count());
}

void drop(uint32_t human, uint32_t weapon)
{
    Inventory_DropWeapon(human, weapon);
    w.drops++;
    MC2VR_LOG("weapons: dropped %08X frame %llu", weapon, (unsigned long long)hooks::frame_count());
}

} // namespace

bool barrel_aim(uint32_t owner)
{
    return owner != 0 && owner == full_body::tracked_character();
}

void on_before_player_update()
{
    const uint32_t human = tracked_human();
    if (human == 0) {
        g_grip_down = false;  // re-armed when the hands follow the controllers again
        return;
    }
    const float g = tracking::grip(kHand);
    const bool was = g_grip_down;
    g_grip_down = was ? g > kGripRelease : g > kGripPress;
    if (g_grip_down == was) return;

    const uint8_t *inv = find(g_Store_RuntimeInventory, human);
    const uint32_t held = inv != nullptr ? *reinterpret_cast<const uint32_t *>(inv + runtime_inventory::kPrimary) : 0;
    if (g_grip_down) {
        w.presses++;
        if (held != 0) return;  // already holding (e.g. the starting gun)
        const uint32_t weapon = find_candidate(Player_GetByIndex(0), human);
        if (weapon == 0) {
            w.no_candidate++;
            return;
        }
        grab(human, weapon);
    } else {
        w.releases++;
        if (held != 0) drop(human, held);
    }
}

void on_before_attachments()
{
    const uint32_t human = tracked_human();
    if (human == 0) return;
    Pose pose{};
    if (!PoseStore_GetPoseByHandle(human, &pose)) return;
    AttachSys_QueueRoot(&pose, human);
    w.queued++;
}

void report_window()
{
    const Window s = w;
    w = Window{};
    if (s.presses == 0 && s.releases == 0 && s.queued == 0) return;
    MC2VR_LOG("weapons: grip presses=%u releases=%u | grabs=%u drops=%u nothing in reach=%u (nearest beyond reach "
              "%.2f m) | attachment queued frames=%u",
              s.presses, s.releases, s.grabs, s.drops, s.no_candidate, s.nearest_miss, s.queued);
}

} // namespace mc2vr::weapons
