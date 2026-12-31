# Carrier: the DLL the launcher injects. Hosts SafetyHook, the OpenXR session
# and (later) the hot-swappable gameplay-mod module — keep it thin (docs/carrier.md,
# motion-control track).
add_library(mc2vr_carrier SHARED
    # Infrastructure: attach, conf, log, build lock.
    crash_log.cpp
    dllmain.cpp
    init.cpp
    log.cpp
    mod_data.cpp
    sha256.c
    # hooks/: every attachment to game code (docs/code_structure.md).
    hooks/adaptation.cpp
    hooks/body_controller.cpp
    hooks/camera_table.cpp
    hooks/cull_frustum.cpp
    hooks/depth_state.cpp
    hooks/device.cpp
    hooks/frame_tick.cpp
    hooks/hud.cpp
    hooks/scripts.cpp
    hooks/interaction.cpp
    hooks/weapons.cpp
    hooks/head_hide.cpp
    hooks/install.cpp
    hooks/occlusion_queries.cpp
    hooks/shader_reimpl.cpp
    hooks/bloom_targets.cpp
    hooks/linear_scene.cpp
    hooks/ps_output_decode.cpp
    hooks/camera_shake.cpp
    hooks/controls.cpp
    hooks/entry.cpp
    hooks/reimpl.cpp
    hooks/render_outputs.cpp
    hooks/render_size.cpp
    hooks/satellite_designator.cpp
    hooks/site.cpp
    hooks/vr_components.cpp
    # reimpl/: reimplemented game systems (docs/reimpl.md).
    reimpl/camera/cam_car_update.cpp
    reimpl/vehicle/car_wheel_steer.cpp
    reimpl/vehicle/seat_controller_boat.cpp
    reimpl/vehicle/seat_controller_car.cpp
    reimpl/camera/cam_human_update.cpp
    reimpl/camera/slot_settings.cpp
    reimpl/render/begin_submit.cpp
    reimpl/render/bloom_emit_passes.cpp
    reimpl/render/build_camera_constants.cpp
    reimpl/render/build_scene_records.cpp
    reimpl/render/clouds_emit.cpp
    reimpl/render/display_calibration.cpp
    reimpl/render/sky_emit.cpp
    reimpl/render/end_sub_view.cpp
    reimpl/render/fit_shadow_cascades.cpp
    reimpl/render/mesh_batch.cpp
    reimpl/render/spatial_grid.cpp
    reimpl/render/material_flags.cpp
    reimpl/render/publish_frame.cpp
    reimpl/render/render_cmd.cpp
    reimpl/render/sampler_states.cpp
    reimpl/render/setup_viewports.cpp
    reimpl/render/shadow_surfaces.cpp
    reimpl/render/submit_to_gpu.cpp
    reimpl/render/view_objects.cpp
    reimpl/resources/frontend_packages.cpp
    reimpl/terrain/quadtree_walk.cpp
    reimpl/input/pad_masks.cpp
    reimpl/input/update_mouse.cpp
    reimpl/ai/track_pose.cpp
    reimpl/physics/frame_step.cpp
    reimpl/physics/human_commands.cpp
    reimpl/physics/stance.cpp
    reimpl/player/aim_ray.cpp
    reimpl/player/context_action.cpp
    reimpl/player/select_view_mode.cpp
    reimpl/player/throw_velocity.cpp
    reimpl/weapons/inventory_draw.cpp
    reimpl/weapons/inventory_holster.cpp
    reimpl/weapons/inventory_holster_done.cpp
    reimpl/weapons/inventory_secondary.cpp
    reimpl/weapons/inventory_switch.cpp
    reimpl/weapons/inventory_visibility.cpp
    reimpl/weapons/lua_disable_weapons.cpp
    reimpl/weapons/lua_get_all_weapons.cpp
    reimpl/gui/begin_display.cpp
    reimpl/gui/draw_view_widgets.cpp
    reimpl/gui/movie_widget_draw.cpp
    reimpl/gui/on_screen_resize.cpp
    reimpl/gui/widget_layout.cpp
    reimpl/gui/widget_mouse_hit.cpp
    reimpl/hud/ammo_state.cpp
    reimpl/hud/draw_quad.cpp
    reimpl/hud/hud_weapons_poll.cpp
    reimpl/hud/offscreen_indicators.cpp
    reimpl/hud/reticle_state.cpp
    reimpl/weapons/weapon_scatter.cpp
    reimpl/weapons/throwable_events.cpp
    reimpl/weapons/weapon_trigger.cpp
    reimpl/weapons/weapon_update_fire.cpp
    # vr/: the VR implementation, plain C++.
    vr/adaptation.cpp
    vr/atlas_once.cpp
    vr/camera_table.cpp
    vr/cull_frustum.cpp
    vr/body_align.cpp
    vr/body_retarget.cpp
    vr/body_timing.cpp
    vr/foot_plant.cpp
    vr/first_person.cpp
    vr/full_body.cpp
    vr/room_scale.cpp
    vr/crouch.cpp
    vr/interaction.cpp
    vr/interaction_game.cpp
    vr/grab_rings.cpp
    vr/weapons.cpp
    vr/weapons_provider.cpp
    vr/body_slot.cpp
    vr/hand_use.cpp
    vr/secondary_slot.cpp
    vr/secondary_slot_engine.cpp
    vr/support_slot.cpp
    vr/body_zones.cpp
    vr/controls.cpp
    vr/device_params.cpp
    vr/eye_replay.cpp
    vr/eye_share.cpp
    vr/gui_layers.cpp
    vr/gui_layer_targets.cpp
    vr/hud.cpp
    vr/ui_compositor.cpp
    vr/ui_pointer.cpp
    vr/ui_stage.cpp
    vr/vr_menu.cpp
    vr/msaa.cpp
    vr/occlusion_queries.cpp
    vr/pacing.cpp
    vr/player_calibration.cpp
    vr/seat_view.cpp
    vr/steering_wheel.cpp
    vr/steering_wheel_object.cpp
    vr/hand_panels.cpp
    vr/pda_handheld.cpp
    vr/satellite_designator.cpp
    vr/satellite_feed.cpp
    vr/vr_display.cpp
    vr/head_hide.cpp
    vr/view_fade.cpp
    vr/poser_link.cpp
    vr/render_outputs.cpp
    vr/render_size.cpp
    vr/script_api.cpp
    vr/reversed_z.cpp
    vr/tracking.cpp
    vr/shader_constants.cpp
    vr/view_rewrite.cpp
    vr/world_markers.cpp
    vr/vp_camera.cpp
    vr/xr_present.cpp
    vr/xr_runtime.cpp
    vr/xr_session.cpp
    # debug/: debugging tools, self-contained (conf-gated, default off).
    debug/build_census.cpp
    debug/camera_census.cpp
    debug/census_hooks.cpp
    debug/gameplay_census.cpp
    debug/pe_image.cpp
    debug/prof.cpp
    debug/prof_gpu.cpp
    debug/prof_samples.cpp
    debug/prof_scopes.cpp
    debug/prof_waits.cpp
    debug/gui_census.cpp
    debug/material_census.cpp
    debug/depth_census.cpp
    debug/light_census.cpp
    debug/occlusion_off.cpp
    debug/render_dump.cpp
    debug/skeleton_dump.cpp
    debug/vm_dump.cpp
    debug/watch.cpp
)

