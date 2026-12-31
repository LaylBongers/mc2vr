// See reimpl.hpp. One line per reimplemented function.

#include "hooks/reimpl.hpp"

#include <safetyhook.hpp>
#include <windows.h>

#include <array>
#include <cstring>
#include <utility>

#include "game/ai.hpp"
#include "game/bloom.hpp"
#include "game/character.hpp"
#include "game/camera.hpp"
#include "game/gui.hpp"
#include "game/hud.hpp"
#include "game/input.hpp"
#include "game/menu.hpp"
#include "game/player.hpp"
#include "game/clouds.hpp"
#include "game/render_cmd.hpp"
#include "game/render_shell.hpp"
#include "game/resource_package.hpp"
#include "game/scene_objects.hpp"
#include "game/sky.hpp"
#include "game/terrain.hpp"
#include "hooks/camera_shake.hpp"
#include "hooks/controls.hpp"
#include "reimpl/physics/frame_step.hpp"
#include "reimpl/physics/human_commands.hpp"
#include "reimpl/physics/stance.hpp"
#include "hooks/entry.hpp"
#include "log.hpp"
#include "game/view_context.hpp"
#include "game/weapons.hpp"
#include "reimpl/ai/track_pose.hpp"
#include "reimpl/camera/cam_car_update.hpp"
#include "reimpl/vehicle/car_wheel_steer.hpp"
#include "reimpl/vehicle/seat_controller_boat.hpp"
#include "reimpl/vehicle/seat_controller_car.hpp"
#include "reimpl/camera/cam_human_update.hpp"
#include "reimpl/camera/slot_settings.hpp"
#include "reimpl/input/pad_masks.hpp"
#include "reimpl/input/update_mouse.hpp"
#include "reimpl/gui/begin_display.hpp"
#include "reimpl/gui/draw_view_widgets.hpp"
#include "reimpl/gui/movie_widget_draw.hpp"
#include "reimpl/gui/on_screen_resize.hpp"
#include "reimpl/gui/widget_layout.hpp"
#include "reimpl/gui/widget_mouse_hit.hpp"
#include "reimpl/hud/ammo_state.hpp"
#include "reimpl/hud/draw_quad.hpp"
#include "reimpl/hud/hud_weapons_poll.hpp"
#include "reimpl/hud/offscreen_indicators.hpp"
#include "reimpl/hud/reticle_state.hpp"
#include "reimpl/player/aim_ray.hpp"
#include "reimpl/player/context_action.hpp"
#include "reimpl/player/select_view_mode.hpp"
#include "reimpl/render/begin_submit.hpp"
#include "reimpl/render/bloom_emit_passes.hpp"
#include "reimpl/render/build_camera_constants.hpp"
#include "reimpl/render/build_scene_records.hpp"
#include "reimpl/render/clouds_emit.hpp"
#include "reimpl/render/end_sub_view.hpp"
#include "reimpl/render/material_flags.hpp"
#include "reimpl/render/mesh_batch.hpp"
#include "reimpl/render/publish_frame.hpp"
#include "reimpl/render/render_cmd.hpp"
#include "reimpl/render/sampler_states.hpp"
#include "reimpl/render/setup_viewports.hpp"
#include "reimpl/render/shadow_surfaces.hpp"
#include "reimpl/render/sky_emit.hpp"
#include "reimpl/render/spatial_grid.hpp"
#include "reimpl/render/submit_to_gpu.hpp"
#include "reimpl/render/view_objects.hpp"
#include "reimpl/resources/frontend_packages.hpp"
#include "reimpl/terrain/quadtree_walk.hpp"
#include "reimpl/weapons/inventory_draw.hpp"
#include "reimpl/weapons/inventory_holster.hpp"
#include "reimpl/weapons/inventory_holster_done.hpp"
#include "reimpl/weapons/inventory_visibility.hpp"
#include "reimpl/weapons/inventory_secondary.hpp"
#include "reimpl/weapons/inventory_switch.hpp"
#include "reimpl/weapons/lua_disable_weapons.hpp"
#include "reimpl/weapons/lua_get_all_weapons.hpp"
#include "reimpl/weapons/weapon_trigger.hpp"
#include "reimpl/weapons/weapon_update_fire.hpp"

