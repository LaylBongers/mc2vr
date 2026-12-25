#include "init.hpp"

#include <windows.h>

#include "build_lock.h"
#include "vr/hud.hpp"
#include "vr/msaa.hpp"
#include "vr/world_markers.hpp"
#include "vr/cull_frustum.hpp"
#include "vr/first_person.hpp"
#include "vr/controls.hpp"
#include "vr/full_body.hpp"
#include "vr/head_hide.hpp"
#include "hooks/frame_tick.hpp"
#include "hooks/install.hpp"
#include "hooks/shader_reimpl.hpp"
#include "vr/device_params.hpp"
#include "vr/eye_replay.hpp"
#include "vr/render_outputs.hpp"
#include "vr/render_size.hpp"
#include "vr/adaptation.hpp"
#include "game/addresses.h"
#include "log.hpp"
#include "mod_data.hpp"

#include "crash_log.hpp"
#include "debug/render_dump.hpp"
#include "debug/prof.hpp"
#include "debug/build_census.hpp"
#include "debug/occlusion_off.hpp"
#include "debug/cull_probe.hpp"
#include "debug/camera_census.hpp"
#include "debug/gameplay_census.hpp"
#include "debug/weapon_nodes.hpp"
#include "debug/skeleton_dump.hpp"
#include "debug/pose_tear.hpp"
#include "debug/watch.hpp"
#include "vr/view_rewrite.hpp"
#include "vr/camera_table.hpp"
#include "debug/vm_dump.hpp"
#include "sha256.h"
#include "debug/gui_census.hpp"
#include "debug/material_census.hpp"
#include "debug/depth_census.hpp"
#include "debug/light_census.hpp"
#include "debug/prof_gpu.hpp"
#include "debug/prof_samples.hpp"
#include "debug/prof_waits.hpp"
#include "vr/pacing.hpp"
#include "vr/poser_link.hpp"
#include "vr/player_calibration.hpp"
#include "vr/steering_wheel.hpp"
#include "vr/gun_panels.hpp"
#include "vr/xr_session.hpp"
#include "reimpl/render/sampler_states.hpp"
#include "reimpl/render/shadow_surfaces.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace mc2vr {

// Numeric conf values: true and *out set only on a clean, fully-consumed
// parse; otherwise logs and leaves the setting alone.
static bool parse_double(const char *key, const char *value, double *out)
{
    char *end = nullptr;
    const double v = strtod(value, &end);
    if (end == value || end[0] != 0) {
        MC2VR_LOG("conf: %s=%s not a number, ignored", key, value);
        return false;
    }
    *out = v;
    return true;
}

static bool parse_count(const char *key, const char *value, uint32_t *out)
{
    char *end = nullptr;
    const long n = strtol(value, &end, 10);
    if (end == value || end[0] != 0 || n < 0) {
        MC2VR_LOG("conf: %s=%s not a count, ignored", key, value);
        return false;
    }
    *out = (uint32_t)n;
    return true;
}

