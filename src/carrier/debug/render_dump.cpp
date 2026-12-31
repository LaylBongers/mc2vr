#include "debug/render_dump.hpp"
#include "debug/prof.hpp"
#include "debug/prof_scopes.hpp"

#include <safetyhook.hpp>

#include <windows.h>

#include <cstdint>
#include <cstring>

#include "vr/head_hide.hpp"
#include "vr/seat_view.hpp"
#include "vr/steering_wheel.hpp"
#include "vr/steering_wheel_object.hpp"
#include "vr/hand_panels.hpp"
#include "vr/pda_handheld.hpp"
#include "vr/gui_layer_targets.hpp"
#include "vr/satellite_feed.hpp"
#include "vr/view_fade.hpp"
#include "vr/cull_frustum.hpp"
#include "vr/first_person.hpp"
#include "vr/controls.hpp"
#include "vr/grab_rings.hpp"
#include "vr/interaction.hpp"
#include "vr/weapons.hpp"
#include "vr/full_body.hpp"
#include "vr/room_scale.hpp"
#include "vr/crouch.hpp"
#include "vr/tracking.hpp"
#include "vr/poser_link.hpp"
#include "game/addresses.h"
#include "hooks/site.hpp"
#include "vr/hud.hpp"
#include "vr/ui_compositor.hpp"
#include "vr/ui_pointer.hpp"
#include "vr/vr_menu.hpp"
#include "vr/adaptation.hpp"
#include "vr/atlas_once.hpp"
#include "vr/msaa.hpp"
#include "vr/world_markers.hpp"
#include "vr/eye_replay.hpp"
#include "vr/render_outputs.hpp"
#include "vr/render_size.hpp"
#include "vr/reversed_z.hpp"
#include "hooks/frame_tick.hpp"
#include "log.hpp"
#include "build_census.hpp"
#include "vr/pacing.hpp"
#include "vr/view_rewrite.hpp"
#include "vr/camera_table.hpp"
#include "watch.hpp"
#include "crash_log.hpp"
#include "debug/camera_census.hpp"
#include "debug/gameplay_census.hpp"
#include "debug/vm_dump.hpp"
#include "debug/gui_census.hpp"
#include "debug/material_census.hpp"
#include "debug/depth_census.hpp"
#include "debug/light_census.hpp"
#include "vr/occlusion_queries.hpp"
#include "reimpl/render/bloom_emit_passes.hpp"
#include "hooks/linear_scene.hpp"
#include "reimpl/render/sky_emit.hpp"
#include "reimpl/render/spatial_grid.hpp"
#include "reimpl/render/submit_to_gpu.hpp"
#include "reimpl/render/view_objects.hpp"
#include "reimpl/render/fit_shadow_cascades.hpp"
#include "hooks/shader_reimpl.hpp"

