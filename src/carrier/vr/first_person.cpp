// First-person camera — see first_person.hpp.

#include "vr/first_person.hpp"

#include <cmath>
#include <cstdlib>
#include <cstring>

#include "hooks/frame_tick.hpp"
#include "log.hpp"

namespace mc2vr::first_person {

namespace {

float g_eye_height = 1.65f;
float g_eye_forward = 0.15f;

// Window stats (update thread writes, poller reads: approximate is fine).
uint64_t g_frames = 0;
float g_last_char[3] = {}, g_last_eye[3] = {};
bool g_logged_first = false;
uint64_t g_assist_frames = 0, g_assist_suppressed = 0;
double g_assist_off_sum = 0.0;
float g_assist_off_max = 0.0f;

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

const void *g_view_camera = nullptr;
uint64_t g_view_camera_frame = 0;

void on_view_camera(const void *camera)
{
    g_view_camera = camera;
    g_view_camera_frame = hooks::frame_count();
}

bool is_view_camera(const void *camera)
{
    return camera == g_view_camera && hooks::frame_count() - g_view_camera_frame <= 1;
}

void on_look_assist(bool had_target, float yaw_offset_deg)
{
    g_assist_frames++;
    if (!had_target) return;
    g_assist_suppressed++;
    g_assist_off_sum += yaw_offset_deg;
    if (yaw_offset_deg > g_assist_off_max) g_assist_off_max = yaw_offset_deg;
}

void report_window()
{
    if (g_assist_frames != 0) {
        const double avg = g_assist_suppressed != 0 ? g_assist_off_sum / (double)g_assist_suppressed : 0.0;
        MC2VR_LOG("fp: look assist off | frames=%llu with lock target=%llu | yaw to target avg %.1f max %.1f deg",
                  (unsigned long long)g_assist_frames, (unsigned long long)g_assist_suppressed, avg,
                  (double)g_assist_off_max);
        g_assist_frames = g_assist_suppressed = 0;
        g_assist_off_sum = 0.0;
        g_assist_off_max = 0.0f;
    }
    if (g_frames == 0) return;
    MC2VR_LOG("fp: window frames=%llu | last character (%.2f, %.2f, %.2f) eye (%.2f, %.2f, %.2f)",
              (unsigned long long)g_frames, g_last_char[0], g_last_char[1], g_last_char[2], g_last_eye[0],
              g_last_eye[1], g_last_eye[2]);
    g_frames = 0;
}

} // namespace mc2vr::first_person
