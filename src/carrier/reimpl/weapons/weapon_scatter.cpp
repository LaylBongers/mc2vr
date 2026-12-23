// Weapon_UpdateScatter — see weapon_scatter.hpp.

#include "reimpl/weapons/weapon_scatter.hpp"

#include "game/weapons.hpp"
#include "vr/weapons.hpp"

namespace mc2vr::reimpl {

namespace {

using namespace game;

template <class T>
T &at(uint8_t *p, uintptr_t off)
{
    return *reinterpret_cast<T *>(p + off);
}

// The cached WeaponScatter lookup (ESI = component +0x10), refreshed on a
// store generation change; the original repeats it before every read.
uint8_t *scatter_record(uint8_t *wc)
{
    using namespace weapon_component;
    uint8_t *store = at<uint8_t *>(wc, kScatterStore);
    const uint32_t generation = at<uint32_t>(store, kStoreGeneration);
    if (generation != at<uint32_t>(wc, kScatterGeneration)) {
        at<uint32_t>(wc, kScatterGeneration) = generation;
        at<uint8_t *>(wc, kScatterRecord) = ComponentStore_FindData(store, at<uint32_t>(wc, kScatterHandle));
    }
    return at<uint8_t *>(wc, kScatterRecord);
}

} // namespace

void Weapon_UpdateScatter(uint8_t *wc, float dt, bool trigger, uint32_t owner, bool player, bool vr, uint32_t weapon)
{
    if (wc == nullptr) return;
    if (scatter_record(wc) == nullptr) return;

    float &scatter = at<float>(wc, weapon_component::kScatter);
    const float refire = at<float>(wc, weapon_component::kRefirePeriod);
    if (refire > 0.0001f) {
        const float rate = trigger ? 0.5f : 2.0f;
        scatter = scatter - at<float>(scatter_record(wc), weapon_scatter::kPerShot) / refire * rate * dt;
    }

    float mx = at<float>(scatter_record(wc), weapon_scatter::kMax);
    float mn = at<float>(scatter_record(wc), weapon_scatter::kMin);
    if (vr) {
        uint8_t *rec = scatter_record(wc);
        const weapons::ScatterRange r = weapons::scatter_range(
            weapon, rec, {mn, mx}, {at<float>(rec, weapon_scatter::kAimModeMin), at<float>(rec, weapon_scatter::kAimModeMax)});
        mn = r.min;
        mx = r.max;
    } else if (player) {
        const uint8_t *hs = ComponentStore_FindData(reinterpret_cast<const void *>(g_Store_HumanState), owner);
        if (hs != nullptr && (hs[human_state::kAimMode] & 1) != 0) {
            mx = at<float>(scatter_record(wc), weapon_scatter::kAimModeMax);
            mn = at<float>(scatter_record(wc), weapon_scatter::kAimModeMin);
        }
    }

    // comiss order: below min -> min, else above max -> max (NaN unchanged).
    float s = scatter;
    if (mn > s) {
        s = mn;
    } else if (s > mx) {
        s = mx;
    }
    scatter = s;
}

} // namespace mc2vr::reimpl
