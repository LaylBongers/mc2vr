// VR controls — see controls.hpp.

#include "vr/controls.hpp"

#include <algorithm>
#include <atomic>
#include <cstdint>

#include "game/player.hpp"
#include "log.hpp"
#include "vr/full_body.hpp"
#include "vr/tracking.hpp"
#include "vr/weapons.hpp"

namespace mc2vr::controls {

namespace {

constexpr int kGunHand = 1;  // right: RT for a weapon VR doesn't fire (the designator)

// Window stats (update thread writes, poller reads).
std::atomic<uint32_t> g_frames{0}, g_merged{0}, g_rt_down{0};

uint8_t to_byte(float v)
{
    if (!(v > 0.0f)) return 0;
    if (v >= 1.0f) return 255;
    return (uint8_t)(v * 255.0f + 0.5f);
}

} // namespace

void on_pad_bytes(game::PadState *pad)
{
    uint8_t *player = game::Player_GetByIndex(0);
    if (player == nullptr || *reinterpret_cast<uint32_t *>(player + game::player::kHuman) == 0) return;
    if (*reinterpret_cast<game::PadState **>(player + game::player::kPadState) != pad) return;
    g_frames.fetch_add(1, std::memory_order_relaxed);
    // The controllers drive the character only while its body follows them.
    if (full_body::tracked_character() == 0) return;
    g_merged.fetch_add(1, std::memory_order_relaxed);

    // VR owns firing (docs/weapons.md "Two hands"): each hand's trigger fires
    // that hand's VR slot gun through the per-hand trigger module
    // (vr/weapons.cpp), so RT isn't fed: the stock controller would pull the
    // trigger of inv +0 (the active gun) as well. Only a weapon VR doesn't
    // handle (the airstrike designator, a temporary weapon in hand) still
    // fires through RT. A gamepad's own RT is left as it is.
    if (!weapons::stock_trigger()) return;
    uint8_t &rt = pad->value[game::pad_id::kRT];
    rt = std::max(rt, to_byte(tracking::trigger(kGunHand)));
    if (rt > 0x80) g_rt_down.fetch_add(1, std::memory_order_relaxed);
}

void report_window()
{
    const uint32_t frames = g_frames.exchange(0);
    if (frames == 0) return;
    MC2VR_LOG("controls: player pad frames=%u merged=%u | RT down frames (temporary weapon only)=%u", frames, g_merged.exchange(0),
              g_rt_down.exchange(0));
}

} // namespace mc2vr::controls
