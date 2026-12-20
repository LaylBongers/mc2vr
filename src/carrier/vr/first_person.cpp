// First-person camera — see first_person.hpp.

#include "vr/first_person.hpp"

#include <cmath>
#include <cstdlib>
#include <cstring>

#include "log.hpp"

namespace mc2vr::first_person {

namespace {

bool g_enabled = false;
float g_eye_height = 1.65f;
float g_eye_forward = 0.15f;

// Window stats (update thread writes, poller reads: approximate is fine).
uint64_t g_frames = 0;
float g_last_char[3] = {}, g_last_eye[3] = {};
bool g_logged_first = false;

bool parse_metres(const char *value, float lo, float hi, float *out)
{
    char *end = nullptr;
    const float v = std::strtof(value, &end);
    if (end == value || *end != '\0' || !(v >= lo && v <= hi)) {
        return false;
    }
    *out = v;
    return true;
}

} // namespace

bool set_enabled(const char *value)
{
    if (strcmp(value, "on") == 0) g_enabled = true;
    else if (strcmp(value, "off") == 0) g_enabled = false;
    else return false;
    MC2VR_LOG("fp: first_person=%s", value);
    return true;
}

bool set_eye_height(const char *value)
{
    if (!parse_metres(value, 0.5f, 2.5f, &g_eye_height)) return false;
    MC2VR_LOG("fp: first_person_eye_height=%.2f m", g_eye_height);
    return true;
}

bool set_eye_forward(const char *value)
{
    if (!parse_metres(value, -0.5f, 1.0f, &g_eye_forward)) return false;
    MC2VR_LOG("fp: first_person_eye_forward=%.2f m", g_eye_forward);
    return true;
}

bool enabled() { return g_enabled; }

void eye_position(const float character[3], const float *view_matrix, float out[3])
{
    // Row 2 = the camera's forward axis (docs/camera.md). Horizontal part only:
    // looking down must not push the eye forward over the feet.
    float fx = view_matrix[8], fz = view_matrix[10];
    const float flen = std::sqrt(fx * fx + fz * fz);
    if (flen > 1e-4f) {
        fx /= flen;
        fz /= flen;
    } else {
        fx = fz = 0.0f;
    }
    out[0] = character[0] + fx * g_eye_forward;
    out[1] = character[1] + g_eye_height;
    out[2] = character[2] + fz * g_eye_forward;

    memcpy(g_last_char, character, sizeof(g_last_char));
    memcpy(g_last_eye, out, sizeof(g_last_eye));
    if (!g_logged_first) {
        g_logged_first = true;
        MC2VR_LOG("fp: first frame character (%.2f, %.2f, %.2f) -> eye (%.2f, %.2f, %.2f)", character[0],
                  character[1], character[2], out[0], out[1], out[2]);
    }
    g_frames++;
}

// TEMPORARY near-plane probe (first_person.hpp).
const uint8_t *g_probe_cam = nullptr;
float g_probe_before = 0, g_probe_after = 0;
uint32_t g_probe_entries = 0, g_probe_match = 0;
const void *g_probe_slot_cam = nullptr;
float g_probe_entry_near = 0;

void note_near(const uint8_t *camera, float before, float after)
{
    g_probe_cam = camera;
    g_probe_before = before;
    g_probe_after = after;
}

void note_entry(uintptr_t slot, uintptr_t entry_rot)
{
    const uint8_t *cam = *reinterpret_cast<const uint8_t *const *>(slot + 0x1e0);
    if (cam == nullptr) return;
    g_probe_entries++;
    if (cam == g_probe_cam) g_probe_match++;
    g_probe_slot_cam = cam;
    std::memcpy(&g_probe_entry_near, reinterpret_cast<const void *>(entry_rot + 0x40), 4);  // entry +0x50
}

void report_window()
{
    if (!g_enabled) return;
    MC2VR_LOG("fp: near probe: camhuman %p near before write %.3f after Cam_Update %.3f | fills %u (%u for this "
              "camera), last slot camera %p entry near %.3f",
              (const void *)g_probe_cam, g_probe_before, g_probe_after, g_probe_entries, g_probe_match,
              g_probe_slot_cam, g_probe_entry_near);
    g_probe_entries = g_probe_match = 0;
    MC2VR_LOG("fp: window frames=%llu | last character (%.2f, %.2f, %.2f) eye (%.2f, %.2f, %.2f)",
              (unsigned long long)g_frames, g_last_char[0], g_last_char[1], g_last_char[2], g_last_eye[0],
              g_last_eye[1], g_last_eye[2]);
    g_frames = 0;
}

} // namespace mc2vr::first_person