# The linear pipeline's present-path encode (hooks/linear_scene.hpp): the carrier's own, not a game shader.
mc2vr_hlsl(mc2vr_carrier hooks/LinearEncodeFP.hlsl ENTRY main PROFILE ps_2_0 SYMBOL LinearEncodeFP)
# The grab indicator rings (vr/grab_rings.hpp): the carrier's own.
mc2vr_hlsl(mc2vr_carrier vr/GrabRing.hlsl ENTRY vs_main PROFILE vs_3_0 SYMBOL GrabRingVP)
mc2vr_hlsl(mc2vr_carrier vr/GrabRing.hlsl ENTRY ps_main PROFILE ps_3_0 SYMBOL GrabRingFP)
# The stereo 3D UI panel & controller laser beam (vr/ui_compositor.cpp).
mc2vr_hlsl(mc2vr_carrier vr/UiPanel.hlsl ENTRY vs_main PROFILE vs_3_0 SYMBOL UiPanelVP)
mc2vr_hlsl(mc2vr_carrier vr/UiPanel.hlsl ENTRY ps_panel PROFILE ps_3_0 SYMBOL UiPanelFP)
mc2vr_hlsl(mc2vr_carrier vr/UiPanel.hlsl ENTRY ps_beam PROFILE ps_3_0 SYMBOL UiBeamFP)
# The overhead satellite camera tonemap/blit shader (vr/satellite_feed.cpp).
mc2vr_hlsl(mc2vr_carrier vr/SatelliteBlit.hlsl ENTRY vs_main PROFILE vs_3_0 SYMBOL SatelliteBlitVP)
mc2vr_hlsl(mc2vr_carrier vr/SatelliteBlit.hlsl ENTRY ps_main PROFILE ps_3_0 SYMBOL SatelliteBlitFP)