// Read <deploy dir>/mc2vr.conf (next to this DLL). Simple
// key=value lines, '#' comments, whitespace-tolerant. Unknown keys are
// logged and ignored; unknown values leave the default (off). The file is
// deployed with the DLL (launch.sh): missing is fatal.
static void load_conf()
{
    wchar_t wpath[MAX_PATH];
    if (swprintf(wpath, MAX_PATH, L"%lsmc2vr.conf", mod_data::carrier_dir()) < 0) {
        fatal("conf: the conf path is too long");
    }

    FILE *f = _wfopen(wpath, L"rb");
    if (f == nullptr) {
        fatal("conf: %ls missing (launch.sh deploys it)", wpath);
    }
    char line[512];
    while (fgets(line, sizeof(line), f) != nullptr) {
        char *hash = strchr(line, '#');
        if (hash != nullptr) {
            *hash = '\0';
        }
        char *eq = strchr(line, '=');
        if (eq == nullptr) {
            continue;
        }
        *eq = '\0';
        char *key = line;
        char *value = eq + 1;
        // trim
        while (*key == ' ' || *key == '\t') key++;
        while (*value == ' ' || *value == '\t') value++;
        char *end = key + strlen(key);
        while (end > key && (end[-1] == ' ' || end[-1] == '\t' ||
                             end[-1] == '\r' || end[-1] == '\n')) {
            *--end = '\0';
        }
        end = value + strlen(value);
        while (end > value && (end[-1] == ' ' || end[-1] == '\t' ||
                               end[-1] == '\r' || end[-1] == '\n')) {
            *--end = '\0';
        }
        if (strcmp(key, "debug_view_identity") == 0) {
            // Decomposition oracle (view_rewrite.cpp): rebuild with the game's
            // own camera instead of the per-eye HMD rewrite.
            if (!view_rewrite::set_identity_oracle(value)) {
                MC2VR_LOG("conf: debug_view_identity=%s not recognized (use on|off)", value);
            }
        } else if (strcmp(key, "hud_distance") == 0) {
            // HUD layer distance in metres (vr/hud.hpp, docs/hud.md).
            if (!hud::set_distance(value)) {
                MC2VR_LOG("conf: hud_distance=%s not recognized (metres, 0.3-20)", value);
            }
        } else if (strcmp(key, "marker_size") == 0) {
            // World-marker height in degrees (vr/world_markers.hpp, docs/hud.md).
            if (!world_markers::set_size(value)) {
                MC2VR_LOG("conf: marker_size=%s not recognized (degrees, 0.5-30)", value);
            }
        } else if (strcmp(key, "hud_size") == 0) {
            // HUD layer width in degrees (vr/hud.hpp, docs/hud.md).
            if (!hud::set_size(value)) {
                MC2VR_LOG("conf: hud_size=%s not recognized (degrees, 10-120)", value);
            }
        } else if (strcmp(key, "shadow_resolution") == 0) {
            // Shadow atlas cascade edge (reimpl/render/shadow_surfaces.hpp,
            // docs/shadows.md): 1024 (stock), 2048 or 4096. Must precede device creation.
            if (!reimpl::set_shadow_resolution(value)) {
                MC2VR_LOG("conf: shadow_resolution=%s not recognized (use 1024|2048|4096)", value);
            }
        } else if (strcmp(key, "anisotropic_filtering") == 0) {
            // Anisotropic filtering level for mipmapped asset textures
            // (reimpl/render/sampler_states.hpp, docs/texture_filtering.md):
            // off (stock), 2, 4, 8 or 16 (default).
            if (!reimpl::set_anisotropic_filtering(value)) {
                MC2VR_LOG("conf: anisotropic_filtering=%s not recognized (use off|2|4|8|16)", value);
            }
        } else if (strcmp(key, "shading") == 0) {
            // The look (hooks/shader_reimpl.hpp, docs/shaders.md,
            // docs/post_modern.md): classic (the game's shading and post chain)
            // or modern (physically based, linear pipeline). Must precede device
            // creation.
            if (!hooks::shader_reimpl::set_shading(value)) {
                MC2VR_LOG("conf: shading=%s not recognized (use classic|modern)", value);
            }
        } else if (strcmp(key, "msaa") == 0) {
            // Scene MSAA sample count (vr/msaa.hpp, docs/msaa.md). Must
            // precede the first render-target setup.
            if (!msaa::set_samples(value)) {
                MC2VR_LOG("conf: msaa=%s not recognized (use off|2|4|8)", value);
            }
        } else if (strcmp(key, "debug_gui_census") == 0) {
            // Draw-time view of the GUI records every 30 s (log-only;
            // debug/gui_census.hpp). Must precede the hook installs.
            if (!gui_census::set_enabled(value)) {
                MC2VR_LOG("conf: debug_gui_census=%s not recognized (use on|clouds|off)", value);
            }
        } else if (strcmp(key, "debug_depth_census") == 0) {
            // The depth state at the device, logical -> physical, per surface and
            // caller (log only; debug/depth_census.hpp).
            if (!depth_census::set_enabled(value)) {
                MC2VR_LOG("conf: debug_depth_census=%s not recognized (use on|off)", value);
            }
        } else if (strcmp(key, "debug_material_census") == 0) {
            // The reflective materials' constants (log/CSV only; debug/material_census.hpp).
            if (!material_census::set_enabled(value)) {
                MC2VR_LOG("conf: debug_material_census=%s not recognized (use on|off)", value);
            }
        } else if (strcmp(key, "debug_light_census") == 0) {
            // The lit receivers' light magnitudes (log/CSV only; debug/light_census.hpp).
            if (!light_census::set_enabled(value)) {
                MC2VR_LOG("conf: debug_light_census=%s not recognized (use on|off)", value);
            }
        } else if (strcmp(key, "debug_trace") == 0) {
            // Per-frame CPU/GPU timeline as Perfetto traces (debug/prof.hpp,
            // docs/profiling.md). Must precede CreateDevice (GPU queries).
            if (!prof::set_enabled(value)) {
                MC2VR_LOG("conf: debug_trace=%s not recognized (use on|off)", value);
            }
        } else if (strcmp(key, "debug_trace_seconds") == 0) {
            if (!prof::set_seconds(value)) {
                MC2VR_LOG("conf: debug_trace_seconds=%s not recognized (use 1..60)", value);
            }
        } else if (strcmp(key, "debug_trace_samples") == 0) {
            // CPU stack samples of the traced threads (debug/prof_samples.hpp).
            if (!prof_samples::set_enabled(value)) {
                MC2VR_LOG("conf: debug_trace_samples=%s not recognized (use on|off|<Hz 10-4000>)", value);
            }
        } else if (strcmp(key, "debug_trace_shaders") == 0) {
            // The trace's GPU frames split by pixel shader, every 8th frame
            // (debug/prof_gpu.hpp). Must precede CreateDevice.
            if (!prof_gpu::set_shaders(value)) {
                MC2VR_LOG("conf: debug_trace_shaders=%s not recognized (use on|off)", value);
            }
        } else if (strcmp(key, "debug_camera_census") == 0) {
            // Which shaders take the camera from outside viewContextData (debug/camera_census.hpp).
            if (!camera_census::set_enabled(value)) {
                MC2VR_LOG("conf: debug_camera_census=%s not recognized (use on|off)", value);
            }
        } else if (strcmp(key, "debug_occlusion_off") == 0) {
            // Occlusion culling off, for A/B (debug/occlusion_off.hpp).
            if (!occlusion_off::set_enabled(value)) {
                MC2VR_LOG("conf: debug_occlusion_off=%s not recognized (use on|off)", value);
            }
        } else if (strcmp(key, "debug_cull_probe") == 0) {
            // Which frustum plane culls what, by camera pitch (debug/cull_probe.hpp).
            if (!cull_probe::set_enabled(value)) {
                MC2VR_LOG("conf: debug_cull_probe=%s not recognized (use on|off)", value);
            }
        } else if (strcmp(key, "first_person_eye_height") == 0) {
            if (!first_person::set_eye_height(value)) {
                MC2VR_LOG("conf: first_person_eye_height=%s not recognized (metres, 0.5..2.5)", value);
            }
        } else if (strcmp(key, "first_person_eye_forward") == 0) {
            if (!first_person::set_eye_forward(value)) {
                MC2VR_LOG("conf: first_person_eye_forward=%s not recognized (metres, -0.5..1.0)", value);
            }
        } else if (strcmp(key, "body_preview") == 0) {
            // The tracked body seen from the orbit camera (vr/full_body.hpp).
            if (!full_body::set_preview(value)) {
                MC2VR_LOG("conf: body_preview=%s not recognized (use off|orbit)", value);
            }
        } else if (strcmp(key, "head_hide") == 0) {
            // The player's head hidden in first person (vr/head_hide.hpp,
            // docs/head_hiding.md): on (default) or off (no runtime hide, no
            // owned material copies; for A/B).
            if (!head_hide::set_enabled(value)) {
                MC2VR_LOG("conf: head_hide=%s not recognized (use on|off)", value);
            }
        } else if (strcmp(key, "snap_turn_deg") == 0) {
            if (!controls::set_snap_turn(value)) {
                MC2VR_LOG("conf: snap_turn_deg=%s not recognized (degrees, 10..90)", value);
            }
        } else if (strcmp(key, "wheel_lock_deg") == 0) {
            // The VR steering wheel's turn to full lock (vr/steering_wheel.hpp).
            if (!steering_wheel::set_lock(value)) {
                MC2VR_LOG("conf: wheel_lock_deg=%s not recognized (degrees, 20..540)", value);
            }
        } else if (strcmp(key, "wheel_tilt_deg") == 0) {
            if (!steering_wheel::set_tilt(value)) {
                MC2VR_LOG("conf: wheel_tilt_deg=%s not recognized (degrees, -10..80)", value);
            }
        } else if (strcmp(key, "gun_panel_back") == 0) {
            // The held guns' panels, from the muzzle (vr/gun_panels.hpp).
            if (!gun_panels::set_back(value)) {
                MC2VR_LOG("conf: gun_panel_back=%s not recognized (metres, -0.3..1.0)", value);
            }
        } else if (strcmp(key, "gun_panel_side") == 0) {
            if (!gun_panels::set_side(value)) {
                MC2VR_LOG("conf: gun_panel_side=%s not recognized (metres, -0.3..0.3)", value);
            }
        } else if (strcmp(key, "gun_panel_up") == 0) {
            if (!gun_panels::set_up(value)) {
                MC2VR_LOG("conf: gun_panel_up=%s not recognized (metres, -0.3..0.3)", value);
            }
        } else if (strcmp(key, "player_eye_height") == 0) {
            // The player's standing eye height (vr/player_calibration.hpp).
            if (!player_calibration::set_eye_height(value)) {
                MC2VR_LOG("conf: player_eye_height=%s not recognized (metres, 1.0..2.3)", value);
            }
        } else if (strcmp(key, "debug_gameplay_census") == 0) {
            // First-person runtime facts: frame phases, bone-controller callers,
            // camera classes, player modes, look input (debug/gameplay_census.hpp).
            if (!gameplay_census::set_enabled(value)) {
                MC2VR_LOG("conf: debug_gameplay_census=%s not recognized (use on|off)", value);
            }
        } else if (strcmp(key, "debug_weapon_nodes") == 0) {
            // Each held gun template's hardpoints and bones, once: the off-hand
            // point search (debug/weapon_nodes.hpp).
            if (!weapon_nodes::set_enabled(value)) {
                MC2VR_LOG("conf: debug_weapon_nodes=%s not recognized (use on|off)", value);
            }
        } else if (strcmp(key, "debug_skeleton_dump") == 0) {
            // The player's skeleton, logged once in gameplay (debug/skeleton_dump.hpp).
            if (!skeleton_dump::set_enabled(value)) {
                MC2VR_LOG("conf: debug_skeleton_dump=%s not recognized (use on|off)", value);
            }
        } else if (strcmp(key, "debug_pose_tear") == 0) {
            // Torn reads of the published pose in the node-matrix rebuild
            // (debug/pose_tear.hpp).
            if (!pose_tear::set_enabled(value)) {
                MC2VR_LOG("conf: debug_pose_tear=%s not recognized (use on|off)", value);
            }
        } else if (strcmp(key, "debug_camera_census_skip_phase_ms") == 0) {
            if (!camera_census::set_skip_phase(value)) {
                MC2VR_LOG("conf: debug_camera_census_skip_phase_ms=%s not recognized (100..600000)", value);
            }
        } else if (strcmp(key, "debug_camera_census_skip") == 0) {
            camera_census::set_skip(value);
        } else if (strcmp(key, "debug_build_census") == 0) {
            // Scene -> draw-record build census (log-only; debug/build_census.hpp).
            if (!build_census::set_enabled(value)) {
                MC2VR_LOG("conf: debug_build_census=%s not recognized (use on|off)", value);
            }
        } else if (strcmp(key, "debug_vm_dump") == 0) {
            if (!vmdump::set_enabled(value)) {
                MC2VR_LOG("conf: debug_vm_dump=%s not recognized (use on|off)", value);
            }
        } else if (strcmp(key, "render_size") == 0) {
            // Render size W×H (docs/render_resolution.md): the engine's
            // render chain + the carrier outputs run at W×H; the window and
            // swapchain stay stock. hmd (default) = the runtime's eye size;
            // off = render size = window size.
            if (!render_size::set_size(value)) {
                MC2VR_LOG("conf: render_size=%s not recognized (use hmd, WxH, e.g. 2016x2240, or off)",
                          value);
            }
        } else if (strcmp(key, "debug_eye_dump_frames") == 0) {
            uint32_t n;
            if (parse_count(key, value, &n)) {
                eye_replay::set_dump_frames(n);
            }
        } else if (strcmp(key, "debug_dump_delay") == 0) {
            double d;
            if (parse_double(key, value, &d) && d >= 0.0) {
                eye_replay::set_dump_delay((float)d);
            }
        } else if (strcmp(key, "debug_watch") == 0) {
            // Hardware watchpoints on ViewEntry camera fields (culling-RE
            // evidence; docs/reverse_engineering/camera_data_flow.md).
            if (!watch::set_targets(value)) {
                MC2VR_LOG("conf: debug_watch=%s not recognized (named ViewEntry "
                          "fields or addr:<hex>, '+'-separated, max 4) — disabled",
                          value);
            }
        } else if (strcmp(key, "debug_watch_mode") == 0) {
            if (!watch::set_mode(value)) {
                MC2VR_LOG("conf: debug_watch_mode=%s not recognized (use full|write)",
                          value);
            }
        } else if (strcmp(key, "debug_watch_view") == 0) {
            uint32_t n;
            if (parse_count(key, value, &n)) {
                watch::set_view_index(n);
            }
        } else if (strcmp(key, "debug_watch_hits") == 0) {
            uint32_t n;
            if (parse_count(key, value, &n)) {
                watch::set_detail_hits(n);
            }
        } else {
            MC2VR_LOG("conf: unknown key '%s' ignored", key);
        }
    }
    fclose(f);
}