namespace mc2vr::hooks {

namespace {

// Ours (Fn) replaces the original declared by Decl (game/), whose code ends
// at hi. Game code reaches ours through the entry generated from Decl
// (hooks/entry.hpp), which adapts the original's convention.
template <const auto &Decl, auto Fn>
constexpr Replacement replace(uintptr_t hi)
{
    return Replacement{Decl.info.name, Decl.info.va, hi, &kEntry<Decl, Fn>};
}

const std::array kReplacements = {
    replace<game::RenderCmd_ExecuteStream, &reimpl::RenderCmd_ExecuteStream>(0x00856d3fu),
    replace<game::PgPrimitive_SubmitToGPU, &reimpl::PgPrimitive_SubmitToGPU>(0x0085647fu),
    replace<game::LtiRenderer_BeginSubmit, &reimpl::LtiRenderer_BeginSubmit>(0x0074ac2bu),
    replace<game::LtiRenderer_PublishIfNewFrame, &reimpl::LtiRenderer_PublishIfNewFrame>(0x0074adecu),
    replace<game::RenderShell_BuildSceneRecords, &reimpl::RenderShell_BuildSceneRecords>(0x0085ad64u),
    replace<game::RenderShell_EndSubView, &reimpl::RenderShell_EndSubView>(0x0062eebfu),
    replace<game::RenderShell_SetupViewports, &reimpl::RenderShell_SetupViewports>(0x0085ab47u),
    replace<game::ViewContext_BuildCameraConstants, &reimpl::ViewContext_BuildCameraConstants>(0x00859921u),
    replace<game::PgLtiBloom_EmitPasses, &reimpl::PgLtiBloom_EmitPasses>(0x00750b77u),
    replace<game::PgClouds_EmitCloudRender1, &reimpl::PgClouds_EmitCloudRender1>(0x0047e8b1u),
    replace<game::PgClouds_EmitCloudRender2, &reimpl::PgClouds_EmitCloudRender2>(0x0047f089u),
    replace<game::Sky_EmitRecords, &reimpl::Sky_EmitRecords>(0x00480164u),
    replace<game::PgLtiShadow_CreateSurfaces, &reimpl::PgLtiShadow_CreateSurfaces>(0x00756388u),
    replace<game::RenderShell_ApplyViewSamplerStates, &reimpl::RenderShell_ApplyViewSamplerStates>(0x007512fbu),
    replace<game::CamHuman_Update, &reimpl::CamHuman_Update>(0x0071e710u),
    replace<game::CamCar_Update, &reimpl::CamCar_Update>(0x00717c19u),
    replace<game::VehicleSeatControllerCar_Update, &reimpl::VehicleSeatControllerCar_Update>(0x00698f1cu),
    replace<game::VehicleSeatControllerBoat_Update, &reimpl::VehicleSeatControllerBoat_Update>(0x00699220u),
    replace<game::CarWheel_UpdateSteer, &reimpl::CarWheel_UpdateSteer>(0x0044fc44u),
    replace<game::CamSlot_ComposeSettings, &reimpl::CamSlot_ComposeSettings>(0x0070afe7u),
    replace<game::Terrain_QuadtreeWalk, &reimpl::Terrain_QuadtreeWalk>(0x004a00edu),
    replace<game::ViewObjects_DrawAndEmitOcclusionBoxes, &reimpl::ViewObjects_DrawAndEmitOcclusionBoxes>(0x00468f2cu),
    replace<game::ObjectOcclusionQueries_PollAndMarkVisible, &reimpl::ObjectOcclusionQueries_PollAndMarkVisible>(
        0x00468cfau),
    replace<game::MeshBatch_EmitDepthPrepass, &reimpl::MeshBatch_EmitDepthPrepass>(0x00479330u),
    replace<game::SpatialGrid_RasterizeTriangle, &reimpl::SpatialGrid_RasterizeTriangle>(0x00469f6cu),
    replace<game::PgMaterial_UnpackFlags, &reimpl::PgMaterial_UnpackFlags>(0x0084f133u),
    replace<game::Weapon_UpdateFire, &reimpl::Weapon_UpdateFire>(0x0051b084u),
    replace<game::PadState_UpdateMasks, &reimpl::PadState_UpdateMasks>(0x004fb3aau),
    replace<game::Input_UpdateMouse, &reimpl::Input_UpdateMouse>(0x004fdb50u),
    replace<game::Player_SetContextAction, &reimpl::Player_SetContextAction>(0x006a0dcbu),
    replace<game::Player_SelectViewMode, &reimpl::Player_SelectViewMode>(0x006a1e56u),
    replace<game::Player_UpdateAimRay, &reimpl::Player_UpdateAimRay>(0x006a2bceu),
    replace<game::HudWeapons_PollChanged, &reimpl::HudWeapons_PollChanged>(0x005f01a2u),
    replace<game::Reticle_UpdateState, &reimpl::Reticle_UpdateState>(0x005f04e5u),
    replace<game::ReticleState_Create, &reimpl::ReticleState_Create>(0x005f051eu),
    replace<game::AmmoState_Create, &reimpl::AmmoState_Create>(0x005ee9aeu),
    replace<game::AmmoState_PollChanged, &reimpl::AmmoState_PollChanged>(0x005ee702u),
    replace<game::AmmoState_PublishVars, &reimpl::AmmoState_PublishVars>(0x005ee95fu),
    replace<game::Hud_DrawOffscreenIndicators, &reimpl::Hud_DrawOffscreenIndicators>(0x006105deu),
    replace<game::Hud_IndicatorNdcToPixels, &reimpl::Hud_IndicatorNdcToPixels>(0x0061312fu),
    replace<game::Hud_DrawQuad, &reimpl::Hud_DrawQuad>(0x00617db8u),
    replace<game::GuiRenderer_BeginDisplay, &reimpl::GuiRenderer_BeginDisplay>(0x004af47au),
    replace<game::GuiMgr_DrawViewWidgets, &reimpl::GuiMgr_DrawViewWidgets>(0x00619a84u),
    replace<game::MovieWidget_Draw, &reimpl::MovieWidget_Draw>(0x006219c4u),
    replace<game::Widget_CheckMouseHit, &reimpl::Widget_CheckMouseHit>(0x00627006u),
    replace<game::Widget_CorrectForResolution, &reimpl::Widget_CorrectForResolution>(0x00628130u),
    replace<game::Inventory_SwitchPrimary, &reimpl::Inventory_SwitchPrimary>(0x00527b62u),
    replace<game::Inventory_SwitchSecondary, &reimpl::Inventory_SwitchSecondary>(0x00527ed8u),
    replace<game::Inventory_AttachToHardpoint, &reimpl::Inventory_AttachToHardpoint>(0x00527308u),
    replace<game::Inventory_AttachToHolster, &reimpl::Inventory_AttachToHolster>(0x0052a481u),
    replace<game::Inventory_EquipWeapon, &reimpl::Inventory_EquipWeapon>(0x0052a719u),
    replace<game::Inventory_DrawWeapon, &reimpl::Inventory_DrawWeapon>(0x00527a29u),
    replace<game::Inventory_SetPrimaryInstant, &reimpl::Inventory_SetPrimaryInstant>(0x00527c2au),
    replace<game::Inventory_DrawPending, &reimpl::Inventory_DrawPending>(0x0052794bu),
    replace<game::LuaHuman_DisableWeapons, &reimpl::LuaHuman_DisableWeapons>(0x005be230u),
    replace<game::LuaHuman_GetAllWeapons, &reimpl::LuaHuman_GetAllWeapons>(0x005bf14cu),
    replace<game::Weapon_ReleaseTrigger, &reimpl::Weapon_ReleaseTrigger>(0x0051e27cu),
    replace<game::Weapon_CanFire, &reimpl::Weapon_CanFire>(0x0051e3e1u),
    replace<game::Inventory_OnHolsterDone, &reimpl::Inventory_OnHolsterDone>(0x0052780du),
    replace<game::GameState2_Frontend_Update, &reimpl::GameState2_Frontend_Update>(0x004bfbf3u),
    replace<game::HumanPhysics_FrameStep, &reimpl::HumanPhysics_FrameStep>(0x00429de6u),
    replace<game::HumanPhysicsActor_UpdateStance, &reimpl::HumanPhysicsActor_UpdateStance>(0x00426abbu),
    replace<game::AiTrack_SetPose, &reimpl::AiTrack_SetPose>(0x0058b8ecu),
};

// Originals replaced at their plaintext call sites (`call rel32` to the
// original's thunk, each redirected to ours): the entry is a SecuROM
// `jmp [slot]` thunk to relocated code, never hooked (docs/hooks.md).
struct CallSites {
    Replacement r;  // lo = the thunk (the call target checked at each site), hi = lo
    std::array<uintptr_t, 8> sites;
};

const std::array kCallSites = {
    // WeaponSystem_FrameUpdate, FUN_0051c280 (state change), FUN_006fc660 (net) x2.
    CallSites{replace<game::Inventory_SetWeaponVisibility, &reimpl::Inventory_SetWeaponVisibility>(0x00529ce0u),
              {0x0051da70u, 0x0051c328u, 0x006fc686u, 0x006fc6a8u}},
    // VR commands (vr/controls.hpp, docs/input_injection.md). The move-stick
    // reads of ControllerPlayer_UpdateOnFoot: the 0x5e2cd838 state's (9, 0xa)
    // and (0xb, 0xc), then the main path's.
    CallSites{replace<game::Input_GetAxis, &OnFoot_MoveAxis>(0x005edbe0u),
              {0x0069c5fbu, 0x0069c621u, 0x0069c71fu, 0x0069c732u}},
    // Id 5 (use): on foot while carrying, the carrying "any button" run, the
    // context action; VehicleSeat_UpdateWeapon's seat exit; the dismounting
    // seat (vtable 0x00bcdcf0); PlayerInput_PostButtonEvents' press. Id 0x13
    // (sprint): ControllerPlayer_UpdateOnFoot's L3 press.
    CallSites{replace<game::Input_WasPressed, &Button_WasPressed>(0x004b86d0u),
              {0x0069cdc8u, 0x0069cec3u, 0x0069d0c4u, 0x006977f4u, 0x0069a91fu, 0x0053d713u, 0x0069d343u}},
    // PlayerInput_PostButtonEvents' release of id 5.
    CallSites{replace<game::Input_WasReleased, &Button_WasReleased>(0x004b8710u), {0x0053d74cu}},
    // ControllerPlayer_UpdateOnFoot's L3 held (sprint).
    CallSites{replace<game::thunk_Input_IsDown, &Button_IsDown>(0x004be0a0u), {0x0069d353u}},
    // PhysicsActor_DispatchMessages: the human commands, ours included.
    CallSites{replace<game::HumanPhysics_ApplyCommand, &reimpl::HumanPhysics_ApplyCommand>(0x00426ee0u), {0x00404a16u}},
    // Cam_Update: the shake on the output pose, dropped in the HMD (docs/camera_shake.md).
    // Plaintext, not a thunk: replaced at its one call site so ours can call it.
    CallSites{replace<game::CamShake_ApplyToPose, &Cam_ApplyShake>(0x0070c350u),
              {game::kCamUpdate_CallApplyShake}},
    // LtiRenderer_OnScreenResize, GuiMgr_ctor, FUN_0060ad90, FUN_004bcd80:
    // mutated entry (0x00609ef0 -> GuiMgr_OnScreenResize_Gate 0x00544338 -> 0x00609ef8), never hooked.
    CallSites{replace<game::GuiMgr_OnScreenResize, &reimpl::GuiMgr_OnScreenResize>(0x00609ef0u),
              {0x007494a3u, 0x0060ad52u, 0x0060adc0u, 0x004bd016u}},
};

// A redirected call site as a Replacement range (for the guard).
std::array<Replacement, 8 * kCallSites.size()> g_call_site_ranges{};

// Points the `call rel32` at site to target, after checking it calls expected.
void redirect_call(uintptr_t site, uintptr_t expected, uintptr_t target, const char *name)
{
    auto *code = reinterpret_cast<uint8_t *>(site);
    int32_t rel;
    std::memcpy(&rel, code + 1, 4);
    if (code[0] != 0xe8 || site + 5 + (uint32_t)rel != expected) {
        fatal("reimpl: %s: call site %08x isn't `call %08x`", name, (unsigned)site, (unsigned)expected);
    }
    DWORD old;
    if (!VirtualProtect(code, 5, PAGE_EXECUTE_READWRITE, &old)) {
        fatal("reimpl: %s: call site %08x: VirtualProtect failed (%lu)", name, (unsigned)site, GetLastError());
    }
    const int32_t now = (int32_t)(target - (site + 5));
    std::memcpy(code + 1, &now, 4);
    VirtualProtect(code, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), code, 5);
}

std::array<SafetyHookInline, kReplacements.size()> g_hooks;

} // namespace