# Reimplemented shaders (reimpl/shaders/, docs/shaders.md): HLSL compiled at
# build time into generated/shaders/<name>.h (cmake/hlsl.cmake). At most two
# builds each: classic (<name>) and modern (<name>_modern, MC2VR_SHADING_MODERN=1:
# conf shading=modern, the linear pipeline; docs/post_modern.md).
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/PgBillboardTreeFP.hlsl ENTRY main PROFILE ps_3_0 SYMBOL PgBillboardTreeFP)
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/PgBillboardTreeFP.hlsl ENTRY main PROFILE ps_3_0 SYMBOL PgBillboardTreeFP_modern
           DEFINES MC2VR_SHADING_MODERN=1)
# The refraction and the water: in the modern builds the scene reads re-encoded, the result decoded.
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/PgDiffRefract.hlsl ENTRY main PROFILE ps_3_0 SYMBOL PgDiffRefractFP)
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/PgDiffRefract.hlsl ENTRY main PROFILE ps_3_0 SYMBOL PgDiffRefractFP_modern
           DEFINES MC2VR_SHADING_MODERN=1)
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/PgDiffRefract.hlsl ENTRY main PROFILE ps_3_0 SYMBOL PgDiffRefractNormFP
           DEFINES MC2VR_PGDIFF_REFRACT_NORM=1)
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/PgDiffRefract.hlsl ENTRY main PROFILE ps_3_0 SYMBOL PgDiffRefractNormFP_modern
           DEFINES MC2VR_PGDIFF_REFRACT_NORM=1 MC2VR_SHADING_MODERN=1)
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/PgUnderwaterFP.hlsl ENTRY main PROFILE ps_3_0 SYMBOL PgUnderwaterFP)
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/PgUnderwaterFP.hlsl ENTRY main PROFILE ps_3_0 SYMBOL PgUnderwaterFP_modern
           DEFINES MC2VR_SHADING_MODERN=1)
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/PgWaterFPDWE.hlsl ENTRY main PROFILE ps_3_0 SYMBOL PgWaterFPDWE)
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/PgWaterFPDWE.hlsl ENTRY main PROFILE ps_3_0 SYMBOL PgWaterFPDWE_modern
           DEFINES MC2VR_SHADING_MODERN=1)
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/PgWaterFP.hlsl ENTRY main PROFILE ps_3_0 SYMBOL PgWaterFP)
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/PgWaterFP.hlsl ENTRY main PROFILE ps_3_0 SYMBOL PgWaterFP_modern
           DEFINES MC2VR_SHADING_MODERN=1)
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/PgWaterFP.hlsl ENTRY main PROFILE ps_3_0 SYMBOL PgWaterFPbl DEFINES MC2VR_WATER_BL=1)
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/PgWaterFP.hlsl ENTRY main PROFILE ps_3_0 SYMBOL PgWaterFPbl_modern
           DEFINES MC2VR_WATER_BL=1 MC2VR_SHADING_MODERN=1)
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/PgWaterFP.hlsl ENTRY main PROFILE ps_3_0 SYMBOL PgWaterFP_LI DEFINES MC2VR_WATER_LI=1)
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/PgWaterFP.hlsl ENTRY main PROFILE ps_3_0 SYMBOL PgWaterFP_LI_modern
           DEFINES MC2VR_WATER_LI=1 MC2VR_SHADING_MODERN=1)