static void verify_image_base()
{
    uintptr_t base = (uintptr_t)GetModuleHandleW(nullptr);
    if (base != MC2_GAME_BASE_EXPECTED) {
        fatal("host exe base is %p, expected %p — all recorded VAs are invalid", (void *)base,
              (void *)MC2_GAME_BASE_EXPECTED);
    }
    MC2VR_LOG("image base verified: %p", (void *)base);
}

// SHA-256 the host exe on disk. The on-disk image is the plaintext build
// (verified in docs/reverse_engineering/target_binary.md); the in-memory image differs once
// the SecuROM stub decrypts its sections, so the file is the stable identity.
static void verify_build_lock()
{
    wchar_t exe_path[MAX_PATH];
    if (GetModuleFileNameW(nullptr, exe_path, MAX_PATH) == 0) {
        fatal("GetModuleFileNameW failed (%lu)", GetLastError());
    }
    MC2VR_LOG("host exe: %ls", exe_path);

    HANDLE file = CreateFileW(exe_path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        fatal("cannot open host exe for hashing (%lu)", GetLastError());
    }

    // Size check first — cheap and catches the obvious mismatch.
    LARGE_INTEGER size;
    if (!GetFileSizeEx(file, &size) ||
        size.QuadPart != (LONGLONG)MC2_EXPECTED_EXE_SIZE_BYTES) {
        fatal("host exe size is %lld bytes, expected %lld — build lock mismatch", size.QuadPart,
              (LONGLONG)MC2_EXPECTED_EXE_SIZE_BYTES);
    }

    sha256_ctx ctx;
    sha256_init(&ctx);

    uint8_t buffer[64 * 1024];
    for (;;) {
        DWORD read_bytes = 0;
        if (!ReadFile(file, buffer, sizeof(buffer), &read_bytes, nullptr)) {
            fatal("ReadFile failed during hashing (%lu)", GetLastError());
        }
        if (read_bytes == 0) {
            break;
        }
        sha256_update(&ctx, buffer, read_bytes);
    }
    CloseHandle(file);

    uint8_t hash[32];
    sha256_final(&ctx, hash);
    char hex[65];
    sha256_hex(hash, hex);

    if (strcmp(hex, MC2_EXPECTED_EXE_SHA256_HEX) != 0) {
        fatal("host exe sha256 %s != expected %s — build lock mismatch", hex, MC2_EXPECTED_EXE_SHA256_HEX);
    }

    MC2VR_LOG("build lock verified: sha256 %s", hex);
}

