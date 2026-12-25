// Torn-pose detector — see pose_tear.hpp.

#include "debug/pose_tear.hpp"

#include <safetyhook.hpp>

#include <atomic>
#include <cstdint>
#include <cstring>

#include "game/weapons.hpp"
#include "hooks/frame_tick.hpp"
#include "hooks/site.hpp"
#include "log.hpp"

namespace mc2vr::pose_tear {

namespace {

// Scene instance vtable 0x00bab0f0 slot 9: thiscall(inst, ctx, ?), `ret 8`;
// rebuilds only if ctx+7. ESI = inst from 0x004749a7 to the epilogue.
constexpr uintptr_t kSiteEntry = 0x00474990u;  // push ebp; mov ebp,esp; and esp,-16 (6 bytes)
constexpr uintptr_t kSiteExit = 0x00475039u;   // pop edi; pop esi; pop ebx; mov esp,ebp (also the skip's target)
constexpr uint32_t kInstPoseRecord = 0x1e4;    // -> record, +4 -> bones
constexpr uint32_t kInstBoneCount = 0x278;
constexpr uint32_t kBoneStride = 0x20;
constexpr uint32_t kBoneSerial = 0xc;
constexpr int kMaxBones = 256;
constexpr uint32_t kLogsPerWindow = 8;

bool g_enabled = false;
SafetyHookMid g_entry, g_exit;
std::atomic<uintptr_t> g_player_inst{0};

// The rebuild in flight on this thread (slot 9 runs as tasks, maybe on
// several threads).
struct Snapshot {
    uintptr_t inst;
    const uint8_t *bones;
    int n;
    uint32_t serial[kMaxBones];
};
thread_local Snapshot t_snap;

struct Counters {
    std::atomic<uint32_t> rebuilds{0}, changed{0};
};
Counters g_all, g_player;
std::atomic<uint32_t> g_player_max_bones{0}, g_logged{0}, g_skipped_big{0};

const uint8_t *bones_of(uintptr_t inst, int *n)
{
    const uint8_t *rec = *reinterpret_cast<const uint8_t *const *>(inst + kInstPoseRecord);
    if (rec == nullptr) return nullptr;
    const uint8_t *bones = *reinterpret_cast<const uint8_t *const *>(rec + 4);
    *n = *reinterpret_cast<const int32_t *>(inst + kInstBoneCount);
    return bones;
}

uint32_t serial_of(const uint8_t *bones, int i)
{
    return reinterpret_cast<const volatile uint32_t *>(bones + i * kBoneStride + kBoneSerial)[0];
}

void on_entry(safetyhook::Context &ctx)
{
    Snapshot &s = t_snap;
    s.inst = 0;
    const uint8_t *call_ctx = *reinterpret_cast<const uint8_t *const *>(ctx.esp + 4);
    if (call_ctx == nullptr || call_ctx[7] == 0) return;  // no rebuild this call
    int n = 0;
    const uint8_t *bones = bones_of(ctx.ecx, &n);
    if (bones == nullptr || n <= 0) return;
    if (n > kMaxBones) {
        g_skipped_big.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    s.inst = ctx.ecx;
    s.bones = bones;
    s.n = n;
    for (int i = 0; i < n; i++) s.serial[i] = serial_of(bones, i);
}

void on_exit(safetyhook::Context &ctx)
{
    Snapshot &s = t_snap;
    if (s.inst == 0 || s.inst != ctx.esi) return;
    const bool player = s.inst == g_player_inst.load(std::memory_order_relaxed);
    // A serial that moved while the rebuild read the bones: the publish wrote
    // them meanwhile. (Its parity means nothing: it is no seqlock, odd values
    // are as common at rest.)
    int changed = 0, first_changed = -1;
    for (int i = 0; i < s.n; i++) {
        const uint32_t now = serial_of(s.bones, i);
        if (now != s.serial[i]) {
            changed++;
            if (first_changed < 0) first_changed = i;
        }
    }
    Counters &c = player ? g_player : g_all;
    c.rebuilds.fetch_add(1, std::memory_order_relaxed);
    if (changed) c.changed.fetch_add(1, std::memory_order_relaxed);
    if (player && changed) {
        const uint32_t bad = (uint32_t)changed;
        uint32_t prev = g_player_max_bones.load(std::memory_order_relaxed);
        while (bad > prev && !g_player_max_bones.compare_exchange_weak(prev, bad, std::memory_order_relaxed)) {
        }
        if (g_logged.fetch_add(1, std::memory_order_relaxed) < kLogsPerWindow) {
            MC2VR_LOG("posetear: TORN player rebuild | instance %p frame %llu | %d bones: changed during the "
                      "rebuild %d (first %d)",
                      (void *)s.inst, (unsigned long long)hooks::frame_count(), s.n, changed, first_changed);
        }
    }
    s.inst = 0;
}

} // namespace

bool set_enabled(const char *value)
{
    if (strcmp(value, "on") == 0) g_enabled = true;
    else if (strcmp(value, "off") == 0) g_enabled = false;
    else return false;
    MC2VR_LOG("posetear: debug_pose_tear=%s", value);
    return true;
}

void install()
{
    if (!g_enabled) return;
    hooks::create_mid(g_entry, kSiteEntry, on_entry, "pose tear: slot 9 node-matrix rebuild entry");
    hooks::create_mid(g_exit, kSiteExit, on_exit, "pose tear: slot 9 node-matrix rebuild exit");
    MC2VR_LOG("posetear: installed 2 MidHooks (FUN_00474990 entry / epilogue)");
}

void observe_target(uint32_t handle)
{
    if (!g_enabled) return;
    g_player_inst.store(reinterpret_cast<uintptr_t>(game::Object_GetSceneInstance(handle)),
                        std::memory_order_relaxed);
}

void report_window()
{
    if (!g_enabled) return;
    const uint32_t pr = g_player.rebuilds.exchange(0), pc = g_player.changed.exchange(0),
                   ar = g_all.rebuilds.exchange(0), ac = g_all.changed.exchange(0),
                   mx = g_player_max_bones.exchange(0), big = g_skipped_big.exchange(0);
    g_logged.store(0);
    MC2VR_LOG("posetear: window | player %p rebuilds %u torn (changed) %u (max bones %u) | other instances "
              "rebuilds %u torn (changed) %u | skipped (> %d bones) %u",
              (void *)g_player_inst.load(), pr, pc, mx, ar, ac, kMaxBones, big);
}

} // namespace mc2vr::pose_tear