# Modern only (classic keeps the game's originals): the effects, the sky dome,
# the cloud layer's lighting and the luminance measure.
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/PgFXFP.hlsl ENTRY main PROFILE ps_3_0 SYMBOL PgFXFP_modern
           DEFINES MC2VR_SHADING_MODERN=1)
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/PgSkyFP.hlsl ENTRY main PROFILE ps_3_0 SYMBOL PgSkyFP_modern
           DEFINES MC2VR_SHADING_MODERN=1)
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/PgCloudRenderFP1.hlsl ENTRY main PROFILE ps_3_0 SYMBOL PgCloudRenderFP1_modern
           DEFINES MC2VR_SHADING_MODERN=1)
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/PgLogLuminanceFP.hlsl ENTRY main PROFILE ps_3_0 SYMBOL PgLogLuminanceFP_modern
           DEFINES MC2VR_SHADING_MODERN=1)
# The bloom chain, linear in fp16 targets (docs/bloom.md); the modern post
# chain (docs/post_modern.md): the linear bloom and the tone mapping.
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/PgDownSample.hlsl ENTRY main PROFILE ps_3_0 SYMBOL PgDownSampleFP2
           DEFINES MC2VR_DOWNSAMPLE_FIRST=1)
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/PgDownSample.hlsl ENTRY main PROFILE ps_3_0 SYMBOL PgDownSampleFP2_modern
           DEFINES MC2VR_DOWNSAMPLE_FIRST=1 MC2VR_SHADING_MODERN=1)
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/PgDownSample.hlsl ENTRY main PROFILE ps_3_0 SYMBOL PgDownSampleFP3)
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/PgBlur.hlsl ENTRY main PROFILE ps_3_0 SYMBOL PgBlurHFP)
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/PgBlur.hlsl ENTRY main PROFILE ps_3_0 SYMBOL PgBlurVFP DEFINES MC2VR_BLUR_V=1)
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/PgBloomCombinerFP.hlsl ENTRY main PROFILE ps_3_0 SYMBOL PgBloomCombinerFP)
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/PgBloomCombinerFP.hlsl ENTRY main PROFILE ps_3_0 SYMBOL PgBloomCombinerFP_modern
           DEFINES MC2VR_SHADING_MODERN=1)
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/PgToneMappingFP.hlsl ENTRY main PROFILE ps_3_0 SYMBOL PgToneMappingFP)
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/PgToneMappingFP.hlsl ENTRY main PROFILE ps_3_0 SYMBOL PgToneMappingFP_modern
           DEFINES MC2VR_SHADING_MODERN=1)