void init()
{
    log_init();

    MC2VR_LOG("=== mc2vr carrier attached (pid=%lu) ===", GetCurrentProcessId());

    // Always on: crashes are sporadic, and the report is the only trace they
    // leave (crash_log.hpp).
    crash_log::install();

    // Config (mc2vr.conf next to the DLL) — before any hook so the mode is
    // settled first.
    load_conf();

    // Gate: no hooks unless this is exactly the RE'd binary at the expected
    // base (fatal otherwise).
    verify_image_base();
    verify_build_lock();

    // ---- Attach: runs before the game's first instruction (the launcher
    // starts it suspended and resumes on the marker below). Everything is
    // installed here; hooks on objects that do not exist yet are chained off
    // their creation (Direct3DCreate9 -> CreateDevice -> device VmtHook,
    // device.cpp) or the first Present (on_engine_running below).

    adaptation::init();         // VR state that needs no hook (before the hooks fire)
    hooks::install_attach();    // the VR implementation's hooks (hooks/install.cpp)
    // Debug tools (each a no-op unless enabled in the conf).
    render::install_early();
    MC2VR_LOG("early init done"); // launcher's resume marker (src/launcher/main.c)
}

void on_engine_running()
{
    MC2VR_LOG("engine running (first Present, frame %llu) — post-boot installs",
              (unsigned long long)hooks::frame_count());

    // Queue poller (reads g_RenderQueue fields set up during boot).
    render::install_late();

    // Read-only live dump of the VM chain behind RenderTask_RenderFrame.
    vmdump::install();

    // debug_trace: wait wrappers on the game's IAT (the loader has filled it).
    prof_waits::install();

    // The OpenXR session on the game's (DXVK) device, set up here with the
    // device (vr/xr_session.hpp). No HMD = camera pass-through, logged once;
    // any other setup failure is fatal.
    xr_session::start(render_outputs::device());

    // The poser server link (vr/poser_link.hpp): before the first tracking
    // sample, which needs the session above.
    poser_link::init();

    MC2VR_LOG("init complete"); // launcher waits for this before dumping the log
}

} // namespace mc2vr
