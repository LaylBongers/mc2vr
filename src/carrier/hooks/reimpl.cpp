// See reimpl.hpp. One line per reimplemented function.

#include "hooks/reimpl.hpp"

#include <safetyhook.hpp>

#include <array>
#include <utility>

#include "game/bloom.hpp"
#include "game/camera.hpp"
#include "game/input.hpp"
#include "game/player.hpp"
#include "game/clouds.hpp"
#include "game/render_cmd.hpp"
#include "game/render_shell.hpp"
#include "game/scene_objects.hpp"
#include "game/sky.hpp"
#include "game/terrain.hpp"
#include "hooks/entry.hpp"
#include "log.hpp"
#include "game/view_context.hpp"
#include "game/weapons.hpp"
#include "reimpl/camera/cam_human_update.hpp"
#include "reimpl/camera/slot_settings.hpp"
#include "reimpl/input/pad_masks.hpp"
#include "reimpl/player/context_action.hpp"
#include "reimpl/render/begin_submit.hpp"
#include "reimpl/render/bloom_emit_passes.hpp"
#include "reimpl/render/build_camera_constants.hpp"
#include "reimpl/render/clouds_emit.hpp"
#include "reimpl/render/end_sub_view.hpp"
#include "reimpl/render/mesh_batch.hpp"
#include "reimpl/render/render_cmd.hpp"
#include "reimpl/render/sampler_states.hpp"
#include "reimpl/render/setup_viewports.hpp"
#include "reimpl/render/shadow_surfaces.hpp"
#include "reimpl/render/sky_emit.hpp"
#include "reimpl/render/submit_to_gpu.hpp"
#include "reimpl/render/view_objects.hpp"
#include "reimpl/terrain/quadtree_walk.hpp"
#include "reimpl/weapons/inventory_draw.hpp"
#include "reimpl/weapons/inventory_holster.hpp"
#include "reimpl/weapons/inventory_switch.hpp"
#include "reimpl/weapons/lua_disable_weapons.hpp"
#include "reimpl/weapons/lua_get_all_weapons.hpp"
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
    replace<game::CamSlot_ComposeSettings, &reimpl::CamSlot_ComposeSettings>(0x0070afe7u),
    replace<game::Terrain_QuadtreeWalk, &reimpl::Terrain_QuadtreeWalk>(0x004a00edu),
    replace<game::ViewObjects_DrawAndEmitOcclusionBoxes, &reimpl::ViewObjects_DrawAndEmitOcclusionBoxes>(0x00468f2cu),
    replace<game::ObjectOcclusionQueries_PollAndMarkVisible, &reimpl::ObjectOcclusionQueries_PollAndMarkVisible>(
        0x00468cfau),
    replace<game::MeshBatch_EmitDepthPrepass, &reimpl::MeshBatch_EmitDepthPrepass>(0x00479330u),
    replace<game::Weapon_UpdateFire, &reimpl::Weapon_UpdateFire>(0x0051b084u),
    replace<game::PadState_UpdateMasks, &reimpl::PadState_UpdateMasks>(0x004fb3aau),
    replace<game::Player_SetContextAction, &reimpl::Player_SetContextAction>(0x006a0dcbu),
    replace<game::Inventory_SwitchPrimary, &reimpl::Inventory_SwitchPrimary>(0x00527b62u),
    replace<game::Inventory_AttachToHardpoint, &reimpl::Inventory_AttachToHardpoint>(0x00527308u),
    replace<game::Inventory_AttachToHolster, &reimpl::Inventory_AttachToHolster>(0x0052a481u),
    replace<game::Inventory_EquipWeapon, &reimpl::Inventory_EquipWeapon>(0x0052a719u),
    replace<game::Inventory_DrawWeapon, &reimpl::Inventory_DrawWeapon>(0x00527a29u),
    replace<game::Inventory_SetPrimaryInstant, &reimpl::Inventory_SetPrimaryInstant>(0x00527c2au),
    replace<game::Inventory_DrawPending, &reimpl::Inventory_DrawPending>(0x0052794bu),
    replace<game::LuaHuman_DisableWeapons, &reimpl::LuaHuman_DisableWeapons>(0x005be230u),
    replace<game::LuaHuman_GetAllWeapons, &reimpl::LuaHuman_GetAllWeapons>(0x005bf14cu),
};

std::array<SafetyHookInline, kReplacements.size()> g_hooks;

} // namespace

const Replacement *replaced_at(uintptr_t va)
{
    for (const Replacement &r : kReplacements) {
        if (va >= r.lo && va < r.hi) {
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
}

} // namespace mc2vr::hooks