# The eye adaptation, unclamped as on the Xbox 360 (docs/bloom.md).
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/PgAdaptiveLuminanceFP.hlsl ENTRY main PROFILE ps_3_0 SYMBOL PgAdaptiveLuminanceFP)
# The two stock depth comparers, reversed-Z (docs/depth_precision.md).
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/Pg2DDepthFP.hlsl ENTRY main PROFILE ps_3_0 SYMBOL Pg2DDepthFP)
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/PgZPassWaterFP.hlsl ENTRY main PROFILE ps_3_0 SYMBOL PgZPassWaterFP)
# The screen-space vertex shaders, the depth under reversed-Z (reimpl/shaders/screen_depth.hlsli).
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/Pg2D.hlsl ENTRY main PROFILE vs_3_0 SYMBOL Pg2DVP)
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/Pg2D.hlsl ENTRY main PROFILE vs_3_0 SYMBOL Pg2DDepthVP DEFINES MC2VR_2D_DEPTH=1)
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/Pg2D.hlsl ENTRY main PROFILE vs_3_0 SYMBOL PgAtmosphereVP DEFINES MC2VR_2D_ATMOSPHERE=1)
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/Pg2D.hlsl ENTRY main PROFILE vs_3_0 SYMBOL Pg2DDepthFilterVP DEFINES MC2VR_2D_FILTER=1)
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/PgRainVP.hlsl ENTRY main PROFILE vs_3_0 SYMBOL PgRainVP)
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/PgScaleformVP.hlsl ENTRY main PROFILE vs_3_0 SYMBOL PgScaleformGlyphVP)
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/PgScaleformVP.hlsl ENTRY main PROFILE vs_3_0 SYMBOL PgScaleformStripVP
           DEFINES MC2VR_SCALEFORM_STRIP=1)
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/PgWaterWakeVP.hlsl ENTRY main PROFILE vs_3_0 SYMBOL PgWaterWakeVP)
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/PgWaterWakeVP.hlsl ENTRY main PROFILE vs_3_0 SYMBOL PgWaterHeightMapVP
           DEFINES MC2VR_WATER_HEIGHTMAP=1)
# Cloud render 2's vertex shader: its screen uv from the stock-sense depth under reversed-Z (docs/clouds.md).
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/PgCloudRenderVP2.hlsl ENTRY main PROFILE vs_3_0 SYMBOL PgCloudRenderVP2)
# The water surface's vertex shaders, by wave blocks: the refraction scale from the stock-sense depth under reversed-Z (docs/depth_precision.md).
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/PgWaterVP.hlsl ENTRY main PROFILE vs_3_0 SYMBOL PgWaterVP0_NVT DEFINES MC2VR_WATER_WAVE_BLOCKS=2)
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/PgWaterVP.hlsl ENTRY main PROFILE vs_3_0 SYMBOL PgWaterVP3_NVT DEFINES MC2VR_WATER_WAVE_BLOCKS=3)
mc2vr_hlsl(mc2vr_carrier reimpl/shaders/PgWaterVP.hlsl ENTRY main PROFILE vs_3_0 SYMBOL PgWaterVP5_NVT DEFINES MC2VR_WATER_WAVE_BLOCKS=5)

# Each family in its 7 light variants (reimpl/shaders/lights.hlsli), named as
# the originals' .sho files: <suffix>:<point lights 0|1>:<spot lights 0|1>:<_li 0|1>.
set(MC2VR_LIGHT_VARIANTS
    ":0:0:0" "_pl:1:0:0" "_pl_li:1:0:1" "_pl_sl:1:1:0" "_pl_sl_li:1:1:1" "_sl:0:1:0" "_sl_li:0:1:1")