const Replacement *replaced_at(uintptr_t va)
{
    for (const Replacement &r : kReplacements) {
        if (va >= r.lo && va < r.hi) {
            return &r;
        }
    }
    for (const Replacement &r : g_call_site_ranges) {
        if (r.name != nullptr && va >= r.lo && va < r.hi) {
            return &r;
        }
    }
    return nullptr;
}

void install_reimpl()
{
    for (size_t i = 0; i < kReplacements.size(); i++) {
        const Replacement &r = kReplacements[i];
        void *const entry = make_entry(r.entry);
        if (entry == nullptr) {
            fatal("reimpl: %s @ %08x: entry stub failed", r.name, (unsigned)r.lo);
        }
        // Created directly: the guard in site.hpp would refuse our own range.
        auto hook = SafetyHookInline::create(reinterpret_cast<uint8_t *>(r.lo), reinterpret_cast<uint8_t *>(entry));
        if (!hook) {
            fatal("reimpl: %s @ %08x: replacement hook failed (error %u)", r.name, (unsigned)r.lo,
                  (unsigned)hook.error().type);
        }
        g_hooks[i] = std::move(*hook);
        MC2VR_LOG("reimpl: %s @ %08x replaced", r.name, (unsigned)r.lo);
    }
    size_t k = 0;
    for (const CallSites &c : kCallSites) {
        void *const entry = make_entry(c.r.entry);
        if (entry == nullptr) {
            fatal("reimpl: %s @ %08x: entry stub failed", c.r.name, (unsigned)c.r.lo);
        }
        for (uintptr_t site : c.sites) {
            if (site == 0) continue;
            redirect_call(site, c.r.lo, reinterpret_cast<uintptr_t>(entry), c.r.name);
            g_call_site_ranges[k++] = Replacement{c.r.name, site, site + 5, c.r.entry};
            MC2VR_LOG("reimpl: %s replaced at call site %08x", c.r.name, (unsigned)site);
        }
    }
}

} // namespace mc2vr::hooks
