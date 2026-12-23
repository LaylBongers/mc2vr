// The player's body measurements — see player_calibration.hpp.

#include "vr/player_calibration.hpp"

#include <cstdlib>

namespace mc2vr::player_calibration {

namespace {
float g_eye_height = 0.0f;  // conf player_eye_height
} // namespace

bool set_eye_height(const char *value)
{
    char *end = nullptr;
    const double v = strtod(value, &end);
    if (end == value || *end != 0 || !(v >= 1.0 && v <= 2.3)) return false;
    g_eye_height = (float)v;
    return true;
}

float eye_height() { return g_eye_height; }

} // namespace mc2vr::player_calibration