# A family is <name> (source <name>.hlsl) or <name>:<source>:<defines,...>
# (one source built per family with feature defines, e.g. PgDiff.hlsl).
set(MC2VR_LIGHT_FAMILIES
    PgFastFP PgScrubLightFP PgDecal2FP
    "PgDiffSpecNormAmbOccFP:PgDiff:MC2VR_PGDIFF_SPEC=1,MC2VR_PGDIFF_NORM=1,MC2VR_PGDIFF_AMBOCC=1"
    "PgDiffSpecNormFP:PgDiff:MC2VR_PGDIFF_SPEC=1,MC2VR_PGDIFF_NORM=1"
    "PgDiffSpecMetalNormFP:PgDiff:MC2VR_PGDIFF_SPEC=1,MC2VR_PGDIFF_NORM=1,MC2VR_PGDIFF_METAL=1"
    "PgDiffAmbOccFP:PgDiff:MC2VR_PGDIFF_AMBOCC=1"
    "PgDiffAmbOccRimFP:PgDiff:MC2VR_PGDIFF_AMBOCC=1,MC2VR_PGDIFF_RIM=1"
    "PgDiffEmisAmbOccFP:PgDiff:MC2VR_PGDIFF_EMIS=1,MC2VR_PGDIFF_AMBOCC=1"
    "PgDiffEmisAmbOccRimFP:PgDiff:MC2VR_PGDIFF_EMIS=1,MC2VR_PGDIFF_AMBOCC=1,MC2VR_PGDIFF_RIM=1"
    "PgDiffEmisFP:PgDiff:MC2VR_PGDIFF_EMIS=1"
    "PgDiffEmisRimFP:PgDiff:MC2VR_PGDIFF_EMIS=1,MC2VR_PGDIFF_RIM=1"
    "PgDiffFP:PgDiff:"
    "PgDiffRimFP:PgDiff:MC2VR_PGDIFF_RIM=1"
    "PgDiffSpecAmbOccFP:PgDiff:MC2VR_PGDIFF_SPEC=1,MC2VR_PGDIFF_AMBOCC=1"
    "PgDiffSpecAmbOccRimFP:PgDiff:MC2VR_PGDIFF_SPEC=1,MC2VR_PGDIFF_AMBOCC=1,MC2VR_PGDIFF_RIM=1"
    "PgDiffSpecFP:PgDiff:MC2VR_PGDIFF_SPEC=1"
    "PgDiffSpecMetalAmbOccFP:PgDiff:MC2VR_PGDIFF_SPEC=1,MC2VR_PGDIFF_METAL=1,MC2VR_PGDIFF_AMBOCC=1"
    "PgDiffSpecMetalAmbOccRimFP:PgDiff:MC2VR_PGDIFF_SPEC=1,MC2VR_PGDIFF_METAL=1,MC2VR_PGDIFF_AMBOCC=1,MC2VR_PGDIFF_RIM=1"
    "PgDiffSpecMetalFP:PgDiff:MC2VR_PGDIFF_SPEC=1,MC2VR_PGDIFF_METAL=1"
    "PgDiffSpecMetalNormAmbOccFP:PgDiff:MC2VR_PGDIFF_SPEC=1,MC2VR_PGDIFF_METAL=1,MC2VR_PGDIFF_NORM=1,MC2VR_PGDIFF_AMBOCC=1"
    "PgDiffSpecMetalNormAmbOccRimFP:PgDiff:MC2VR_PGDIFF_SPEC=1,MC2VR_PGDIFF_METAL=1,MC2VR_PGDIFF_NORM=1,MC2VR_PGDIFF_AMBOCC=1,MC2VR_PGDIFF_RIM=1"
    "PgDiffSpecMetalNormRimFP:PgDiff:MC2VR_PGDIFF_SPEC=1,MC2VR_PGDIFF_METAL=1,MC2VR_PGDIFF_NORM=1,MC2VR_PGDIFF_RIM=1"
    "PgDiffSpecMetalRimFP:PgDiff:MC2VR_PGDIFF_SPEC=1,MC2VR_PGDIFF_METAL=1,MC2VR_PGDIFF_RIM=1"
    "PgDiffSpecNormAmbOccRimFP:PgDiff:MC2VR_PGDIFF_SPEC=1,MC2VR_PGDIFF_NORM=1,MC2VR_PGDIFF_AMBOCC=1,MC2VR_PGDIFF_RIM=1"
    "PgDiffSpecNormRimFP:PgDiff:MC2VR_PGDIFF_SPEC=1,MC2VR_PGDIFF_NORM=1,MC2VR_PGDIFF_RIM=1"
    "PgDiffSpecReflAmbOccFP:PgDiff:MC2VR_PGDIFF_SPEC=1,MC2VR_PGDIFF_REFL=1,MC2VR_PGDIFF_AMBOCC=1"
    "PgDiffSpecReflAmbOccRimFP:PgDiff:MC2VR_PGDIFF_SPEC=1,MC2VR_PGDIFF_REFL=1,MC2VR_PGDIFF_AMBOCC=1,MC2VR_PGDIFF_RIM=1"
    "PgDiffSpecReflFP:PgDiff:MC2VR_PGDIFF_SPEC=1,MC2VR_PGDIFF_REFL=1"
    "PgDiffSpecReflNormAmbOccFP:PgDiff:MC2VR_PGDIFF_SPEC=1,MC2VR_PGDIFF_REFL=1,MC2VR_PGDIFF_NORM=1,MC2VR_PGDIFF_AMBOCC=1"
    "PgDiffSpecReflNormAmbOccRimFP:PgDiff:MC2VR_PGDIFF_SPEC=1,MC2VR_PGDIFF_REFL=1,MC2VR_PGDIFF_NORM=1,MC2VR_PGDIFF_AMBOCC=1,MC2VR_PGDIFF_RIM=1"
    "PgDiffSpecReflNormFP:PgDiff:MC2VR_PGDIFF_SPEC=1,MC2VR_PGDIFF_REFL=1,MC2VR_PGDIFF_NORM=1"
    "PgDiffSpecReflNormRimFP:PgDiff:MC2VR_PGDIFF_SPEC=1,MC2VR_PGDIFF_REFL=1,MC2VR_PGDIFF_NORM=1,MC2VR_PGDIFF_RIM=1"
    "PgDiffSpecReflRimFP:PgDiff:MC2VR_PGDIFF_SPEC=1,MC2VR_PGDIFF_REFL=1,MC2VR_PGDIFF_RIM=1"
    "PgDiffSpecRimFP:PgDiff:MC2VR_PGDIFF_SPEC=1,MC2VR_PGDIFF_RIM=1"
    "PgDiffSpecSSSAmbOccFP:PgDiff:MC2VR_PGDIFF_SPEC=1,MC2VR_PGDIFF_SSS=1,MC2VR_PGDIFF_AMBOCC=1"
    "PgDiffSpecSSSAmbOccRimFP:PgDiff:MC2VR_PGDIFF_SPEC=1,MC2VR_PGDIFF_SSS=1,MC2VR_PGDIFF_AMBOCC=1,MC2VR_PGDIFF_RIM=1"
    "PgDiffSpecSSSFP:PgDiff:MC2VR_PGDIFF_SPEC=1,MC2VR_PGDIFF_SSS=1"
    "PgDiffSpecSSSNormAmbOccFP:PgDiff:MC2VR_PGDIFF_SPEC=1,MC2VR_PGDIFF_SSS=1,MC2VR_PGDIFF_NORM=1,MC2VR_PGDIFF_AMBOCC=1"
    "PgDiffSpecSSSNormAmbOccRimFP:PgDiff:MC2VR_PGDIFF_SPEC=1,MC2VR_PGDIFF_SSS=1,MC2VR_PGDIFF_NORM=1,MC2VR_PGDIFF_AMBOCC=1,MC2VR_PGDIFF_RIM=1"
    "PgDiffSpecSSSNormFP:PgDiff:MC2VR_PGDIFF_SPEC=1,MC2VR_PGDIFF_SSS=1,MC2VR_PGDIFF_NORM=1"
    "PgDiffSpecSSSNormRimFP:PgDiff:MC2VR_PGDIFF_SPEC=1,MC2VR_PGDIFF_SSS=1,MC2VR_PGDIFF_NORM=1,MC2VR_PGDIFF_RIM=1"
    "PgDiffSpecSSSRimFP:PgDiff:MC2VR_PGDIFF_SPEC=1,MC2VR_PGDIFF_SSS=1,MC2VR_PGDIFF_RIM=1"
    "PgTerrainMeshFP:PgTerrainMesh:MC2VR_TERRAIN_LAYERS=0"
    "PgTerrainMeshFP1D:PgTerrainMesh:MC2VR_TERRAIN_LAYERS=1"
    "PgTerrainMeshFP2D:PgTerrainMesh:MC2VR_TERRAIN_LAYERS=2"
    "PgTerrainMeshFP3D:PgTerrainMesh:MC2VR_TERRAIN_LAYERS=3"
    "PgTerrainMeshFP4D:PgTerrainMesh:MC2VR_TERRAIN_LAYERS=4")
