// See head_hide.hpp.

#include "hooks/head_hide.hpp"

#include <cstdint>

#include "hooks/site.hpp"
#include "log.hpp"
#include "vr/head_hide.hpp"

namespace mc2vr::hooks {

namespace {

// call FUN_004f8650, the instruction after `call CameraTable_FillLoop`
// (0x004c993a, hooks/weapons.cpp): game thread, once per frame.
constexpr uintptr_t kSiteAfterCameraFill = 0x004c993fu;

SafetyHookMid g_mid;

void midhook(safetyhook::Context &) { head_hide::on_cameras_updated(); }

} // namespace

void install_head_hide()
{
    create_mid(g_mid, kSiteAfterCameraFill, midhook, "head hide: after CameraTable_FillLoop");
    MC2VR_LOG("head hide: installed 1 MidHook (after the camera update)");
}

} // namespace mc2vr::hooks
