// VR controls — see controls.hpp.

#include "vr/controls.hpp"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>

#include "game/player.hpp"
#include "log.hpp"
#include "vr/full_body.hpp"
#include "vr/tracking.hpp"
#include "vr/interaction.hpp"

namespace mc2vr::controls {

namespace {

// A semantic action of one hand as a logical pad id, while `when` holds
// (nullptr = always).
struct Binding {
    tracking::Action action;
    int hand;  // tracking's index: 0 left, 1 right
    int pad_id;
    bool (*when)();
    const char *label;  // the window log's name
};

// The right hand is suspended by a stock item: the interaction system left it
// to the game's own controls (the airstrike designator, a temporary weapon,
// vr/weapons_provider.cpp). VR slot guns are fired per hand by the
// interaction system, and feeding RT for them would make the stock
// controller also pull inv +0's trigger (docs/weapons.md "Two hands").
bool right_hand_stock_item()
{
    const interaction::Result &r = interaction::result();
    return r.active && r.hand[interaction::kRight].suspended.why == interaction::Suspension::kStockItem;
}

constexpr Binding kBindings[] = {
    {tracking::Action::kFire, 1, game::pad_id::kRT, right_hand_stock_item, "right fire -> RT (right hand: stock item)"},
};
constexpr int kCount = static_cast<int>(sizeof kBindings / sizeof kBindings[0]);

// Window stats (update thread writes, poller reads).
std::atomic<uint32_t> g_frames{0}, g_merged{0}, g_down[kCount] = {};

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
    for (int i = 0; i < kCount; i++) {
        const Binding &b = kBindings[i];
        if (b.when != nullptr && !b.when()) continue;
        uint8_t &v = pad->value[b.pad_id];
        v = std::max(v, to_byte(tracking::action(b.action, b.hand)));
        if (v > 0x80) g_down[i].fetch_add(1, std::memory_order_relaxed);
    }
}

void report_window()
{
    const uint32_t frames = g_frames.exchange(0);
    if (frames == 0) return;
    char downs[160] = "";
    size_t len = 0;
    for (int i = 0; i < kCount && len + 4 < sizeof downs; i++) {
        const int m = snprintf(downs + len, sizeof downs - len, " | %s down frames=%u", kBindings[i].label,
                               g_down[i].exchange(0));
        if (m > 0) len += (size_t)m < sizeof downs - len ? (size_t)m : sizeof downs - len - 1;
    }
    MC2VR_LOG("controls: player pad frames=%u merged=%u%s", frames, g_merged.exchange(0), downs);
}

} // namespace mc2vr::controls
