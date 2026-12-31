// VR Satellite Designator core state, slot-1 camera lifecycle, [VrDisplay]
// palm attachment, layer tagging, input routing, and cancel handling — see
// satellite_designator.hpp.

#include "vr/satellite_designator.hpp"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstring>

#include "game/camera.hpp"
#include "game/input.hpp"
#include "game/objects.hpp"
#include "game/player.hpp"
#include "game/weapons.hpp"
#include "hooks/frame_tick.hpp"
#include "hooks/vr_components.hpp"
#include "log.hpp"
#include "vr/body_slot.hpp"
#include "vr/controls.hpp"
#include "vr/full_body.hpp"
#include "vr/gui_layers.hpp"
#include "vr/hand_use.hpp"
#include "vr/interaction.hpp"
#include "vr/pda_handheld.hpp"
#include "vr/render_size.hpp"
#include "vr/script_api.hpp"
#include "vr/support_slot.hpp"
#include "vr/tracking.hpp"
#include "vr/vr_display.hpp"
#include "vr/vr_menu.hpp"
#include "vr/weapons.hpp"

namespace mc2vr::satellite_designator {

namespace {

constexpr uintptr_t kSlotTable = 0x20;
constexpr uintptr_t kSlotStride = 0x620;
constexpr uintptr_t kEntryStride = 0x70;
constexpr uintptr_t kEntryMatrix = 0x10;

constexpr float kStickDeadZone = 0.15f;
// Grace delay before removing a still-held consumed Satellite Designator after
// PlayerModePda exits: exceeds Lua PostEndStep's 0.2 s completion timer so
// normal strike completion runs Airstrike.RemoveDesignator undisturbed.
constexpr ULONGLONG kStaleCleanupGraceMs = 400;

game::Cam *g_slot1_cam = nullptr;

// Update-thread [VrDisplay] palm-link cache for the held support tablet.
uint32_t g_disp_weapon = 0;
vr_display::Resolved g_disp{};
bool g_disp_err_logged = false;
uint32_t g_link_serial = 0;

// Update-thread active lifecycle & stale-designator cleanup state.
bool g_was_active = false;
bool g_cancel_requested = false;
uint32_t g_stale_weapon = 0;
ULONGLONG g_stale_exit_ms = 0;

// Update-thread Use-button edge & arming state for minigame RT pulses.
bool g_use_armed = false;
bool g_use_was_down = false;

game::CamSlot *get_slot(int index)
{
    uint8_t *const mgr = game::g_pCameraManager::get();
    if (mgr == nullptr) return nullptr;
    return reinterpret_cast<game::CamSlot *>(mgr + kSlotTable + (uintptr_t)index * kSlotStride);
}

uint8_t *local_mode_pda()
{
    uint8_t *const player = game::Player_GetByIndex(0);
    if (player == nullptr) return nullptr;
    return *reinterpret_cast<uint8_t *const *>(player + game::player::kPdaMode);
}

uint32_t local_human()
{
    const uint8_t *const player = game::Player_GetByIndex(0);
    return player != nullptr ? *reinterpret_cast<const uint32_t *>(player + game::player::kHuman) : 0;
}

uint32_t find_held_trigger_designator(uint32_t human, int *out_hand = nullptr)
{
    if (out_hand != nullptr) *out_hand = -1;
    if (human == 0) return 0;
    for (int h = 0; h < interaction::kHands; h++) {
        const weapons::Held held = weapons::held(human, h);
        if (held.source != weapons::Source::kSupport || held.weapon == 0) continue;
        const auto *rw = reinterpret_cast<const game::RuntimeWeapon *>(
            game::ComponentStore_FindData(reinterpret_cast<const void *>(game::g_Store_RuntimeWeapon), held.weapon));
        if (rw != nullptr && game::weapon_class(*rw) == game::WeaponClass::kTrigger) {
            if (out_hand != nullptr) *out_hand = h;
            return held.weapon;
        }
    }
    return 0;
}

tracking::Vec2 apply_deadzone(tracking::Vec2 v)
{
    const float len = std::sqrt(v.x * v.x + v.y * v.y);
    if (!(len > kStickDeadZone)) return {};
    const float out = std::fmin(1.0f, (len - kStickDeadZone) / (1.0f - kStickDeadZone));
    return {v.x * out / len, v.y * out / len};
}

uint8_t axis_to_byte(float mag)
{
    if (mag <= 0.0f) return 0;
    const int v = static_cast<int>(std::fmin(1.0f, mag) * 255.0f + 0.5f);
    return static_cast<uint8_t>(v > 255 ? 255 : v);
}

void write_pad_byte(game::PadState *pad, int id, uint8_t v, bool *injected)
{
    if (v == 0) return;
    if (v > pad->value[id]) pad->value[id] = v;
    *injected = true;
}

void tag_satellite_layer(bool on)
{
    const float arg = on ? 1.0f : 0.0f;
    script_api::call_module("MrxVrSupport", "TagSatelliteLayer", &arg, 1);
}

}  // namespace

bool active()
{
    if (!render_size::hmd_in_use() || pda_handheld::active()) return false;
    return local_mode_pda() != nullptr;
}

void *cam_pda()
{
    if (!active()) return nullptr;
    uint8_t *const mode = local_mode_pda();
    if (mode == nullptr) return nullptr;
    return *reinterpret_cast<void *const *>(mode + game::player_mode::kPdaCamera);
}

bool route_to_slot1(const uint8_t *player)
{
    return player != nullptr && player == game::Player_GetByIndex(0) &&
           render_size::hmd_in_use() && !pda_handheld::active();
}

bool slot1_ready()
{
    void *const cam = cam_pda();
    if (cam == nullptr) return false;
    game::CamSlot *const slot1 = get_slot(kCameraSlot);
    return slot1 != nullptr && slot1->camera == cam;
}

bool slot1_entry_ready()
{
    if (!slot1_ready()) return false;
    auto *const slot_rec = reinterpret_cast<const uint8_t *>(get_slot(kCameraSlot));
    const int32_t active_idx = *reinterpret_cast<const int32_t *>(slot_rec);
    if (active_idx < 0 || active_idx >= 4) return false;
    const auto *const m = reinterpret_cast<const float *>(slot_rec + (uintptr_t)active_idx * kEntryStride + kEntryMatrix);
    const float fwd_sq = m[8] * m[8] + m[9] * m[9] + m[10] * m[10];
    return fwd_sq > 0.25f;
}

void *slot1_record()
{
    return get_slot(kCameraSlot);
}

void sync_slot1(uint8_t *player, game::Cam *pda_cam)
{
    game::CamSlot *const slot1 = get_slot(kCameraSlot);
    if (slot1 == nullptr) return;

    if (pda_cam != nullptr) {
        if (slot1->camera != pda_cam) {
            game::CamSlot_SetCamera(slot1, pda_cam, player);
            // CamSlot_SetCamera passes nullptr to OnActivate when slot 1 had no
            // previous camera, which would default CamPda's yaw to 0 (north).
            // Re-activate with slot 0's camera pose so CamPda inherits the
            // player's current yaw and initializes its overhead working pose.
            game::CamSlot *const slot0 = get_slot(0);
            if (slot0 != nullptr && slot0->camera != nullptr) {
                game::CamActivateInfo info{};
                game::CamActivateInfo_FromCamera(slot0->camera, &info);
                game::Cam_OnActivate(pda_cam, &info);
            }
            g_slot1_cam = pda_cam;
            MC2VR_LOG("satellite: routed CamPda %p to slot %d (slot 0 kept %p)", (void *)pda_cam, kCameraSlot,
                      slot0 != nullptr ? (void *)slot0->camera : nullptr);
        }
        return;
    }

    if (g_slot1_cam != nullptr) {
        if (slot1->camera == g_slot1_cam) {
            game::CamSlot_SetCamera(slot1, nullptr, player);
            MC2VR_LOG("satellite: cleared CamPda %p from slot %d", (void *)g_slot1_cam, kCameraSlot);
        }
        g_slot1_cam = nullptr;
    }
}

void on_mode_pda_exit(void *mode_pda)
{
    if (mode_pda == nullptr) return;
    auto *const cam = *reinterpret_cast<game::Cam *const *>(
        reinterpret_cast<const uint8_t *>(mode_pda) + game::player_mode::kPdaCamera);
    if (cam == nullptr) return;
    game::CamSlot *const slot1 = get_slot(kCameraSlot);
    if (slot1 != nullptr && slot1->camera == cam) {
        game::CamSlot_SetCamera(slot1, nullptr, nullptr);
        MC2VR_LOG("satellite: cleared CamPda %p from slot %d on PlayerModePda exit", (void *)cam, kCameraSlot);
    }
    if (g_slot1_cam == cam) g_slot1_cam = nullptr;
}

bool suppress_boundary_effect()
{
    return active();
}

void request_cancel()
{
    uint8_t *const mode = local_mode_pda();
    if (mode == nullptr) return;
    mode[game::player_mode::kPdaCancelFlag] = 1;
    g_cancel_requested = true;
    MC2VR_LOG("satellite: requested cancel on PlayerModePda %p (+0x49 = 1)", static_cast<const void *>(mode));
}

void on_frame()
{
    const bool now_active = active();
    const uint32_t human = local_human();

    gui_layers::set_layer_wanted(gui_layers::kPda, now_active || pda_handheld::active());

    if (now_active && !g_was_active) {
        g_was_active = true;
        g_cancel_requested = false;
        g_stale_weapon = 0;
        g_stale_exit_ms = 0;
        tag_satellite_layer(true);
        MC2VR_LOG("satellite: entered targeting mode (tagged Satellite overlay -> kPda)");
    } else if (!now_active && g_was_active) {
        g_was_active = false;
        tag_satellite_layer(false);
        const uint32_t held_trig = find_held_trigger_designator(human);
        if (held_trig != 0) {
            g_stale_weapon = held_trig;
            g_stale_exit_ms = GetTickCount64();
        } else {
            g_stale_weapon = 0;
            g_stale_exit_ms = 0;
            g_cancel_requested = false;
        }
        MC2VR_LOG("satellite: exited targeting mode (untagged Satellite overlay; held trigger=%08X, cancel=%d)",
                  held_trig, g_cancel_requested ? 1 : 0);
    }

    if (!now_active && g_stale_weapon != 0) {
        const uint32_t cur_trig = find_held_trigger_designator(human);
        if (human == 0 || cur_trig != g_stale_weapon) {
            g_stale_weapon = 0;
            g_stale_exit_ms = 0;
            g_cancel_requested = false;
        } else if (GetTickCount64() - g_stale_exit_ms >= kStaleCleanupGraceMs) {
            interaction::Frame f{};
            f.number = hooks::frame_count();
            const char *why = g_cancel_requested ? "satellite cancelled" : "satellite stale after exit";
            hand_use::remove_designator(f, human, g_stale_weapon, why);
            g_stale_weapon = 0;
            g_stale_exit_ms = 0;
            g_cancel_requested = false;
        }
    }
}

void on_before_attachments()
{
    using namespace game;
    const uint32_t tracked = full_body::tracked_character();
    const uint32_t human = tracked != 0 ? tracked : full_body::seated_character();
    if (human == 0) {
        g_disp_weapon = 0;
        g_disp = {};
        g_disp_err_logged = false;
        return;
    }

    int found_hand = -1;
    uint32_t found_weapon = 0;
    for (int h = 0; h < interaction::kHands; h++) {
        const weapons::Held held = weapons::held(human, h);
        if (held.source != weapons::Source::kSupport || held.weapon == 0) continue;
        if (hooks::vr_components::find<vr_components::VrDisplay>(held.weapon) == nullptr) continue;
        found_hand = h;
        found_weapon = held.weapon;
        break;
    }

    if (found_weapon == 0) {
        g_disp_weapon = 0;
        g_disp = {};
        g_disp_err_logged = false;
        return;
    }

    if (g_disp_weapon != found_weapon) {
        g_disp_weapon = found_weapon;
        g_disp = {};
        g_disp_err_logged = false;
    }

    if (!g_disp.valid) {
        const char *reason = nullptr;
        if (!vr_display::resolve(found_weapon, &g_disp, &reason)) {
            if (reason != nullptr && !g_disp_err_logged) {
                g_disp_err_logged = true;
                MC2VR_LOG("satellite: ERROR resolve VrDisplay on %08X failed (%s)", found_weapon, reason);
            }
            return;
        }
        const auto &al = g_disp.attach_local[found_hand];
        MC2VR_LOG("satellite: resolved VrDisplay on %08X (hand=%d): ScreenWidth=%.4f ScreenHeight=%.4f | "
                  "attach_local pos=(%.4f, %.4f, %.4f) quat=(%.4f, %.4f, %.4f, %.4f)",
                  found_weapon, found_hand, g_disp.comp.screen_width, g_disp.comp.screen_height, al.pos[0], al.pos[1],
                  al.pos[2], al.quat[0], al.quat[1], al.quat[2], al.quat[3]);
    }

    const uint32_t palm = body_slot::kPalm[found_hand];
    const Pose &want = g_disp.attach_local[found_hand];
    const auto *link = static_cast<const PhysicalLinkRecord *>(
        Relation_FindRecord(reinterpret_cast<const void *>(g_Rel_RuntimePhysicalLink), found_weapon, human));
    const bool matches = link != nullptr && link->parent_hash == palm &&
                         std::memcmp(link->local.pos, want.pos, sizeof(want.pos)) == 0 &&
                         std::memcmp(link->local.quat, want.quat, sizeof(want.quat)) == 0;
    if (!matches) {
        PhysicalLinkRecord rec{};
        rec.parent_hash = palm;
        rec.child = found_weapon;
        rec.local = want;
        rec.local.serial = link != nullptr ? link->local.serial + 1 : ++g_link_serial;
        Relation_Set(reinterpret_cast<const void *>(g_Rel_RuntimePhysicalLink), human, found_weapon, found_weapon,
                     &rec);
    }
}

void on_pad_bytes(game::PadState *pad)
{
    uint8_t *const player = game::Player_GetByIndex(0);
    if (player == nullptr || *reinterpret_cast<game::PadState **>(player + game::player::kPadState) != pad) return;

    if (!active() || vr_menu::interactive()) {
        g_use_armed = false;
        g_use_was_down = false;
        return;
    }

    bool injected = false;

    // Suppress physical/stale RT so holding the VR activation trigger cannot
    // accidentally double-trigger the satellite minigame.
    pad->value[game::pad_id::kRT] = 0;

    // Left thumbstick -> CamPda panning (PlayerModePda_UpdateControls calls
    // Input_GetAxis(binding, 10, 9) and (0xb, 0xc) directly on pad bytes).
    const tracking::Vec2 move = apply_deadzone(tracking::command(tracking::Command::kMove));
    if (move.x < 0.0f) write_pad_byte(pad, game::pad_id::kMoveLeft, axis_to_byte(-move.x), &injected);
    else if (move.x > 0.0f) write_pad_byte(pad, game::pad_id::kMoveRight, axis_to_byte(move.x), &injected);
    if (move.y > 0.0f) write_pad_byte(pad, game::pad_id::kMoveUp, axis_to_byte(move.y), &injected);
    else if (move.y < 0.0f) write_pad_byte(pad, game::pad_id::kMoveDown, axis_to_byte(-move.y), &injected);

    // Holding hand's Use button -> 1-frame RT (0x14, BUTTON_ALT2_1) pulse for
    // mrxguisatellite minigame start & sector hit. Disarmed on entry until
    // released so a Use press that cycled onto the satellite cannot auto-fire.
    int hand = support_slot::held_hand();
    if (hand < 0) {
        const uint32_t human = *reinterpret_cast<const uint32_t *>(player + game::player::kHuman);
        find_held_trigger_designator(human, &hand);
    }
    const bool use = (hand >= 0) ? controls::use_down(hand) : false;
    if (!g_use_armed) {
        if (!use) g_use_armed = true;
        g_use_was_down = use;
    } else {
        const bool rising = use && !g_use_was_down;
        g_use_was_down = use;
        if (rising) {
            pad->value[game::pad_id::kRT] = 0xff;
            injected = true;
            MC2VR_LOG("satellite: %s hand Use -> pulsed RT (0x14)", hand == weapons::kLeftHand ? "left" : "right");
        }
    }

    if (injected) {
        game::g_PadAnyInput::set(1);
    }
}

}  // namespace mc2vr::satellite_designator