namespace mc2vr::render {

namespace {

// ---- state (MidHook handlers: main thread; poller: own thread) ----------

constexpr uint32_t OPCODE_COUNT = 27; // cmp eax,0x1a
constexpr uint32_t VIEW_AGG_MAX = 96; // indices observed up to 82+ at runtime
constexpr uint32_t POLL_MS = 250;
constexpr uint32_t REPORT_POLLS = 10 * 1000 / POLL_MS;

// Leaked by design (same teardown reasoning as the device hooks).
SafetyHookMid g_view_mid;
SafetyHookMid g_endofframe_mid; // FrameTick slot-4 call site
HANDLE g_poller_thread = nullptr;
volatile LONG g_poller_run = 0;

// Command histogram (window).
uint64_t g_cmd_hist[OPCODE_COUNT] = {};
uint64_t g_cmd_total = 0;

// View aggregation (window).
struct ViewAgg {
    uint32_t idx;
    uint32_t type;
    uint64_t count;
};
ViewAgg g_views[VIEW_AGG_MAX] = {};
uint32_t g_view_distinct = 0;
uint64_t g_view_submits = 0;      // total loop iterations
uint64_t g_view_frames = 0;       // frames with >=1 view submission
uint64_t g_agg_frame = UINT64_MAX;
uint32_t g_vpf_cur = 0;
uint32_t g_vpf_min = 0;
uint32_t g_vpf_max = 0;
uint32_t g_view_list_head = 0;    // DAT_00d29e60 = ACTIVE-VIEW LIST HEAD INDEX (not a count; link = ViewEntry+0x4, negative = end)

// g_RenderShell slot 4/5 claim test.
uint64_t g_slot4_calls = 0;
bool g_slot4_logged = false;

// Queue counters (poller). prodA (base+0x10) is a RING POSITION, not a
// cumulative counter: observed values wrap inside 0..capacity-1 — track
// raw min/max/last per window, no delta arithmetic. prodB (base+0x14) read
// raw (observed constant 0 in gameplay so far).
uint32_t g_queue_elem = 0;
uint32_t g_queue_cap = 0;
uint32_t g_prod_a_last = 0, g_prod_a_min = 0xffffffff, g_prod_a_max = 0;
uint32_t g_prod_b_last = 0;
uint64_t g_queue_changed_polls = 0;

// ---- MidHook handlers -----------------------------------------------------

// RenderQueue_SubmitWorldPackets per-view loop head: ESI = view index,
// ECX = view type (WORD), EAX = byte offset. Entry = table + EAX.
void view_midhook(safetyhook::Context &ctx)
{
    const uint32_t idx = (uint32_t)ctx.esi;
    const uint32_t type = ctx.ecx & 0xffff;
    const uint8_t *entry = (const uint8_t *)(MC2_VIEW_TABLE + (uintptr_t)ctx.eax);

    g_view_submits++;

    // Culling-watch: identify the view entry whose camera fields get
    // hardware-watched (debug_watch; no-op when disabled). EBX = the frame-ctx
    // object (callee-saved from function entry — plate), needed for the
    // staged-block targets.
    watch::on_view(idx, type, entry, (uintptr_t)ctx.ebx);

    // Per-frame bookkeeping keyed on the FrameTick counter.
    const uint64_t frame = hooks::frame_count();
    if (frame != g_agg_frame) {
        if (g_agg_frame != UINT64_MAX && g_vpf_cur > 0) {
            g_view_frames++;
        }
        g_agg_frame = frame;
        g_vpf_cur = 0;
        g_view_list_head = *(const uint32_t *)0x00d29e60u; // active-view list head index (corrected; formerly mislabeled tableCount)
    }
    g_vpf_cur++;
    if (g_vpf_cur > g_vpf_max) {
        g_vpf_max = g_vpf_cur;
    }
    if (g_vpf_min == 0 || g_vpf_cur < g_vpf_min) {
        g_vpf_min = g_vpf_cur;
    }

    // Distinct (idx, type) aggregation — small linear scan.
    uint32_t i = 0;
    for (; i < g_view_distinct; i++) {
        if (g_views[i].idx == idx) {
            if (g_views[i].type != type) {
                g_views[i].type = type; // type changed — keep latest
            }
            g_views[i].count++;
            break;
        }
    }
    if (i == g_view_distinct && g_view_distinct < VIEW_AGG_MAX) {
        g_views[g_view_distinct++] = {idx, type, 1};
    }
}

// ---- g_RenderShell slot 4/5 call sites ---------------------------------------
// MidHooks at GameShell_FrameTick's two per-frame virtual calls on
// g_RenderShell (slot 5 PostUpdateHook, slot 4 EndOfFrameHook — both the
// shared no-op VirtHook_NoOp). Installed at attach; they run at exactly the
// point the old vtable claim's handlers did (just before the no-op call),
// without depending on the object's vptr (no reinit-reinstall risk).

void endofframe_midhook(safetyhook::Context &)
{
    g_slot4_calls++;
    if (!g_slot4_logged) {
        g_slot4_logged = true;
        MC2VR_LOG("EndOfFrameHook call site (g_RenderShell slot 4) hit, frame=%llu",
                  (unsigned long long)hooks::frame_count());
    }
}

// ---- poller thread ------------------------------------------------------------

void report_window()
{
    // Keep the crash logger on top of any filter the game installed since.
    crash_log::reassert();

    // Views line.
    MC2VR_LOG("views: submits=%llu frames-with-views=%llu views/frame min=%u max=%u "
              "listHead=%u distinct=%u",
              (unsigned long long)g_view_submits, (unsigned long long)g_view_frames,
              g_vpf_min, g_vpf_max, g_view_list_head, g_view_distinct);
    if (g_view_distinct > 0) {
        char list[640];
        int n = 0;
        uint32_t shown = g_view_distinct < 12 ? g_view_distinct : 12;
        for (uint32_t i = 0; i < shown && n < (int)sizeof(list) - 32; i++) {
            n += _snprintf(list + n, sizeof(list) - n, " idx%u:t%u:%llu", g_views[i].idx,
                           g_views[i].type, (unsigned long long)g_views[i].count);
        }
        if (g_view_distinct > shown) {
            n += _snprintf(list + n, sizeof(list) - n, " ...(%u more)",
                           g_view_distinct - shown);
        }
        list[n] = '\0';
        MC2VR_LOG("view list:%s", list);
    }

    // Histogram line — nonzero bins only.
    {
        char hist[768];
        int n = 0;
        uint64_t nonzero = 0;
        for (uint32_t op = 0; op < OPCODE_COUNT; op++) {
            if (g_cmd_hist[op] > 0 && n < (int)sizeof(hist) - 24) {
                n += _snprintf(hist + n, sizeof(hist) - n, " %02u=%llu", op,
                               (unsigned long long)g_cmd_hist[op]);
                nonzero++;
            }
        }
        hist[n] = '\0';
        MC2VR_LOG("cmds: total=%llu in window (%u opcodes active):%s",
                  (unsigned long long)g_cmd_total, (uint32_t)nonzero,
                  nonzero ? hist : " (stream empty — no world packets?)");
    }

    // Slots + queue line. prodA is a ring position: raw window stats only.
    MC2VR_LOG("slots: endOfFrame=%llu postUpdate=%llu | queue: elem=%u cap=%u "
              "prodA last=%u min=%u max=%u prodB=%u changedPolls=%llu",
              (unsigned long long)g_slot4_calls, (unsigned long long)hooks::post_update_calls(),
              g_queue_elem, g_queue_cap, g_prod_a_last, g_prod_a_min, g_prod_a_max,
              g_prod_b_last, (unsigned long long)g_queue_changed_polls);

    // Reset window aggregates.
    for (uint32_t op = 0; op < OPCODE_COUNT; op++) {
        g_cmd_hist[op] = 0;
    }
    g_cmd_total = 0;
    g_view_submits = 0;
    g_view_frames = 0;
    g_vpf_min = 0;
    g_vpf_max = 0;
    for (uint32_t i = 0; i < g_view_distinct; i++) {
        g_views[i] = {0, 0, 0};
    }
    g_view_distinct = 0;
    g_prod_a_min = 0xffffffff;
    g_prod_a_max = 0;
    g_queue_changed_polls = 0;

    view_rewrite::report_window();
    pacing::report_window();
    msaa::report_window();
    hud::report_window();
    ui_compositor::report_window();
    ui_pointer::report_window();
    vr_menu::report_window();
    gui_layer_targets::report_window();
    satellite_feed::report_window();
    world_markers::report_window();
    gui_census::report_window();
    material_census::report_window();
    depth_census::report_window();
    light_census::report_window();
    camera_table::report_window();
    cull_frustum::report_window();
    reimpl::shadow_fit_report_window();
    reimpl::sky_report_window();
    reimpl::view_objects_report_window();
    reimpl::grid_query_report_window();
    reimpl::submit_report_window();
    reimpl::bloom_report_window();
    adaptation::report_window();
    atlas_once::report_window();
    hooks::shader_reimpl::report_window();
    hooks::linear_scene::report_window();
    first_person::report_window();
    full_body::report_window();
    head_hide::report_window();
    room_scale::report_window();
    crouch::report_window();
    controls::report_window();
    interaction::report_window();
    grab_rings::report_window();
    weapons::report_window();
    tracking::report_window();
    poser_link::report_window();
    occlusion_queries::report_window();
    build_census::report_window();
    eye_replay::report_window();
    render_outputs::report_window();
    seat_view::report_window();
    steering_wheel::report_window();
    steering_wheel_object::report_window();
    hand_panels::report_window();
    pda_handheld::report_window();
    view_fade::report_window();
    reversed_z::report_window();
    render_size::report_window();
    watch::report_window();
    camera_census::report_window();
    gameplay_census::report_window();
    vmdump::report_window();
}



DWORD WINAPI poller_thread(LPVOID)
{
    // One-time reads of the constant fields (after carrier init they are set).
    g_queue_elem = *(const uint32_t *)(MC2_G_RENDERQUEUE + 0x4);
    g_queue_cap = *(const uint32_t *)(MC2_G_RENDERQUEUE + 0x8);
    uint32_t polls = 0;

    while (InterlockedCompareExchange(&g_poller_run, 1, 1)) {
        Sleep(POLL_MS);
        crash_log::watchdog_tick();  // HANG: reports (crash_log.hpp)

        // Culling-watch: one-time DR0-3 arm once a target view exists
        // (per-thread DRs cannot be set from the watching thread itself).
        watch::poll();
        prof::poll();  // debug_trace: dump triggers (hitch, Ctrl+F11) and writing

        const uint32_t a = *(const uint32_t *)(MC2_G_RENDERQUEUE + 0x10);
        const uint32_t b = *(const uint32_t *)(MC2_G_RENDERQUEUE + 0x14);
        if (a != g_prod_a_last || b != g_prod_b_last) {
            g_queue_changed_polls++;
        }
        g_prod_a_last = a;
        g_prod_b_last = b;
        if (a < g_prod_a_min) {
            g_prod_a_min = a;
        }
        if (a > g_prod_a_max) {
            g_prod_a_max = a;
        }

        if (++polls >= REPORT_POLLS) {
            polls = 0;
            report_window();
        }
    }
    return 0;
}

// ---- install ----------------------------------------------------------------

void install_mid(SafetyHookMid &storage, uintptr_t target, safetyhook::MidHookFn fn,
                 const char *name)
{
    hooks::create_mid(storage, target, fn, name);
    MC2VR_LOG("installed %s MidHook @ %p", name, (void *)target);
}

} // namespace

void on_render_command(const uint32_t *cmd)
{
    gui_census::on_command(cmd);
    const uint32_t op = cmd[0];
    if (op < OPCODE_COUNT) {
        g_cmd_hist[op]++;
    }
    g_cmd_total++;
}

void install_early()
{
    // View aggregation (and the debug_watch view tap).
    install_mid(g_view_mid, MC2_SUBMITVIEW_LOOP_LEA, view_midhook, "SubmitWorldPackets view loop");

    // FrameTick's g_RenderShell slot-4 call site: hit counter (the slot-5
    // site is the IPC event drain, hooks/frame_tick.cpp).
    install_mid(g_endofframe_mid, MC2_FRAMETICK_ENDOFFRAME_SITE, endofframe_midhook,
                "FrameTick EndOfFrameHook call site");


    // Optional scene -> draw-record build census (mc2vr.conf debug_build_census=on).
    build_census::install();
    // debug_trace: scopes inside the scene build (debug/prof_scopes.hpp).
    prof_scopes::install();
    // Optional gameplay census (mc2vr.conf debug_gameplay_census=on).
    gameplay_census::install();
}

void install_late()
{
    // Queue counter poller.
    InterlockedExchange(&g_poller_run, 1);
    g_poller_thread = CreateThread(nullptr, 0, poller_thread, nullptr, 0, nullptr);
    if (!g_poller_thread) {
        fatal("queue poller thread creation failed (%lu)", GetLastError());
    }
}

} // namespace mc2vr::render
