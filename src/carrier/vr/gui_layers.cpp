// See gui_layers.hpp.

#include "vr/gui_layers.hpp"

#include <windows.h>

#include <atomic>
#include <cstring>

#include "game/gui.hpp"
#include "game/hud.hpp"
#include "game/pg_primitive.hpp"
#include "log.hpp"
#include "vr/hud.hpp"

namespace mc2vr::gui_layers {

namespace {

constexpr const char *kNames[kCount] = {"", "gun_left", "gun_right"};
constexpr const char *kTextureNames[kCount] = {"", "mc2vr_gun_left", "mc2vr_gun_right"};

// ---- tags ----
// One tag per entry, packed so the build thread reads it in one atomic load
// (i386: 8-byte atomics are lock-free): low 32 bits the widget, high 32 bits
// uId (24 bits) | layer << 24. 0 = free. Written by the update thread only
// (the script binding), read by the build thread.
constexpr int kMaxTags = 32;
constexpr uint32_t kMaxUid = 0x00ffffffu;
std::atomic<uint64_t> g_tags[kMaxTags] = {};
std::atomic<int> g_tag_end{0};  // entries [0, end) may be in use
static_assert(std::atomic<uint64_t>::is_always_lock_free);

uint64_t pack(uint32_t uid, const void *widget, Layer layer)
{
    return (uint64_t)(uint32_t)(uintptr_t)widget | ((uint64_t)(uid | ((uint32_t)layer << 24)) << 32);
}
const void *tag_widget(uint64_t t)
{
    return (const void *)(uintptr_t)(uint32_t)t;
}
uint32_t tag_uid(uint64_t t)
{
    return (uint32_t)(t >> 32) & kMaxUid;
}
Layer tag_layer(uint64_t t)
{
    return (Layer)(uint8_t)(t >> 56);
}

const game::GuiWidgetTable *widget_table()
{
    const uint8_t *const mgr = game::g_GuiMgr::get();
    return mgr != nullptr ? *reinterpret_cast<game::GuiWidgetTable *const *>(mgr + game::kGuiMgrWidgetTable)
                          : nullptr;
}

// ---- build / publish ----
Published g_building[kCount] = {};
bool g_built[kCount] = {};

SRWLOCK g_lock = SRWLOCK_INIT;
Published g_published[kCount] = {};
const void *g_published_base = nullptr;

// Build-thread counters for the 10 s summary.
uint64_t g_window_start = 0;
uint32_t g_publishes = 0, g_layer_builds[kCount] = {};

} // namespace

Layer layer_by_name(const char *name)
{
    if (name == nullptr) return kNone;
    for (int i = kNone + 1; i < kCount; i++) {
        if (std::strcmp(name, kNames[i]) == 0) return (Layer)i;
    }
    return kNone;
}

const char *layer_name(Layer layer)
{
    return layer < kCount ? kNames[layer] : "?";
}

const char *texture_name(Layer layer)
{
    return layer < kCount ? kTextureNames[layer] : "";
}

bool active()
{
    return hud::layout_16x9();
}

void set_widget_layer(uint32_t uid, const void *widget, Layer layer)
{
    if (uid > kMaxUid || widget == nullptr || layer >= kCount) return;
    // Drop tags whose widget is gone from its uId slot (destroyed / slot
    // reused). The update thread owns the widget table.
    const game::GuiWidgetTable *const table = widget_table();
    int end = kMaxTags;
    int free_slot = -1, own_slot = -1;
    for (int i = 0; i < end; i++) {
        const uint64_t t = g_tags[i].load(std::memory_order_relaxed);
        if (t != 0 && game::widget_by_uid(table, (int32_t)tag_uid(t)) != tag_widget(t)) {
            g_tags[i].store(0, std::memory_order_release);
            MC2VR_LOG("gui_layers: dropped the stale tag of uId %u (%s)", tag_uid(t), layer_name(tag_layer(t)));
            continue;
        }
        if (t == 0) {
            if (free_slot < 0) free_slot = i;
        } else if (tag_uid(t) == uid) {
            own_slot = i;
        }
    }
    if (own_slot >= 0) {
        g_tags[own_slot].store(layer == kNone ? 0 : pack(uid, widget, layer), std::memory_order_release);
    } else if (layer != kNone) {
        if (free_slot < 0) {
            if (end == kMaxTags) {
                MC2VR_LOG("gui_layers: tag table full (%d); uId %u not tagged %s", kMaxTags, uid, layer_name(layer));
                return;
            }
            free_slot = end;
        }
        g_tags[free_slot].store(pack(uid, widget, layer), std::memory_order_release);
    }
    // The scanned range: up to the last entry in use.
    end = 0;
    for (int i = 0; i < kMaxTags; i++) {
        if (g_tags[i].load(std::memory_order_relaxed) != 0) end = i + 1;
    }
    g_tag_end.store(end, std::memory_order_release);
}

Layer own_layer(uint32_t uid, const void *widget)
{
    const int end = g_tag_end.load(std::memory_order_acquire);
    for (int i = 0; i < end; i++) {
        const uint64_t t = g_tags[i].load(std::memory_order_acquire);
        if (t != 0 && tag_widget(t) == widget && tag_uid(t) == (uid & kMaxUid)) return tag_layer(t);
    }
    return kNone;
}

bool any_tags()
{
    return g_tag_end.load(std::memory_order_acquire) > 0;
}

void on_layer_built(Layer layer, uint32_t first, uint32_t end, const Rect &root)
{
    if (layer == kNone || layer >= kCount) return;
    if (g_built[layer]) {
        // A second emission in one build (another view): its records aren't
        // contiguous with the first's; only the first range is published.
        static bool logged = false;
        if (!logged) {
            logged = true;
            MC2VR_LOG("gui_layers: layer %s built twice in one frame; the second range [%u, %u) isn't published",
                      layer_name(layer), first, end);
        }
        return;
    }
    g_built[layer] = true;
    g_building[layer] = Published{first, end, root};
    g_layer_builds[layer]++;
    static int logged[kCount] = {};
    if (logged[layer] < 3) {
        logged[layer]++;
        MC2VR_LOG("gui_layers: %s built: records [%u, %u), root rect (%.1f, %.1f)-(%.1f, %.1f)", layer_name(layer),
                  first, end, root.x1, root.y1, root.x2, root.y2);
    }
}

void on_publish()
{
    AcquireSRWLockExclusive(&g_lock);
    for (int i = 0; i < kCount; i++) g_published[i] = g_building[i];
    g_published_base = game::g_PrimitiveBase::get();
    ReleaseSRWLockExclusive(&g_lock);
    for (int i = 0; i < kCount; i++) {
        g_building[i] = Published{};
        g_built[i] = false;
    }

    g_publishes++;
    const uint64_t now = GetTickCount64();
    if (g_window_start == 0) g_window_start = now;
    if (now - g_window_start >= 10000) {
        if (any_tags() || g_layer_builds[kGunLeft] != 0 || g_layer_builds[kGunRight] != 0) {
            MC2VR_LOG("gui_layers: publishes=%u, built %s=%u %s=%u, tags=%d, active=%d", g_publishes,
                      kNames[kGunLeft], g_layer_builds[kGunLeft], kNames[kGunRight], g_layer_builds[kGunRight],
                      g_tag_end.load(std::memory_order_relaxed), active() ? 1 : 0);
        }
        g_window_start = now;
        g_publishes = 0;
        for (uint32_t &n : g_layer_builds) n = 0;
    }
}

void published(Published (&out)[kCount])
{
    AcquireSRWLockShared(&g_lock);
    for (int i = 0; i < kCount; i++) out[i] = g_published[i];
    const void *const base = g_published_base;
    ReleaseSRWLockShared(&g_lock);
    // Only the list being drawn (as hud::begin_frame checks).
    if (base != game::g_PrimitiveBase::get()) {
        for (int i = 0; i < kCount; i++) out[i] = Published{};
    }
}

} // namespace mc2vr::gui_layers
