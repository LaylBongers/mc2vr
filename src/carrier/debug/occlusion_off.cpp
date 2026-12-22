// debug_occlusion_off — see occlusion_off.hpp.

#include "debug/occlusion_off.hpp"

#include <cstring>

#include "log.hpp"

namespace mc2vr::occlusion_off {

namespace {

bool g_enabled = false;

} // namespace

bool set_enabled(const char *value)
{
    if (strcmp(value, "on") == 0) g_enabled = true;
    else if (strcmp(value, "off") == 0) g_enabled = false;
    else return false;
    MC2VR_LOG("occlusion: debug_occlusion_off=%s", value);
    return true;
}

bool boxes_off() { return g_enabled; }

} // namespace mc2vr::occlusion_off
