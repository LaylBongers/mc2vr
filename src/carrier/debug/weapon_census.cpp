// Weapon census — see weapon_census.hpp.

#include "debug/weapon_census.hpp"

#include <safetyhook.hpp>

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "debug/pe_image.hpp"
#include "game/animation.hpp"
#include "game/camera.hpp"
#include "game/lua.hpp"
#include "game/weapons.hpp"
#include "hooks/frame_tick.hpp"
#include "hooks/site.hpp"
#include "log.hpp"

namespace mc2vr::weapon_census {

namespace {

using namespace game;

bool g_enabled = false;

// ---- sites (all plaintext; docs/weapons.md frame placement) -----------------
constexpr uintptr_t kSiteContextAction = 0x006a093eu;  // call Player_SetContextAction: ESI player, EAX target, [esp] id
constexpr uintptr_t kSiteWeaponFire = 0x0051e690u;     // Weapon_Fire entry: [esp+4] weapon handle
constexpr uintptr_t kSiteOnLoaded = 0x00667160u;       // EquipmentLink_OnLoaded entry: [esp] return, [esp+4] human
constexpr uintptr_t kSiteAttachDispatch = 0x004c99bbu; // call AttachSys_DispatchTasks (FramePipeline)
constexpr uintptr_t kSiteWeaponSystem = 0x004c99cdu;   // call WeaponSystem_FrameUpdate (after AttachSys_Flush)
// The savegame's weapon path (docs/reverse_engineering/savegame.md).
constexpr uintptr_t kSiteSetAllWeapons = 0x005bf150u;  // LuaInventory_SetAllWeapons entry: [esp+4] L
constexpr uintptr_t kSiteSaveText = 0x005a3c30u;       // SaveGame_WriteSaveSingletonText entry (the SaveSingleton call)
constexpr uintptr_t kSiteLoad = 0x005a4510u;           // SaveGame_Load entry: [esp+8] name

// AttachSys_QueueRoot's queue (weapon_attachment.md).
constexpr uintptr_t kAttachQueueCount = 0x01174d58u;
constexpr uintptr_t kAttachQueueHandles = 0x00ed3578u;
constexpr int kAttachQueueMax = 1024;

constexpr uintptr_t kPlayerHuman = 0x20;    // u32 handle
constexpr uintptr_t kPlayerPadPtr = 0x40;   // the binding's (+0x38) pad state pointer
constexpr uintptr_t kPadHeld = 0x28;        // u64 held mask
constexpr int kIdRT = 0x14;

bool on_update_thread() { return GetCurrentThreadId() == hooks::update_thread_id(); }

uint8_t *find(uintptr_t store, uint32_t handle)
{
    if (handle == 0) return nullptr;
    return ComponentStore_FindData(reinterpret_cast<const void *>(store), handle);
}
template <class T>
T rd(const uint8_t *p, uintptr_t off)
{
    T v;
    memcpy(&v, p + off, sizeof(T));
    return v;
}

// ---- slot watch (poller thread) -------------------------------------------------

struct WatchedSlot {
    uint32_t thunk, slot;
    const char *what;
    uint32_t last;  // runtime value last logged (0 = not yet)
};
WatchedSlot g_slots[] = {
    // stolen-instruction slots (plaintext body behind a gate)
    {0x0051f026u, 0x024cd4dcu, "Weapon_FireShot prologue (gate 0x00563e93)", 0},
    {0x0052a29cu, 0x024d2da4u, "Inventory_AttachToHolster prologue (gate 0x004adbd0)", 0},
    {0x004fc6b6u, 0x024d3564u, "AttachSys_ComposeChildren prologue (gate 0x004cc7bd)", 0},
    {0x005293e6u, 0x024cd114u, "Human_PickupWeapon prologue (gate 0x00493591)", 0},
    // whole-function file-level VM stubs
    {0x0051df70u, 0x024dd324u, "Weapon_PullTrigger", 0},
    {0x0051f970u, 0x024db508u, "Weapon_Reload", 0},
    {0x0051f630u, 0x024d6d24u, "Weapon_DryFire", 0},
    {0x0051fec0u, 0x024dd1f8u, "Weapon_AddAmmo", 0},
    {0x00528850u, 0x024d5f80u, "Object_DestroyPickup", 0},
    {0x00527010u, 0x024d7800u, "Inventory_PickNextPrimary", 0},
    {0x00526a70u, 0x024d78bcu, "holster by hardpoint (0x00526a70)", 0},
    {0x004f2440u, 0x024d352cu, "FireShot owner event (0x004f2440)", 0},
    {0x006cdd10u, 0x024d5f98u, "human -> player? (0x006cdd10)", 0},
    {0x004246f0u, 0x024d720cu, "human-state getter in ApplyCommand (0x004246f0)", 0},
    {0x00688710u, 0x024d7c74u, "Hardpoint_Find", 0},
    {0x006886c0u, 0x024d6a6cu, "Object_GetHardpointLocalMatrix", 0},
    {0x00688640u, 0x024dd028u, "Object_GetHardpointWorldMatrix", 0},
    {0x004f32c1u, 0x024cd468u, "Object_QueueDestroy", 0},
    {0x0069cda8u, 0x024d33e8u, "ControllerPlayer_UpdateOnFoot mid-body jmp", 0},
    // relocated mutated native code (expected native)
    {0x00527310u, 0x024dbf18u, "Inventory_Unequip", 0},
    {0x00528180u, 0x024dbd38u, "Inventory_DetachWeapon", 0},
};

void watch_slots()
{
    for (WatchedSlot &w : g_slots) {
        uint32_t file = 0, run = 0;
        const bool hf = pe_image::read_file(w.slot, &file, 4);
        if (!pe_image::read_runtime(w.slot, &run, 4)) {
            MC2VR_LOG("weapons: slot %08X (%s) unreadable", w.slot, w.what);
            continue;
        }
        if (run == w.last) continue;
        uint8_t code[12] = {};
        pe_image::read_runtime(run, code, sizeof(code));
        MC2VR_LOG("weapons: slot thunk %08X slot %08X %s: runtime %08X (%s) file %08X%s%s | target bytes "
                  "%02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X frame %llu",
                  w.thunk, w.slot, w.what, run, pe_image::region_of(run), file, hf ? "" : "(?)",
                  hf && file == run ? " = file" : (w.last ? " CHANGED" : " PATCHED vs file"), code[0], code[1],
                  code[2], code[3], code[4], code[5], code[6], code[7], code[8], code[9], code[10], code[11],
                  (unsigned long long)hooks::frame_count());
        w.last = run;
    }
}

// ---- update-thread state ----------------------------------------------------------

std::atomic<uintptr_t> g_player{0};
int32_t g_ctx_id = 0;
uint32_t g_ctx_target = 0;

uint32_t g_inv_snap[10] = {};
bool g_inv_seen = false;
uint32_t g_held = 0;          // inv primary last frame
uint64_t g_held_probe_frame = 0;
std::atomic<bool> g_probe_request{false};  // set by the window report: re-probe the held weapon

// Trigger latency.
struct Latency {
    uint32_t presses, aim_ready, fired, no_fire;
    uint64_t sum_aim, sum_fire;
    uint32_t max_aim, max_fire;
    uint32_t held_frames, held_stance2, held_aimready, held_aimmode;
};
Latency g_lat{};
bool g_rt_prev = false;
uint64_t g_press_frame = 0;
bool g_press_aim_done = false, g_press_fire_done = false;
std::atomic<uint64_t> g_last_fire_frame{0};
std::atomic<uint32_t> g_last_fire_weapon{0};

// Weapon_Fire callers.
struct FireCaller {
    uint32_t ra, weapon;
    uint32_t calls;
};
constexpr int kMaxFireCallers = 16;
CRITICAL_SECTION g_fire_cs;
FireCaller g_fire[kMaxFireCallers];
int g_fire_n = 0;
uint32_t g_fire_dropped = 0;

// Attachment queue.
std::atomic<uint32_t> g_q_frames{0}, g_q_with_player{0}, g_q_max{0};

// ---- probes ------------------------------------------------------------------------

struct alignas(16) Mat {
    float m[16];
    const float *row(int i) const { return m + 4 * i; }
    const float *t() const { return m + 12; }
};

bool hp_world(uint32_t handle, uint32_t hash, Mat &out, int &count)
{
    count = 0;
    if (handle == 0 || hash == 0) return false;
    memset(&out, 0, sizeof(out));
    count = Object_GetHardpointWorldMatrix(handle, hash, out.m);
    return count > 0;
}
bool hp_local(uint32_t handle, uint32_t hash, Mat &out)
{
    if (handle == 0 || hash == 0) return false;
    memset(&out, 0, sizeof(out));
    return Object_GetHardpointLocalMatrix(hash, handle, out.m) != 0;
}

float dist(const float *a, const float *b)
{
    const float d[3] = {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
    return sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
}
// b's position in a's frame (rows = axes; scale divided out).
void local_in(const Mat &a, const float *p, float out[3])
{
    const float d[3] = {p[0] - a.t()[0], p[1] - a.t()[1], p[2] - a.t()[2]};
    for (int i = 0; i < 3; i++) {
        const float *r = a.row(i);
        const float l2 = r[0] * r[0] + r[1] * r[1] + r[2] * r[2];
        out[i] = l2 > 1e-12f ? (d[0] * r[0] + d[1] * r[1] + d[2] * r[2]) / l2 : 0.0f;
    }
}

void log_mat(const char *label, const Mat &m)
{
    MC2VR_LOG("weapons:   %s t=(%.3f %.3f %.3f) r0=(%.3f %.3f %.3f) r1=(%.3f %.3f %.3f) r2=(%.3f %.3f %.3f)", label,
              m.t()[0], m.t()[1], m.t()[2], m.m[0], m.m[1], m.m[2], m.m[4], m.m[5], m.m[6], m.m[8], m.m[9],
              m.m[10]);
}

// A weapon object's data (any owner).
void log_weapon_object(const char *label, uint32_t w)
{
    const uint8_t *rw = find(g_Store_RuntimeWeapon, w);
    const uint8_t *wc = find(g_Store_WeaponComponent, w);
    const uint8_t *eq = find(g_Store_Equipment, w);
    const uint8_t *wpb = find(g_Store_WeaponProjectileBase, w);
    const uint8_t *so = find(g_Store_SceneObject, w);
    char line[512];
    int k = snprintf(line, sizeof(line), "weapons: %s %08X (class %u)", label, w, w >> 30);
    if (rw) {
        k += snprintf(line + k, sizeof(line) - k, " | rw clip %u reserve %u f26 %04X f32 %04X owner %08X",
                      rd<uint16_t>(rw, runtime_weapon::kClip), rd<uint16_t>(rw, runtime_weapon::kReserve),
                      rd<uint16_t>(rw, runtime_weapon::kFlags26), rd<uint16_t>(rw, runtime_weapon::kFlags32),
                      rd<uint32_t>(rw, runtime_weapon::kOwner));
    } else {
        k += snprintf(line + k, sizeof(line) - k, " | no RuntimeWeapon");
    }
    if (eq) {
        k += snprintf(line + k, sizeof(line) - k, " | eq type %u class %08X local %08X remote %08X off %08X/%08X dual %u",
                      rd<uint32_t>(eq, equipment::kType), rd<uint32_t>(eq, equipment::kClass),
                      rd<uint32_t>(eq, equipment::kLocalHardpoint), rd<uint32_t>(eq, equipment::kRemoteHardpoint),
                      rd<uint32_t>(eq, equipment::kOffhandLocal), rd<uint32_t>(eq, equipment::kOffhandRemote),
                      rd<uint8_t>(eq, equipment::kDualWield));
    }
    if (wpb) {
        k += snprintf(line + k, sizeof(line) - k, " | wpb ammo %08X maxclip %u maxres %d ffr %u",
                      rd<uint32_t>(wpb, weapon_projectile_base::kAmmoTemplate),
                      rd<uint16_t>(wpb, weapon_projectile_base::kMaxClip),
                      rd<int16_t>(wpb, weapon_projectile_base::kMaxReserve),
                      rd<uint8_t>(wpb, weapon_projectile_base::kFireFromReticle));
    }
    if (wc) {
        k += snprintf(line + k, sizeof(line) - k, " | wc muzzle %08X maxaim %.3f/%.3f refire %.3f flags %08X",
                      rd<uint32_t>(wc, weapon_component::kMuzzleHash), rd<float>(wc, weapon_component::kMaxAimAngle),
                      rd<float>(wc, weapon_component::kMaxAimAngleAi), rd<float>(wc, weapon_component::kRefirePeriod),
                      rd<uint32_t>(wc, weapon_component::kFlags));
    }
    if (so && k > 0 && (size_t)k < sizeof(line)) {
        snprintf(line + k, sizeof(line) - k, " | so tmpl %08X f1a %02X f1b %02X", rd<uint32_t>(so, scene_object::kTemplate),
                 rd<uint8_t>(so, scene_object::kFlags1a), rd<uint8_t>(so, 0x1b));
    }
    MC2VR_LOG("%s", line);
}

// The held weapon's hardpoints (update thread, after AttachSys_Flush).
void probe_held(uint32_t human, uint32_t w)
{
    log_weapon_object("held", w);
    const uint8_t *eq = find(g_Store_Equipment, w);
    const uint8_t *wc = find(g_Store_WeaponComponent, w);
    if (!eq) return;
    const uint32_t remote = rd<uint32_t>(eq, equipment::kRemoteHardpoint);
    const uint32_t grip = rd<uint32_t>(eq, equipment::kLocalHardpoint);
    const uint32_t off_l = rd<uint32_t>(eq, equipment::kOffhandLocal);
    const uint32_t muzzle = wc ? rd<uint32_t>(wc, weapon_component::kMuzzleHash) : 0;

    Mat m_remote, m_grip, m_muzzle, l_grip, l_muzzle, l_off;
    int n_remote, n_grip, n_muzzle;
    const bool h_remote = hp_world(human, remote, m_remote, n_remote);
    const bool h_grip = hp_world(w, grip, m_grip, n_grip);
    const bool h_muzzle = hp_world(w, muzzle, m_muzzle, n_muzzle);
    MC2VR_LOG("weapons: hardpoints human %08X remote %08X n=%d | weapon grip %08X n=%d muzzle %08X n=%d", human, remote,
              n_remote, grip, n_grip, muzzle, n_muzzle);
    if (h_remote) log_mat("human remote (hand hardpoint) world", m_remote);
    if (h_grip) log_mat("weapon grip world", m_grip);
    if (h_muzzle) log_mat("weapon muzzle world", m_muzzle);
    if (h_remote && h_grip) MC2VR_LOG("weapons:   grip-to-hand-hardpoint distance %.4f m", dist(m_remote.t(), m_grip.t()));
    if (hp_local(w, grip, l_grip)) log_mat("grip in weapon space", l_grip);
    if (hp_local(w, muzzle, l_muzzle)) log_mat("muzzle in weapon space", l_muzzle);
    if (hp_local(w, off_l, l_off)) log_mat("offhand grip in weapon space", l_off);
    Pose wp{};
    if (PoseStore_GetPoseByHandle(w, &wp)) {
        MC2VR_LOG("weapons:   weapon pose-store pos (%.3f %.3f %.3f) quat (%.3f %.3f %.3f %.3f)", wp.pos[0], wp.pos[1],
                  wp.pos[2], wp.quat[0], wp.quat[1], wp.quat[2], wp.quat[3]);
    }

    // Candidate bone names as hardpoint hashes: does a bone name resolve, and
    // where is the hand hardpoint relative to the hand bone.
    static const char *const kBones[] = {"Bone_RHand", "Bone_RightHand", "Bone_R_Hand", "Bone_RForeArm",
                                         "Bone_LHand", "Bone_Head", "Bone_Chest", "Bone_Spine2"};
    for (const char *name : kBones) {
        Mat m;
        int n;
        const uint32_t h = bone_name_hash(name);
        if (!hp_world(human, h, m, n)) {
            MC2VR_LOG("weapons:   bone-name hardpoint %s (%08X): n=%d", name, h, n);
            continue;
        }
        float l[3] = {};
        if (h_remote) local_in(m, m_remote.t(), l);
        MC2VR_LOG("weapons:   bone-name hardpoint %s (%08X): n=%d t=(%.3f %.3f %.3f)%s hand-hardpoint in its frame "
                  "(%.3f %.3f %.3f) dist %.4f | axes dot r0 %.3f r1 %.3f r2 %.3f",
                  name, h, n, m.t()[0], m.t()[1], m.t()[2], h == remote ? " (== remote hash)" : "", l[0], l[1], l[2],
                  h_remote ? dist(m.t(), m_remote.t()) : -1.0f,
                  h_remote ? m.m[0] * m_remote.m[0] + m.m[1] * m_remote.m[1] + m.m[2] * m_remote.m[2] : 0.0f,
                  h_remote ? m.m[4] * m_remote.m[4] + m.m[5] * m_remote.m[5] + m.m[6] * m_remote.m[6] : 0.0f,
                  h_remote ? m.m[8] * m_remote.m[8] + m.m[9] * m_remote.m[9] + m.m[10] * m_remote.m[10] : 0.0f);
    }
}

void sample_inventory(uintptr_t player)
{
    const uint32_t human = *reinterpret_cast<const uint32_t *>(player + kPlayerHuman);
    if (human == 0) return;
    const uint8_t *inv = find(g_Store_RuntimeInventory, human);
    if (!inv) return;
    using namespace runtime_inventory;
    const uintptr_t offs[10] = {kPrimary, kSecondary, kObject08, kPrevPrimary, kPrevSecondary,
                                kPrevTempSecondary, kPendingPickup, kBusyWeapon, kNetAnimId, kFlags};
    uint32_t cur[10];
    for (int i = 0; i < 10; i++) cur[i] = i == 9 ? rd<uint8_t>(inv, offs[i]) : rd<uint32_t>(inv, offs[i]);
    if (!g_inv_seen || memcmp(cur, g_inv_snap, sizeof(cur)) != 0) {
        MC2VR_LOG("weapons: inventory human %08X primary %08X secondary %08X +08 %08X prevPrimary %08X prevSecondary "
                  "%08X prevTemp %08X pending %08X busy %08X +24 %08X flags %02X frame %llu",
                  human, cur[0], cur[1], cur[2], cur[3], cur[4], cur[5], cur[6], cur[7], cur[8], cur[9],
                  (unsigned long long)hooks::frame_count());
        memcpy(g_inv_snap, cur, sizeof(cur));
        g_inv_seen = true;
    }
    const uint32_t held = cur[0];
    if (held != g_held || (held && g_probe_request.exchange(false))) {
        if (held) probe_held(human, held);
        g_held = held;
        g_held_probe_frame = hooks::frame_count();
    }

    // Trigger latency and stance while RT is held.
    const uint8_t *hs = find(g_Store_HumanState, human);
    const uint16_t hflags = hs ? rd<uint16_t>(hs, human_state::kFlags) : 0;
    const uint8_t *pad = *reinterpret_cast<uint8_t *const *>(player + kPlayerPadPtr);
    bool rt = false;
    if (pad && !IsBadReadPtr(pad + kPadHeld, 8)) rt = (rd<uint64_t>(pad, kPadHeld) >> kIdRT) & 1;
    const uint64_t frame = hooks::frame_count();
    if (rt && !g_rt_prev && held) {
        if (g_press_frame && !g_press_fire_done) g_lat.no_fire++;
        g_lat.presses++;
        g_press_frame = frame;
        g_press_aim_done = g_press_fire_done = false;
    }
    if (rt && held) {
        g_lat.held_frames++;
        g_lat.held_stance2 += (hflags & 3) == 2;
        g_lat.held_aimready += (hflags & human_state::kAimReady) != 0;
        g_lat.held_aimmode += hs && (rd<uint8_t>(hs, human_state::kAimMode) & 1);
    }
    if (g_press_frame && !g_press_aim_done && (hflags & human_state::kAimReady)) {
        const uint32_t d = (uint32_t)(frame - g_press_frame);
        g_press_aim_done = true;
        g_lat.aim_ready++;
        g_lat.sum_aim += d;
        g_lat.max_aim = std::max(g_lat.max_aim, d);
    }
    // Weapon_Fire runs later in the frame (WeaponSystem_FrameUpdate): the last
    // recorded fire of the held weapon, from a previous frame.
    const uint64_t lf = g_last_fire_frame.load(std::memory_order_relaxed);
    if (g_press_frame && !g_press_fire_done && lf >= g_press_frame && g_last_fire_weapon.load() == held) {
        const uint32_t d = (uint32_t)(lf - g_press_frame);
        g_press_fire_done = true;
        g_lat.fired++;
        g_lat.sum_fire += d;
        g_lat.max_fire = std::max(g_lat.max_fire, d);
    }
    g_rt_prev = rt;
}

// ---- hooks ----------------------------------------------------------------------

SafetyHookMid g_mid_ctx, g_mid_fire, g_mid_loaded, g_mid_dispatch, g_mid_weapons;

void ctx_mid(safetyhook::Context &ctx)
{
    const uintptr_t player = ctx.esi;
    if (player == 0 || *reinterpret_cast<const uint32_t *>(player + kPlayerHuman) == 0) return;
    if (g_player.load() == 0) {
        MC2VR_LOG("weapons: primary player %p human %08X frame %llu", (void *)player,
                  *reinterpret_cast<const uint32_t *>(player + kPlayerHuman), (unsigned long long)hooks::frame_count());
        g_player.store(player);
    }
    if (player != g_player.load()) return;
    const int32_t id = *reinterpret_cast<const int32_t *>(ctx.esp);
    const uint32_t target = ctx.eax;
    if (id == g_ctx_id && target == g_ctx_target) return;
    g_ctx_id = id;
    g_ctx_target = target;
    MC2VR_LOG("weapons: context action %d target %08X frame %llu", id, target, (unsigned long long)hooks::frame_count());
    if ((id == 2 || id == 3) && target) log_weapon_object(id == 2 ? "prompt PickupWeapon" : "prompt TakeAmmo", target);
}

void fire_mid(safetyhook::Context &ctx)
{
    const uint32_t ra = *reinterpret_cast<const uint32_t *>(ctx.esp);
    const uint32_t weapon = *reinterpret_cast<const uint32_t *>(ctx.esp + 4);
    g_last_fire_weapon.store(weapon, std::memory_order_relaxed);
    g_last_fire_frame.store(hooks::frame_count(), std::memory_order_relaxed);
    EnterCriticalSection(&g_fire_cs);
    int i = 0;
    for (; i < g_fire_n; i++) {
        if (g_fire[i].ra == ra && g_fire[i].weapon == weapon) break;
    }
    if (i == g_fire_n) {
        if (g_fire_n == kMaxFireCallers) {
            g_fire_dropped++;
            LeaveCriticalSection(&g_fire_cs);
            return;
        }
        g_fire[g_fire_n++] = FireCaller{ra, weapon, 0};
    }
    g_fire[i].calls++;
    LeaveCriticalSection(&g_fire_cs);
}

void loaded_mid(safetyhook::Context &ctx)
{
    const uint32_t *sp = reinterpret_cast<const uint32_t *>(ctx.esp);
    char where[96];
    describe_code_address((void *)(uintptr_t)sp[0], where, sizeof(where));
    MC2VR_LOG("weapons: EquipmentLink_OnLoaded ran for %08X, caller %s, frame %llu", sp[1], where,
              (unsigned long long)hooks::frame_count());
}

void dispatch_mid(safetyhook::Context &)
{
    if (!on_update_thread()) return;
    const uintptr_t player = g_player.load();
    if (player == 0) return;
    const uint32_t human = *reinterpret_cast<const uint32_t *>(player + kPlayerHuman);
    int n = *reinterpret_cast<const int *>(kAttachQueueCount);
    if (n < 0) n = 0;
    if (n > kAttachQueueMax) n = kAttachQueueMax;
    const uint32_t *h = reinterpret_cast<const uint32_t *>(kAttachQueueHandles);
    bool found = false;
    for (int i = 0; i < n && !found; i++) found = h[i] == human;
    g_q_frames.fetch_add(1, std::memory_order_relaxed);
    if (found) g_q_with_player.fetch_add(1, std::memory_order_relaxed);
    uint32_t m = g_q_max.load(std::memory_order_relaxed);
    if ((uint32_t)n > m) g_q_max.store((uint32_t)n, std::memory_order_relaxed);
}

void weapons_mid(safetyhook::Context &)
{
    if (!on_update_thread()) return;
    const uintptr_t player = g_player.load();
    if (player) sample_inventory(player);
}


// ---- savegame weapon path ---------------------------------------------------------

// The Lua caller's "chunk:line: " (luaL_where(L, 1)), popped again.
void lua_where(LuaState *L, char *out, size_t n)
{
    out[0] = 0;
    LuaValue *const top = L->top;
    luaL_where(L, 1);
    if (L->top == top + 1 && top->tt == kLuaString && top->value != 0) {
        snprintf(out, n, "%s", reinterpret_cast<const char *>(top->value + kLuaStringChars));
    }
    L->top = top;
}

// One value: a handle (light userdata) with its Equipment type and in-hand /
// VR slot state for the human, a number, a table's array part (one level).
void append_value(char *buf, size_t n, const LuaValue &v, uint32_t human, bool nested)
{
    const size_t len = strlen(buf);
    if (len + 1 >= n) return;
    char *p = buf + len;
    const size_t room = n - len;
    switch (v.tt) {
    case kLuaNil: snprintf(p, room, " nil"); break;
    case kLuaBoolean: snprintf(p, room, " %s", v.value ? "true" : "false"); break;
    case kLuaNumber: {
        float f;
        memcpy(&f, &v.value, sizeof(f));
        snprintf(p, room, " %g", f);
        break;
    }
    case kLuaLightUserdata: {
        const uint8_t *eq = find(g_Store_Equipment, v.value);
        const uint8_t *link =
            human != 0 ? static_cast<const uint8_t *>(Relation_FindRecord(
                             reinterpret_cast<const void *>(g_Rel_RuntimeEquipmentLink), v.value, human))
                       : nullptr;
        char extra[48] = "";
        if (link != nullptr) {
            const bool vr = rd<uint16_t>(link, equipment_link::kPadding + 1) == 0x5652;
            snprintf(extra, sizeof(extra), ",flags %02X%s%d", link[equipment_link::kFlags], vr ? ",vr slot " : ",slot? ",
                     vr ? link[equipment_link::kPadding] : 0);
        }
        snprintf(p, room, " %08X(%s%s)", v.value, eq == nullptr ? "no equipment" : rd<uint32_t>(eq, 0) == 0 ? "primary" : "secondary",
                 extra);
        break;
    }
    case kLuaTable: {
        if (nested || v.value == 0) {
            snprintf(p, room, " {table}");
            break;
        }
        const auto *t = reinterpret_cast<const uint8_t *>(v.value);
        const int size = rd<int>(t, lua_table::kSizeArray);
        const auto *arr = rd<const LuaValue *>(t, lua_table::kArray);
        snprintf(p, room, " {[%d]", size);
        for (int i = 0; i < size && i < 16 && arr != nullptr; i++) append_value(buf, n, arr[i], human, true);
        const size_t l2 = strlen(buf);
        if (l2 + 2 < n) snprintf(buf + l2, n - l2, " }");
        break;
    }
    default: snprintf(p, room, " tt%d:%08X", v.tt, v.value); break;
    }
}

void lmid_set_all_weapons(safetyhook::Context &ctx)
{
    auto *L = *reinterpret_cast<LuaState **>(ctx.esp + 4);
    const uint32_t ra = *reinterpret_cast<const uint32_t *>(ctx.esp);
    char where[128], caller[96], args[1024] = "";
    lua_where(L, where, sizeof(where));
    describe_code_address((void *)(uintptr_t)ra, caller, sizeof(caller));
    const int nargs = static_cast<int>(L->top - L->base);
    const uint32_t human = nargs >= 1 && L->base[0].tt == kLuaLightUserdata ? L->base[0].value : 0;
    for (int i = 0; i < nargs && i < 8; i++) append_value(args, sizeof(args), L->base[i], 0, false);
    MC2VR_LOG("weapons: Lua SetAllWeapons(%d args:%s) human %08X, script %s, caller %s | frame %llu", nargs, args,
              human, where[0] ? where : "?", caller, (unsigned long long)hooks::frame_count());
}

void lmid_save_text(safetyhook::Context &ctx)
{
    char caller[96];
    describe_code_address((void *)(uintptr_t) * reinterpret_cast<const uint32_t *>(ctx.esp), caller, sizeof(caller));
    MC2VR_LOG("weapons: SaveGame_WriteSaveSingletonText (save table built now), caller %s | frame %llu", caller,
              (unsigned long long)hooks::frame_count());
}

void lmid_load(safetyhook::Context &ctx)
{
    char caller[96];
    describe_code_address((void *)(uintptr_t) * reinterpret_cast<const uint32_t *>(ctx.esp), caller, sizeof(caller));
    const char *name = *reinterpret_cast<const char *const *>(ctx.esp + 8);
    MC2VR_LOG("weapons: SaveGame_Load(\"%s\"), caller %s | frame %llu", name != nullptr ? name : "(null)", caller,
              (unsigned long long)hooks::frame_count());
}

SafetyHookMid g_mid_set_all, g_mid_save_text, g_mid_load;

} // namespace

void on_get_all_weapons(void *lua, uint32_t human, bool skip_temporary, const uint32_t *stock, int stock_in_hand,
                        bool vr, const void *result, int count)
{
    if (!g_enabled) return;
    auto *L = static_cast<LuaState *>(lua);
    char where[128], before[256] = "", after[1024] = "";
    lua_where(L, where, sizeof(where));
    for (int i = 0; i < 12; i++) {
        if (stock[i] == 0) continue;
        const size_t len = strlen(before);
        snprintf(before + len, sizeof(before) - len, " %s%d:%08X%s", i < 6 ? "p" : "s", i < 6 ? i : i - 6, stock[i],
                 i == stock_in_hand ? "*" : "");
    }
    const auto *v = static_cast<const LuaValue *>(result);
    for (int i = 0; i < count && i < 16; i++) append_value(after, sizeof(after), v[i], human, false);
    MC2VR_LOG("weapons: Lua GetAllWeapons(%08X%s)%s, script %s: walk [%s ] -> returned [%s ] | frame %llu", human,
              skip_temporary ? ", skip temporary" : "", vr ? " (VR player: slot order)" : "", where[0] ? where : "?",
              before, after, (unsigned long long)hooks::frame_count());
}


bool set_enabled(const char *value)
{
    if (strcmp(value, "on") == 0) g_enabled = true;
    else if (strcmp(value, "off") == 0) g_enabled = false;
    else return false;
    MC2VR_LOG("weapons: debug_weapon_census=%s", value);
    return true;
}

void install()
{
    if (!g_enabled) return;
    if (!pe_image::open()) fatal("weapons: cannot open/parse the exe image");
    InitializeCriticalSection(&g_fire_cs);
    hooks::create_mid(g_mid_ctx, kSiteContextAction, ctx_mid, "weapons: Player_SetContextAction call site");
    hooks::create_mid(g_mid_fire, kSiteWeaponFire, fire_mid, "weapons: Weapon_Fire entry");
    hooks::create_mid(g_mid_loaded, kSiteOnLoaded, loaded_mid, "weapons: EquipmentLink_OnLoaded entry");
    hooks::create_mid(g_mid_dispatch, kSiteAttachDispatch, dispatch_mid, "weapons: AttachSys_DispatchTasks call site");
    hooks::create_mid(g_mid_weapons, kSiteWeaponSystem, weapons_mid, "weapons: WeaponSystem_FrameUpdate call site");
    hooks::create_mid(g_mid_set_all, kSiteSetAllWeapons, lmid_set_all_weapons, "weapons: LuaInventory_SetAllWeapons entry");
    hooks::create_mid(g_mid_save_text, kSiteSaveText, lmid_save_text, "weapons: SaveGame_WriteSaveSingletonText entry");
    hooks::create_mid(g_mid_load, kSiteLoad, lmid_load, "weapons: SaveGame_Load entry");
    MC2VR_LOG("weapons: 8 MidHooks installed");
}

void report_window()
{
    if (!g_enabled) return;
    watch_slots();

    EnterCriticalSection(&g_fire_cs);
    uint32_t total = 0;
    for (int i = 0; i < g_fire_n; i++) total += g_fire[i].calls;
    MC2VR_LOG("weapons: Weapon_Fire window calls=%u callers=%d dropped=%u", total, g_fire_n, g_fire_dropped);
    for (int i = 0; i < g_fire_n; i++) {
        if (g_fire[i].calls == 0) continue;
        char where[96];
        describe_code_address((void *)(uintptr_t)g_fire[i].ra, where, sizeof(where));
        MC2VR_LOG("weapons:   Weapon_Fire ra=%s (VA %08X) weapon %08X%s calls=%u", where, g_fire[i].ra,
                  g_fire[i].weapon, g_fire[i].weapon == g_held ? " (held)" : "", g_fire[i].calls);
        g_fire[i].calls = 0;
    }
    g_fire_dropped = 0;
    LeaveCriticalSection(&g_fire_cs);

    // Update-thread aggregates, read without a lock (a window boundary may
    // split one frame's increments; fine for a census).
    const Latency l = g_lat;
    g_lat = Latency{};
    MC2VR_LOG("weapons: trigger presses %u | to aim-ready n=%u avg %.1f max %u frames | to Weapon_Fire n=%u avg %.1f "
              "max %u frames | presses without fire %u | RT-held frames %u: stance2 %u aim-ready %u aim-mode %u",
              l.presses, l.aim_ready, l.aim_ready ? (double)l.sum_aim / l.aim_ready : 0.0, l.max_aim, l.fired,
              l.fired ? (double)l.sum_fire / l.fired : 0.0, l.max_fire, l.no_fire, l.held_frames, l.held_stance2,
              l.held_aimready, l.held_aimmode);
    MC2VR_LOG("weapons: attach queue frames %u with player's human %u, max queued %u", g_q_frames.exchange(0),
              g_q_with_player.exchange(0), g_q_max.exchange(0));
    static uint32_t windows = 0;
    if (++windows % 3 == 0) g_probe_request.store(true);  // re-probe the held weapon's hardpoints every 30 s
}

} // namespace mc2vr::weapon_census