foreach(entry IN LISTS MC2VR_LIGHT_FAMILIES)
    string(REPLACE ":" ";" f "${entry}")
    list(GET f 0 family)
    set(source ${family})
    set(features "")
    list(LENGTH f nf)
    if(nf GREATER 1)
        list(GET f 1 source)
        list(GET f 2 features)
        string(REPLACE "," ";" features "${features}")
    endif()
    foreach(variant IN LISTS MC2VR_LIGHT_VARIANTS)
        string(REPLACE ":" ";" v "${variant}")
        list(GET v 0 suffix)
        list(GET v 1 point)
        list(GET v 2 spot)
        list(GET v 3 li)
        mc2vr_hlsl(mc2vr_carrier reimpl/shaders/${source}.hlsl ENTRY main PROFILE ps_3_0
                   SYMBOL ${family}${suffix}
                   DEFINES ${features} MC2VR_POINT_LIGHTS=${point} MC2VR_SPOT_LIGHTS=${spot} MC2VR_LIGHTS_LI=${li})
        # ... and modern: physically based, lit in linear light (reimpl/shaders/linear.hlsli).
        mc2vr_hlsl(mc2vr_carrier reimpl/shaders/${source}.hlsl ENTRY main PROFILE ps_3_0
                   SYMBOL ${family}${suffix}_modern
                   DEFINES ${features} MC2VR_POINT_LIGHTS=${point} MC2VR_SPOT_LIGHTS=${spot} MC2VR_LIGHTS_LI=${li}
                           MC2VR_SHADING_MODERN=1)
    endforeach()
