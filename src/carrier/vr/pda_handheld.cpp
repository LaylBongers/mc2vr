// Handheld VR PDA — see pda_handheld.hpp.

#include "vr/pda_handheld.hpp"

#include <windows.h>

#include <atomic>
#include <cstring>
#include <type_traits>

#include "game/animation.hpp"
#include "game/gui.hpp"
#include "game/hud.hpp"
#include "game/menu.hpp"
#include "game/objects.hpp"
#include "game/weapons.hpp"
#include "hooks/frame_tick.hpp"
#include "hooks/vr_components.hpp"
#include "log.hpp"
#include "vr/full_body.hpp"
#include "vr/gui_layers.hpp"
#include "vr/hud.hpp"
#include "vr/ui_pointer.hpp"
#include "vr/vec_math.hpp"
#include "vr/weapons.hpp"
#include "window_report.hpp"

namespace mc2vr::pda_handheld {

namespace {

using math::Quat;
using math::Vec3;

static_assert(std::is_trivially_copyable_v<ScreenPose>);

// Asset identity (assets/templates/pda/MC2VR PDA.toml).
constexpr const char *kPdaTemplateName = "MC2VR PDA";
constexpr uint32_t kPdaTemplateNameHash = game::bone_name_hash("MC2VR PDA");

// Retry delay after a failed spawn (frames).
constexpr uint64_t kRespawnFrames = 60;

// Config (conf pda_mode=handheld|screen; default handheld).
bool g_handheld_enabled = true;

// Cross-thread state.
std::atomic<bool> g_active{false};
std::atomic<DWORD> g_update_tid{0};

// Lock-free seqlock for WORLD-space screen pose (update thread writes, render thread reads).
std::atomic<uint32_t> g_pose_seq{0};
ScreenPose g_pose{};

// Update-thread state.
bool g_was_want = false;
bool g_unpaused_pda = false;
bool g_warned_template = false;
bool g_warned_display = false;
bool g_warned_model = false;
bool g_model_checked = false;
uint32_t g_model_hash = 0;

struct ModelState {
    uint32_t handle = 0;
    uint32_t parent = 0;
    uint32_t serial = 0;
    uint64_t lost_frame = 0;

