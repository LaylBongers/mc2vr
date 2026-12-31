// Player_SelectViewMode — see select_view_mode.hpp. Follows the original
// (0x006a1c70..0x006a1e55) block by block.

#include "reimpl/player/select_view_mode.hpp"

#include <cstdint>

#include "game/camera.hpp"
#include "game/player.hpp"
#include "vr/satellite_designator.hpp"

namespace mc2vr::reimpl {

using namespace game;

namespace {

constexpr uintptr_t kSlotTable = 0x20;
constexpr uintptr_t kSlotStride = 0x620;

template <class T>
T &at(uint8_t *p, uintptr_t off)
{
    return *reinterpret_cast<T *>(p + off);
}

}  // namespace

void Player_SelectViewMode(uint8_t *player)
{
    Cam *const old_cam = at<Cam *>(player, player::kViewCamera);
    at<Cam *>(player, player::kViewCamera) = nullptr;

    const bool route_sat = satellite_designator::route_to_slot1(player);
    Cam *sat_cam = nullptr;

    int best_cam_prio = -1;
    int best_reticle_prio = -1;

    for (uint8_t *mode = at<uint8_t *>(player, player::kModes); mode != nullptr;
         mode = at<uint8_t *>(mode, player_mode::kNext)) {
        const uintptr_t vtbl = *reinterpret_cast<const uintptr_t *>(mode);
        if (route_sat && vtbl == player_mode::kPdaVtbl) {
            // VR satellite designator: keep CamHuman/CamCar in slot 0 and route
            // CamPda to slot 1 instead.
            sat_cam = PlayerMode_GetCamera(mode);
        } else {
            const int cam_prio = PlayerMode_GetCameraPriority(mode);
            if (cam_prio > best_cam_prio) {
                best_cam_prio = PlayerMode_GetCameraPriority(mode);
                at<Cam *>(player, player::kViewCamera) = PlayerMode_GetCamera(mode);
            }
        }

        const int ret_prio = PlayerMode_GetReticlePriority(mode);
        if (ret_prio > best_reticle_prio) {
            best_reticle_prio = PlayerMode_GetReticlePriority(mode);
            float tmp[2] = {};
            const float *const xy = PlayerMode_GetReticleOffset(mode, tmp);
            at<float>(player, player::kReticleOffsetX) = xy[0];
            at<float>(player, player::kReticleOffset) = xy[1];
        }
        if (best_reticle_prio <= -1) {
            at<float>(player, player::kReticleOffsetX) = 0.0f;
            at<float>(player, player::kReticleOffset) = g_DefaultReticleOffsetY::get();
        }
    }

    // Merge mode bitmasks into player + 0x10/+0x14 in ascending priority order.
    int prev_prio = 0;
    for (;;) {
        uint8_t *best_mode = nullptr;
        int best_prio = 100000;
        for (uint8_t *mode = at<uint8_t *>(player, player::kModes); mode != nullptr;
             mode = at<uint8_t *>(mode, player_mode::kNext)) {
            const int prio = PlayerMode_GetMaskPriority(mode);
            if (prio > prev_prio && prio < best_prio) {
                best_prio = prio;
                best_mode = mode;
            }
        }
        if (best_mode == nullptr) break;

        uint64_t vals = 0;
        uint64_t ignore_mask = ~0ull;
        PlayerMode_GetMaskBits(best_mode, &vals, &ignore_mask);
        if (ignore_mask != ~0ull) {
            const uint32_t cur_lo = at<uint32_t>(player, player::kModeBitsLo);
            const uint32_t cur_hi = at<uint32_t>(player, player::kModeBitsHi);
            const uint32_t val_lo = static_cast<uint32_t>(vals);
            const uint32_t val_hi = static_cast<uint32_t>(vals >> 32);
            const uint32_t ign_lo = static_cast<uint32_t>(ignore_mask);
            const uint32_t ign_hi = static_cast<uint32_t>(ignore_mask >> 32);
            const uint32_t diff_lo = cur_lo ^ val_lo;
            const uint32_t diff_hi = cur_hi ^ val_hi;
            if ((diff_lo | diff_hi) != 0) {
                const uint32_t chg_lo = ~ign_lo & diff_lo;
                const uint32_t chg_hi = ~ign_hi & diff_hi;
                if ((chg_lo | chg_hi) != 0) {
                    at<uint32_t>(player, player::kModeBitsLo) = (cur_lo | (chg_lo & val_lo)) & ~(chg_lo & ~val_lo);
                    at<uint32_t>(player, player::kModeBitsHi) = (cur_hi | (chg_hi & val_hi)) & ~(chg_hi & ~val_hi);
                }
            }
        }
        prev_prio = best_prio;
    }

    Cam *const new_cam = at<Cam *>(player, player::kViewCamera);
    if (new_cam != old_cam) {
        FUN_006a5330(old_cam, player);
        int slot;
        if (at<uint8_t>(player, player::kOwnView) != 0) {
            slot = at<int32_t>(player, player::kViewIndex) + 3;
        } else {
            const int v = (at<int32_t>(player, player::kPadIndex) >= 0 ? 1 : 0) * 2 - 1;
            slot = v > 0 ? v - 1 : -1;
        }
        uint8_t *const mgr = g_pCameraManager::get();
        if (mgr != nullptr && slot >= 0) {
            auto *const cam_slot = reinterpret_cast<CamSlot *>(mgr + kSlotTable + (uintptr_t)slot * kSlotStride);
            CamSlot_SetCamera(cam_slot, new_cam, player);
        }
    }

    // Sync local player 0's satellite slot 1 (assigns CamPda on entry, clears
    // it on exit BEFORE Player_ApplyModeChanges destroys the removed mode).
    if (player == Player_GetByIndex(0)) {
        satellite_designator::sync_slot1(player, sat_cam);
    }
}

}  // namespace mc2vr::reimpl