endforeach()

# Reimplemented engine code does float math like the original: scalar SSE
# (mulss/addss), not the i686 default x87, whose extended precision would
# change the rounding of e.g. a*b+c.
file(GLOB MC2VR_REIMPL_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/reimpl/*/*.cpp)
set_source_files_properties(${MC2VR_REIMPL_SOURCES} PROPERTIES COMPILE_OPTIONS "-msse2;-mfpmath=sse")

# MinGW would otherwise name it libmc2vr_carrier.dll; LoadLibraryW in the
# launcher and the deploy script both expect mc2vr_carrier.dll.
set_target_properties(mc2vr_carrier PROPERTIES PREFIX "")

# OpenXR and Vulkan: headers only. The carrier negotiates with the OpenXR
# runtime DLL itself and takes Vulkan from the library DXVK loaded
# (docs/xr_session.md).
target_include_directories(mc2vr_carrier PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/src  # common/ (shared with the launcher and the poser server)
)
target_include_directories(mc2vr_carrier SYSTEM PRIVATE
    ${CMAKE_SOURCE_DIR}/vendor/openxr-sdk/include
    ${CMAKE_SOURCE_DIR}/vendor/vulkan-headers/include
)

target_compile_definitions(mc2vr_carrier PRIVATE UNICODE _UNICODE)

target_link_libraries(mc2vr_carrier PRIVATE safetyhook mc2vr_game)

# Static runtimes: an injected DLL must not depend on libstdc++-6.dll etc.
# being present in the Wine prefix.
target_link_options(mc2vr_carrier PRIVATE -static -static-libgcc -static-libstdc++)

# The device hooks use __builtin_return_address(0) for caller-site evidence;
# keep frame pointers so it is reliable on i386.
target_compile_options(mc2vr_carrier PRIVATE -fno-omit-frame-pointer)
