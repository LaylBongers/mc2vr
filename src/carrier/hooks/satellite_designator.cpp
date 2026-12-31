// See satellite_designator.hpp.
//
// Plaintext .text MidHooks supporting vr/satellite_designator:
// - 0x006a8c30: PlayerModePda_OnExit entry (ECX = PlayerModePda*) — clears
//   slot 1 if it still points to this mode's CamPda before the destructor runs.
// - 0x005d6a55: LuaPg_FindPointFromCamera (ESI = camera slot index 0..4 right
//   before g_pCameraManager lookup) — redirects slot 0 to slot 1 while active.
// - 0x005dac28: LuaPlayer_GetCameraXZHeading (ESI = Player*, EAX = CamSlot*
//   right after Player_GetCameraSlot) — redirects player 0 to slot 1 while active.
// - 0x005b2bb1: LuaGraphics_SetBoundaryEffect (XMM0 = float strength right
//   before storing to +0x30 and LUT blend) — clamps to 0.0f while active.

#include "hooks/satellite_designator.hpp"

#include <cstdint>

#include "game/player.hpp"
#include "hooks/site.hpp"
#include "log.hpp"
#include "vr/satellite_designator.hpp"

namespace mc2vr::hooks {

namespace {

constexpr uintptr_t kPlayerModePda_OnExit = 0x006a8c30u;
constexpr uintptr_t kFindPointFromCamera_Slot = 0x005d6a55u;
constexpr uintptr_t kGetCameraXZHeading_Slot = 0x005dac28u;
constexpr uintptr_t kSetBoundaryEffect_Strength = 0x005b2bb1u;

SafetyHookMid g_on_exit_mid;
SafetyHookMid g_find_point_mid;
SafetyHookMid g_xz_heading_mid;
SafetyHookMid g_boundary_mid;

void on_mode_pda_exit_mid(safetyhook::Context &ctx)
{
    satellite_designator::on_mode_pda_exit(reinterpret_cast<void *>(ctx.ecx));
}

void find_point_slot_mid(safetyhook::Context &ctx)
{
    if (ctx.esi == 0 && satellite_designator::slot1_ready()) {
        ctx.esi = static_cast<uintptr_t>(satellite_designator::kCameraSlot);
    }
}

void xz_heading_slot_mid(safetyhook::Context &ctx)
{
    if (reinterpret_cast<uint8_t *>(ctx.esi) == game::Player_GetByIndex(0) &&
        satellite_designator::slot1_entry_ready()) {
        if (void *const slot1 = satellite_designator::slot1_record()) {
            ctx.eax = reinterpret_cast<uintptr_t>(slot1);
        }
    }
}

void boundary_effect_mid(safetyhook::Context &ctx)
{
    if (satellite_designator::suppress_boundary_effect()) {
        ctx.xmm0.f32[0] = 0.0f;
    }
}

}  // namespace

void install_satellite_designator()
{
    create_mid(g_on_exit_mid, kPlayerModePda_OnExit, on_mode_pda_exit_mid, "satellite PlayerModePda_OnExit guard");
    create_mid(g_find_point_mid, kFindPointFromCamera_Slot, find_point_slot_mid, "satellite FindPointFromCamera slot");
    create_mid(g_xz_heading_mid, kGetCameraXZHeading_Slot, xz_heading_slot_mid, "satellite GetCameraXZHeading slot");
    create_mid(g_boundary_mid, kSetBoundaryEffect_Strength, boundary_effect_mid, "satellite SetBoundaryEffect clamp");
    MC2VR_LOG("satellite: installed slot-1 teardown guard, Lua camera redirects, and boundary-effect clamp");
}

}  // namespace mc2vr::hooks