    bool hp_resolved = false;
    bool link_has_grip = false;
    bool hp_error_logged = false;
    Vec3 attach_pos{};
    Quat attach_q{};
    Vec3 screen_pos{};
    Quat screen_q{};
    vr_components::VrDisplay display{};
};
ModelState g_pda{};

int32_t g_tagged_uid = -1;
const game::Widget *g_tagged_widget = nullptr;

int32_t g_bg_uid = -1;
game::Widget *g_bg_widget = nullptr;

uint32_t g_hidden_weapon = 0;

struct Window {
    uint64_t active_frames = 0;
    uint64_t seated_queued = 0;
    uint32_t spawns = 0;
    uint32_t removes = 0;
    uint32_t lost = 0;
    uint32_t failed = 0;
};
WindowReport<Window> g_window;

game::GuiWidgetTable *widget_table()
{
    const uint8_t *const mgr = game::g_GuiMgr::get();
    return mgr != nullptr ? *reinterpret_cast<game::GuiWidgetTable *const *>(mgr + game::kGuiMgrWidgetTable) : nullptr;
}

uint32_t current_human()
{
    uint32_t h = full_body::tracked_character();
    if (h == 0) h = full_body::seated_character();
    return h;
}

uint32_t resolve_template(const vr_components::VrDisplay **out_display = nullptr)
{
    using namespace game;
    const uint32_t tmpl = Template_FindByNameHash(kPdaTemplateNameHash);
    if (tmpl == 0) {
        if (!g_warned_template) {
            g_warned_template = true;
            MC2VR_LOG("pda_handheld: ERROR template \"%s\" (%08X) not found (mc2vr.wad stale?)", kPdaTemplateName,
                      kPdaTemplateNameHash);
        }
        return 0;
    }
    const auto *display = hooks::vr_components::find<vr_components::VrDisplay>(tmpl);
    if (display == nullptr) {
        if (!g_warned_display) {
            g_warned_display = true;
            MC2VR_LOG("pda_handheld: ERROR template \"%s\" (%08X) has no VrDisplay component (mc2vr.wad stale?)",
                      kPdaTemplateName, tmpl);
        }
        return 0;
    }
    if (!(display->screen_width > 0.0f && display->screen_height > 0.0f)) {
        if (!g_warned_display) {
            g_warned_display = true;
            MC2VR_LOG("pda_handheld: ERROR VrDisplay on \"%s\" (%08X) has invalid screen size (%.4f x %.4f)",
                      kPdaTemplateName, tmpl, display->screen_width, display->screen_height);
        }
        return 0;
    }
    if (out_display != nullptr) *out_display = display;
    return tmpl;
}

bool is_pda_flow()
{
    const uint8_t *const flow = game::g_GameFlowState::get();
    return flow != nullptr &&
           *reinterpret_cast<const uint32_t *>(flow + game::game_flow::kHashOffset) == game::game_flow::kPda;
}

game::Widget *resolve_pda_flash(game::GuiWidgetTable *table)
{
    if (table == nullptr || table->byUid == nullptr) return nullptr;
    if (const auto *const pda_player = static_cast<const uint8_t *>(game::g_PdaActivePlayer::get())) {
        const int32_t uid = *reinterpret_cast<const int32_t *>(pda_player + game::kPlayerPdaWidgetId);
        return game::widget_by_uid(table, uid);
    }
    // Fallback for PMC HQ interiors, where mrxguipda.Open sets nFakePlayerX != nil
    // and calls SetPlayerPDAWidget(owner, 0) while still calling
    // RegisterForPdaUpdate(oMapFlash.uId, true). OpenTransitInterface (oTransit)
    // sets neither global and stays in kInGame, so it falls back to the tethered panel.
    if (is_pda_flow()) {
        game::Widget *const w = game::g_PdaRegisteredWidget::get();
        if (w != nullptr && game::widget_by_uid(table, w->uId) == w) return w;
    }
    return nullptr;
}

void unpause_pda_world()
{
    if (!is_pda_flow()) return;
    if (game::g_WorldPaused::get() != 0) {
        game::g_WorldPaused::set(0);
        if (uint8_t *const sound = game::g_SoundSystem::get()) {
            // GameFlowPda_OnEnter arms +0x32 so SoundSystem_Update pauses world audio on
            // dt <= 0 and unpauses + clears +0x32 on dt > 0. Clear +0x32 only if
            // audio has not already been paused (+0x30/+0x31 == 0) so we neither
            // leave a stale arm after closing PDA nor strand already-paused audio.
            if (sound[game::sound_system::kPaused] == 0 && sound[game::sound_system::kPausedByFlow] == 0) {
                sound[game::sound_system::kPauseOnZeroDt] = 0;
            }
        }
        if (!g_unpaused_pda) {
            g_unpaused_pda = true;
            MC2VR_LOG("pda_handheld: unpaused world while handheld PDA active");
        }
    }
}

bool evaluate_want(uint32_t *out_human = nullptr, game::Widget **out_flash = nullptr, uint32_t *out_tmpl = nullptr)
{
    game::Widget *const flash = resolve_pda_flash(widget_table());
    const uint32_t human = current_human();
    if (out_human != nullptr) *out_human = human;
    if (out_flash != nullptr) *out_flash = flash;
    if (!g_handheld_enabled || !gui_layers::active() || flash == nullptr || human == 0) {
        if (out_tmpl != nullptr) *out_tmpl = 0;
        return false;
    }
    const uint32_t tmpl = resolve_template();
    if (out_tmpl != nullptr) *out_tmpl = tmpl;
    return tmpl != 0;
}

void publish_pose(const ScreenPose &sp)
{
    const uint32_t seq = g_pose_seq.load(std::memory_order_relaxed);
    g_pose_seq.store(seq + 1, std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_release);
    std::memcpy(&g_pose, &sp, sizeof(ScreenPose));
    g_pose_seq.store(seq + 2, std::memory_order_release);
}

// Extracts an orthonormal right-handed rigid frame (position + unit quaternion)
// from a 4x4 row-vector engine matrix (rows 0/1 = X/Y axes, row 3 = translation).
bool extract_rigid_frame(const float m[16], Vec3 *out_pos, Quat *out_q)
{
    Vec3 x = math::load3(&m[0]);
    Vec3 y = math::load3(&m[4]);
    if (!math::normalize(x, &x, 1e-4f)) return false;
    if (!math::normalize(math::reject(y, x), &y, 1e-4f)) return false;
    const Vec3 z = math::cross(x, y);
    *out_pos = math::load3(&m[12]);
    *out_q = math::normalized(math::quat_from_basis(x, y, z));
    return true;
}

void clear_instance()
{
    g_pda.handle = 0;
    g_pda.parent = 0;
    g_pda.hp_resolved = false;
    g_pda.link_has_grip = false;
    g_pda.hp_error_logged = false;
    g_pda.attach_pos = {};
    g_pda.attach_q = {};
    g_pda.screen_pos = {};
    g_pda.screen_q = {};
    g_pda.display = {};
}

uint32_t check_model_once(uint32_t tmpl)
{
    using namespace game;
    const uint32_t hash = Object_GetModelHash(tmpl);
    if (hash == 0) {
        if (!g_warned_model) {
            g_warned_model = true;
            MC2VR_LOG("pda_handheld: ERROR template \"%s\" (%08X) has no ModelName", kPdaTemplateName, tmpl);
        }
        return 0;
    }
    if (g_model_checked && g_model_hash == hash) return hash;
    const uint32_t key[2] = {hash, kResourceTypeModel};
    const uint32_t state = ResourcePackages_GetAssetState(g_ResourcePackages::get(), key, 3);
    if (state == kAssetInNoPackage) {
        fatal("pda_handheld: model %08X for template \"%s\" (%08X) is in no mounted package: mc2vr.wad missing or "
              "stale (build the mc2vr_wad target; launch.sh deploys it)",
              hash, kPdaTemplateName, tmpl);
    }
    g_model_hash = hash;
    g_model_checked = true;
    MC2VR_LOG("pda_handheld: verified template \"%s\" (%08X) model %08X (asset state %u)", kPdaTemplateName, tmpl,
              hash, state);
    return hash;
}

bool alive()
{
    using namespace game;
    return g_pda.handle != 0 &&
           ComponentStore_FindData(reinterpret_cast<const void *>(g_Store_SceneObject), g_pda.handle) != nullptr &&
           Object_GetModelHash(g_pda.handle) == g_model_hash;
}

void write_link(uint32_t human, uint32_t handle)
{
    using namespace game;
    PhysicalLinkRecord rec{};
    rec.parent_hash = human_hardpoint::kLeftPalm;
    rec.child = handle;
    Pose_SetIdentity(&rec.local, 0);
    math::store3(rec.local.pos, g_pda.attach_pos);
    rec.local.quat[0] = g_pda.attach_q.x;
    rec.local.quat[1] = g_pda.attach_q.y;
    rec.local.quat[2] = g_pda.attach_q.z;
    rec.local.quat[3] = g_pda.attach_q.w;
    rec.local.serial = ++g_pda.serial;
    Relation_Set(reinterpret_cast<const void *>(g_Rel_RuntimePhysicalLink), human, handle, handle, &rec);
    g_pda.link_has_grip = g_pda.hp_resolved;
}

// Resolves GripHardpoint (for attach_local = inverse(HP_VR_Grip)) and
// ScreenHardpoint from the spawned PDA instance once its model pose record is
// live, caching them for this spawn and updating RuntimePhysicalLink right away.
bool resolve_hardpoints()
{
    using namespace game;
    if (g_pda.hp_resolved) return true;
    if (g_pda.handle == 0) return false;

    const auto *display = hooks::vr_components::find<vr_components::VrDisplay>(g_pda.handle);
    if (display == nullptr) {
        if (!g_pda.hp_error_logged) {
            g_pda.hp_error_logged = true;
            MC2VR_LOG("pda_handheld: ERROR instance %08X has no VrDisplay component", g_pda.handle);
        }
        return false;
    }

    // Pose record first: Object_GetHardpointLocalMatrix resolves against it.
    if (PoseStore_GetOwnerObject(g_pda.handle) == nullptr) return false;

    alignas(16) float grip_m[16];
    alignas(16) float screen_m[16];
    const bool grip_ok = display->grip_hardpoint != 0 &&
                         Object_GetHardpointLocalMatrix(display->grip_hardpoint, g_pda.handle, grip_m) != 0;
    const bool screen_ok = display->screen_hardpoint != 0 &&
                           Object_GetHardpointLocalMatrix(display->screen_hardpoint, g_pda.handle, screen_m) != 0;
    if (!grip_ok || !screen_ok) {
        if (!g_pda.hp_error_logged) {
            g_pda.hp_error_logged = true;
            MC2VR_LOG("pda_handheld: ERROR missing hardpoints on %08X (grip %08X=%d, screen %08X=%d)", g_pda.handle,
                      display->grip_hardpoint, grip_ok ? 1 : 0, display->screen_hardpoint, screen_ok ? 1 : 0);
        }
        return false;
    }

    Vec3 gt{};
    Quat gq{};
    Vec3 st{};
    Quat sq{};
    if (!extract_rigid_frame(grip_m, &gt, &gq) || !extract_rigid_frame(screen_m, &st, &sq)) {
        if (!g_pda.hp_error_logged) {
            g_pda.hp_error_logged = true;
            MC2VR_LOG("pda_handheld: ERROR degenerate hardpoint matrix on %08X", g_pda.handle);
        }
        return false;
    }

    const Quat attach_q = math::conj(gq);
    const Vec3 attach_pos = -math::rotate(attach_q, gt);

    g_pda.display = *display;
    g_pda.attach_pos = attach_pos;
    g_pda.attach_q = attach_q;
    g_pda.screen_pos = st;
    g_pda.screen_q = sq;
    g_pda.hp_resolved = true;

    if (g_pda.parent != 0) {
        write_link(g_pda.parent, g_pda.handle);
    }

    MC2VR_LOG("pda_handheld: resolved VrDisplay on %08X: ScreenWidth=%.4f ScreenHeight=%.4f ScreenHardpoint=%08X "
              "GripHardpoint=%08X Interactive=%d | attach_local pos=(%.4f, %.4f, %.4f) quat=(%.4f, %.4f, %.4f, %.4f)",
              g_pda.handle, display->screen_width, display->screen_height, display->screen_hardpoint,
              display->grip_hardpoint, display->interactive, attach_pos.x, attach_pos.y, attach_pos.z, attach_q.x,
              attach_q.y, attach_q.z, attach_q.w);
    return true;
}

// Compute the PDA's exact world-space screen pose:
// palm_world x attach_local x screen_local.
bool read_world_screen_pose(uint32_t human, ScreenPose *out)
{
    if (!g_pda.hp_resolved) return false;

    alignas(16) float palm_m[16];
    if (game::Object_GetHardpointWorldMatrix(human, game::human_hardpoint::kLeftPalm, palm_m) < 1) return false;

    Vec3 palm_pos{};
    Quat palm_q{};
    if (!extract_rigid_frame(palm_m, &palm_pos, &palm_q)) return false;

    const Vec3 pda_world_pos = palm_pos + math::rotate(palm_q, g_pda.attach_pos);
    const Quat pda_world_q = math::normalized(palm_q * g_pda.attach_q);

    const Vec3 world_screen_center = pda_world_pos + math::rotate(pda_world_q, g_pda.screen_pos);
    const Quat world_screen_q = math::normalized(pda_world_q * g_pda.screen_q);

    out->center = world_screen_center;
    out->right = math::rotate(world_screen_q, Vec3{1.0f, 0.0f, 0.0f});
    out->up = math::rotate(world_screen_q, Vec3{0.0f, 1.0f, 0.0f});
    out->forward = math::rotate(world_screen_q, Vec3{0.0f, 0.0f, 1.0f});
    out->half_w = g_pda.display.screen_width * 0.5f;
    out->half_h = g_pda.display.screen_height * 0.5f;
    out->valid = true;
    return true;
}

void destroy_pda(const char *why)
{
    using namespace game;
    if (g_pda.handle == 0) return;
    if (alive()) {
        PhysicalLink_DetachChild(g_pda.handle);
        Object_DestroyPickup(g_pda.handle);
        g_window.w.removes++;
        MC2VR_LOG("pda_handheld: removed PDA %08X from %08X (%s)", g_pda.handle, g_pda.parent, why);
    }
    clear_instance();
}

bool spawn_pda(uint32_t human, uint32_t tmpl)
{
    using namespace game;
    void *const world = g_World::get();
    if (world == nullptr || tmpl == 0) return false;
    if (g_pda.lost_frame != 0 && hooks::frame_count() - g_pda.lost_frame < kRespawnFrames) return false;

    const uint32_t model_hash = check_model_once(tmpl);
    if (model_hash == 0) return false;

    alignas(16) float palm_m[16];
    if (Object_GetHardpointWorldMatrix(human, human_hardpoint::kLeftPalm, palm_m) < 1) return false;
    Vec3 palm_pos{};
    Quat palm_q{};
    if (!extract_rigid_frame(palm_m, &palm_pos, &palm_q)) return false;

    Pose spawn_pose{};
    Pose_SetIdentity(&spawn_pose, 0);
    math::store3(spawn_pose.pos, palm_pos);
    spawn_pose.quat[0] = palm_q.x;
    spawn_pose.quat[1] = palm_q.y;
    spawn_pose.quat[2] = palm_q.z;
    spawn_pose.quat[3] = palm_q.w;
    spawn_pose.serial++;

    const uint32_t handle = World_SpawnObject(world, tmpl, &spawn_pose, 0);
    if (handle == 0) {
        g_window.w.failed++;
        g_pda.lost_frame = hooks::frame_count();
        MC2VR_LOG("pda_handheld: ERROR spawn of template \"%s\" (%08X) failed (human %08X; mc2vr.wad stale?)",
                  kPdaTemplateName, tmpl, human);
        return false;
    }

    uint8_t *const so = ComponentStore_FindData(reinterpret_cast<const void *>(g_Store_SceneObject), handle);
    if (so != nullptr) so[kSceneObjectFlags] |= kSceneObjectDynamic;
    if (Object_GetModelHash(handle) != model_hash) {
        MC2VR_LOG("pda_handheld: ERROR template %08X spawned %08X with model %08X, expected %08X", tmpl, handle,
                  Object_GetModelHash(handle), model_hash);
    }

    clear_instance();
    g_pda.handle = handle;
    g_pda.parent = human;
    g_pda.lost_frame = 0;

    if (!resolve_hardpoints()) {
        write_link(human, handle);
    }

    g_window.w.spawns++;
    MC2VR_LOG("pda_handheld: spawned PDA %08X (template %08X, model %08X) on human %08X kLeftPalm (%08X)%s", handle,
              tmpl, model_hash, human, human_hardpoint::kLeftPalm, so != nullptr ? "" : " (no SceneObject record)");
    return true;
}

void untag_widget()
{
    if (g_tagged_uid < 0 || g_tagged_widget == nullptr) return;
    gui_layers::set_widget_layer(static_cast<uint32_t>(g_tagged_uid), g_tagged_widget, gui_layers::kNone);
    MC2VR_LOG("pda_handheld: untagged Flash widget uId %d (%p)", g_tagged_uid, static_cast<const void *>(g_tagged_widget));
    g_tagged_uid = -1;
    g_tagged_widget = nullptr;
}

void restore_bg(game::GuiWidgetTable *table)
{
    if (g_bg_uid < 0 || g_bg_widget == nullptr) return;
    if (game::widget_by_uid(table, g_bg_uid) == g_bg_widget) {
        g_bg_widget->skipDraw = 0;
        MC2VR_LOG("pda_handheld: restored backdrop widget uId %d (%p)", g_bg_uid, static_cast<const void *>(g_bg_widget));
    }
    g_bg_uid = -1;
    g_bg_widget = nullptr;
}

void restore_hidden_weapon()
{
    if (g_hidden_weapon == 0) return;
    if (uint8_t *const inst = game::Object_GetSceneInstance(g_hidden_weapon)) {
        *reinterpret_cast<uint16_t *>(inst + game::kInstanceFlags) &= ~static_cast<uint16_t>(1u);
    }
    MC2VR_LOG("pda_handheld: restored left-hand weapon %08X visibility", g_hidden_weapon);
    g_hidden_weapon = 0;
}

void deactivate(const char *why)
{
    if (g_unpaused_pda && is_pda_flow()) {
        game::g_WorldPaused::set(1);
        if (uint8_t *const sound = game::g_SoundSystem::get()) {
            sound[game::sound_system::kPauseOnZeroDt] = 1;
        }
        MC2VR_LOG("pda_handheld: restored world pause while still in PDA flow");
    }
    g_unpaused_pda = false;
    gui_layers::set_layer_wanted(gui_layers::kPda, false);
    untag_widget();
    restore_bg(widget_table());
    restore_hidden_weapon();
    destroy_pda(why);
    publish_pose(ScreenPose{});
    g_was_want = false;
}

// Walks RuntimePhysicalLink upward by child (matching AttachSys_OnLinkChanged
// at 0x004fd780) to find the unparented root ancestor (e.g. the vehicle while
// seated) for AttachSys_QueueRoot.
uint32_t attach_root(uint32_t handle)
{
    using namespace game;
    uint32_t cur = handle;
    for (int hop = 0; hop < 16; hop++) {
        const int slot =
            PoseStore_HandleToSlot(reinterpret_cast<const void *>(g_Rel_RuntimePhysicalLink_ChildTable), -1, cur);
        if (slot < 0) break;
        const uint32_t parent =
            g_Rel_RuntimePhysicalLink_Parents::get()[g_Rel_RuntimePhysicalLink_ChildSlots::get()[slot]];
        if (parent == 0 || parent == cur) break;
        cur = parent;
    }
    return cur;
}

void report()
{
    Window win;
    if (!g_window.take(&win)) return;
    if (g_pda.handle == 0 && win.active_frames == 0 && win.spawns == 0 && win.removes == 0 && win.lost == 0 &&
        win.failed == 0) {
        return;
    }
    MC2VR_LOG("pda_handheld: window active=%llu seatedQueued=%llu | spawns=%u removes=%u lost=%u failed=%u | "
              "now handle=%08X parent=%08X widget=%d bg=%d hiddenWeapon=%08X",
              (unsigned long long)win.active_frames, (unsigned long long)win.seated_queued, win.spawns, win.removes,
              win.lost, win.failed, g_pda.handle, g_pda.parent, g_tagged_uid, g_bg_uid, g_hidden_weapon);
}

}  // namespace

bool set_mode(const char *value)
{
    if (value == nullptr) return false;
    if (std::strcmp(value, "handheld") == 0) g_handheld_enabled = true;
    else if (std::strcmp(value, "screen") == 0) g_handheld_enabled = false;
    else return false;
    MC2VR_LOG("pda_handheld: pda_mode=%s", value);
    return true;
}

bool active()
{
    const DWORD tid = g_update_tid.load(std::memory_order_relaxed);
    if (tid != 0 && GetCurrentThreadId() == tid) {
        const bool now = evaluate_want();
        g_active.store(now, std::memory_order_release);
        return now;
    }
    return g_active.load(std::memory_order_acquire);
}

bool screen_pose(ScreenPose *out)
{
    if (out == nullptr) return false;
    for (int attempt = 0; attempt < 4; attempt++) {
        const uint32_t s0 = g_pose_seq.load(std::memory_order_acquire);
        if (s0 == 0 || (s0 & 1u) != 0) continue;
        ScreenPose tmp{};
        std::memcpy(&tmp, &g_pose, sizeof(ScreenPose));
        std::atomic_thread_fence(std::memory_order_acquire);
        if (g_pose_seq.load(std::memory_order_relaxed) == s0) {
            *out = tmp;
            return tmp.valid;
        }
    }
    *out = ScreenPose{};
    return false;
}

void on_frame()
{
    using namespace game;
    g_update_tid.store(GetCurrentThreadId(), std::memory_order_relaxed);
    report();

    uint32_t human = 0;
    Widget *flash = nullptr;
    uint32_t tmpl = 0;
    const bool want = evaluate_want(&human, &flash, &tmpl);
    g_active.store(want, std::memory_order_release);

    if (!want) {
        if (g_was_want || g_unpaused_pda || g_pda.handle != 0 || g_tagged_uid >= 0 || g_bg_uid >= 0 ||
            g_hidden_weapon != 0) {
            deactivate("PDA closed or untracked");
        } else {
            gui_layers::set_layer_wanted(gui_layers::kPda, false);
        }
        return;
    }

    g_was_want = true;
    g_window.w.active_frames++;
    unpause_pda_world();
    gui_layers::set_layer_wanted(gui_layers::kPda, true);

    // ---- Flash widget tagging & fullscreen backdrop (oBg) suppression ----
    GuiWidgetTable *const table = widget_table();
    const int32_t flash_uid = flash->uId;

    if (g_tagged_uid != flash_uid || g_tagged_widget != flash) {
        untag_widget();
        gui_layers::set_widget_layer(static_cast<uint32_t>(flash_uid), flash, gui_layers::kPda);
        g_tagged_uid = flash_uid;
        g_tagged_widget = flash;
        MC2VR_LOG("pda_handheld: tagged Flash widget uId %d (%p) -> kPda", flash_uid,
                  static_cast<const void *>(flash));
    }

    if (flash->parent != nullptr && table != nullptr) {
        if (g_bg_uid >= 0 && widget_by_uid(table, g_bg_uid) == g_bg_widget && g_bg_widget->parent == flash->parent) {
            g_bg_widget->skipDraw = 1;
        } else {
            restore_bg(table);
            if (table->byUid != nullptr) {
                for (int32_t uid = 0; uid <= table->lastUid; uid++) {
                    Widget *const w = table->byUid[uid];
                    if (w != nullptr && w != flash && w->parent == flash->parent && w->type == kWidgetImage &&
                        w->scaleMode != 0) {
                        w->skipDraw = 1;
                        g_bg_uid = w->uId;
                        g_bg_widget = w;
                        MC2VR_LOG("pda_handheld: suppressed backdrop widget uId %d (%p, scaleMode %d)", w->uId,
                                  static_cast<const void *>(w), w->scaleMode);
                        break;
                    }
                }
            }
        }
    } else {
        restore_bg(table);
    }

    // ---- Left-hand weapon hiding ----
    const uint32_t lw = weapons::held(human, weapons::kLeftHand).weapon;
    if (g_hidden_weapon != 0 && g_hidden_weapon != lw) {
        restore_hidden_weapon();
    }
    if (lw != 0) {
        if (uint8_t *const inst = Object_GetSceneInstance(lw)) {
            auto *const flags = reinterpret_cast<uint16_t *>(inst + kInstanceFlags);
            if (g_hidden_weapon == lw) {
                *flags |= 1u;
            } else if ((*flags & 1u) == 0) {
                *flags |= 1u;
                g_hidden_weapon = lw;
                MC2VR_LOG("pda_handheld: hid left-hand weapon %08X while PDA open", lw);
            }
        }
    }

    // ---- 3D PDA model lifecycle ----
    if (g_pda.handle != 0 && !alive()) {
        g_window.w.lost++;
        MC2VR_LOG("pda_handheld: PDA %08X was removed by the engine; respawning", g_pda.handle);
        clear_instance();
    }
    if (g_pda.handle != 0 && g_pda.parent != human) {
        destroy_pda("character changed");
    }
    if (g_pda.handle == 0) {
        spawn_pda(human, tmpl);
    } else if (!g_pda.hp_resolved) {
        resolve_hardpoints();
    }
}

void update_surface()
{
    g_update_tid.store(GetCurrentThreadId(), std::memory_order_relaxed);
    uint32_t human = 0;
    const bool want = evaluate_want(&human);
    g_active.store(want, std::memory_order_release);

    if (!want) {
        if (g_was_want || g_unpaused_pda) {
            // Left gameplay (e.g. Shell/Loading) without another Player_FrameUpdate.
            deactivate("inactive in mouse poll");
        } else {
            publish_pose(ScreenPose{});
        }
        return;
    }

    unpause_pda_world();

    if (g_pda.handle != 0 && !g_pda.hp_resolved) {
        resolve_hardpoints();
    }

    full_body::StageFrame sf{};
    ScreenPose sp{};
    if (!full_body::stage_frame(&sf) || !(sf.scale > 1e-4f) || !read_world_screen_pose(human, &sp)) {
        publish_pose(ScreenPose{});
        return;
    }

    if (g_pda.display.interactive != 0) {
        const Quat w2s = math::conj(sf.stage_to_world);
        const float inv_s = 1.0f / sf.scale;

        // Map the exact world-space screen pose into OpenXR STAGE space via the
        // posed eye anchor (sf.eye_world <-> sf.head.pos, scale sf.scale).
        // ui_pointer::Surface::forward points AWAY from viewer (front normal = -forward),
        // while ScreenPose::forward is the front normal (+Z of ScreenHardpoint, toward viewer).
        ui_pointer::Surface surf{};
        surf.id = kSurfaceId;
        surf.center = sf.head.pos + math::rotate(w2s, sp.center - sf.eye_world) * inv_s;
        surf.right = math::rotate(w2s, sp.right);
        surf.up = math::rotate(w2s, sp.up);
        surf.forward = -math::rotate(w2s, sp.forward);
        surf.half_w = sp.half_w * inv_s;
        surf.half_h = sp.half_h * inv_s;
        surf.gui_x1 = 0.0f;
        surf.gui_y1 = 0.0f;
        surf.gui_x2 = static_cast<float>(hud::kLayoutW);
        surf.gui_y2 = static_cast<float>(hud::kLayoutH);
        surf.hand_mask = 1u << 1;  // right hand only
        ui_pointer::add_surface(surf);
    }

    publish_pose(sp);
}

void on_before_attachments()
{
    using namespace game;
    if (g_pda.handle == 0 || !alive()) return;

    const uint32_t tracked = full_body::tracked_character();
    const uint32_t seated = full_body::seated_character();
    const uint32_t human = tracked != 0 ? tracked : seated;
    if (human == 0 || human != g_pda.parent) return;

    if (!g_pda.hp_resolved) {
        resolve_hardpoints();
    }
    const auto *link = static_cast<const PhysicalLinkRecord *>(
        Relation_FindRecord(reinterpret_cast<const void *>(g_Rel_RuntimePhysicalLink), g_pda.handle, human));
    if (link == nullptr || link->parent_hash != human_hardpoint::kLeftPalm ||
        (g_pda.hp_resolved && !g_pda.link_has_grip)) {
        write_link(human, g_pda.handle);
    }

    // Refresh published world-space ScreenPose from THIS frame's freshly posed
    // kLeftPalm so the Space::World cursor dot has zero-frame lag.
    ScreenPose sp{};
    if (read_world_screen_pose(human, &sp)) {
        publish_pose(sp);
    }

    // When seated, weapons::on_before_attachments() does not queue human (since
    // tracked_character() == 0). Walk RuntimePhysicalLink to the root ancestor
    // (the vehicle) and queue it so AttachSys updates the handheld PDA smoothly.
    if (tracked == 0 && seated != 0) {
        const uint32_t root = attach_root(human);
        Pose root_pose{};
        if (PoseStore_GetPoseByHandle(root, &root_pose)) {
            AttachSys_QueueRoot(&root_pose, root);
            g_window.w.seated_queued++;
        }
    }
}

void report_window() { g_window.request(); }

}  // namespace mc2vr::pda_handheld
