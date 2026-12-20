# The poser server's forward pass, feature builder and body against the
# PyTorch / Python reference (data/egoposer/reference.bin from
# tools/egoposer_export.py; docs/poser_server.md "Tests"). x86_64, built by the
# 64-bit configure only:
#   cmake --build build/win64 --target mc2vr_poser_test && wine build/win64/bin/mc2vr_poser_test.exe data/egoposer
if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    add_executable(mc2vr_poser_test EXCLUDE_FROM_ALL test_poser.cpp)
    target_link_libraries(mc2vr_poser_test PRIVATE mc2vr_poser_core)
    target_link_options(mc2vr_poser_test PRIVATE -static -static-libgcc -static-libstdc++ -municode)
    return()
endif()

# Tests of the game call shim (src/game/function.cpp) and the entry for
# reimplemented originals (src/carrier/hooks/entry.cpp), both hand-written asm. Win32
# (i386) like the game; run under Wine:
#   cmake --build build/win32 --target mc2vr_call_shim_test && wine build/win32/bin/mc2vr_call_shim_test.exe
#   cmake --build build/win32 --target mc2vr_game_entry_test && wine build/win32/bin/mc2vr_game_entry_test.exe
#   cmake --build build/win32 --target mc2vr_crash_log_test && wine build/win32/bin/mc2vr_crash_log_test.exe
#   cmake --build build/win32 --target mc2vr_hlsl_test && wine build/win32/bin/mc2vr_hlsl_test.exe
#   cmake --build build/win32 --target mc2vr_display_calibration_test && wine build/win32/bin/mc2vr_display_calibration_test.exe
#   cmake --build build/win32 --target mc2vr_body_retarget_test && wine build/win32/bin/mc2vr_body_retarget_test.exe
#   cmake --build build/win32 --target mc2vr_body_timing_test && wine build/win32/bin/mc2vr_body_timing_test.exe
# Not built by default and never deployed.
add_executable(mc2vr_call_shim_test EXCLUDE_FROM_ALL
    test_call_shim.cpp
)
target_link_libraries(mc2vr_call_shim_test PRIVATE mc2vr_game)
target_link_options(mc2vr_call_shim_test PRIVATE -static -static-libgcc -static-libstdc++)

add_executable(mc2vr_game_entry_test EXCLUDE_FROM_ALL
    test_game_entry.cpp
    ${PROJECT_SOURCE_DIR}/src/carrier/hooks/entry.cpp
)
target_include_directories(mc2vr_game_entry_test PRIVATE ${PROJECT_SOURCE_DIR}/src/carrier)
target_link_libraries(mc2vr_game_entry_test PRIVATE mc2vr_game)
target_link_options(mc2vr_game_entry_test PRIVATE -static -static-libgcc -static-libstdc++)
# SSE like the carrier: the test clobbers XMM5..XMM7 to check the entry restores them.
target_compile_options(mc2vr_game_entry_test PRIVATE -msse2 -mfpmath=sse)

add_executable(mc2vr_crash_log_test EXCLUDE_FROM_ALL
    test_crash_log.cpp
    ${PROJECT_SOURCE_DIR}/src/carrier/crash_log.cpp
    ${PROJECT_SOURCE_DIR}/src/carrier/log.cpp
)
target_include_directories(mc2vr_crash_log_test PRIVATE ${PROJECT_SOURCE_DIR}/src/carrier)
target_link_options(mc2vr_crash_log_test PRIVATE -static -static-libgcc -static-libstdc++)

# The modern composite's calibration (reimpl/render/display_calibration.cpp),
# with the carrier's float options.
add_executable(mc2vr_display_calibration_test EXCLUDE_FROM_ALL
    test_display_calibration.cpp
    ${PROJECT_SOURCE_DIR}/src/carrier/reimpl/render/display_calibration.cpp
)
target_include_directories(mc2vr_display_calibration_test PRIVATE ${PROJECT_SOURCE_DIR}/src/carrier)
target_link_options(mc2vr_display_calibration_test PRIVATE -static -static-libgcc -static-libstdc++)
target_compile_options(mc2vr_display_calibration_test PRIVATE -msse2 -mfpmath=sse)

# The full-body retarget's math (vr/body_retarget.cpp): quaternion helpers and
# the two-bone IK always; the real skeletons when given a carrier log with a
# skeleton dump and the exported SMPL-H rest joints (docs/full_body.md):
#   cmake --build build/win32 --target mc2vr_body_retarget_test && \
#   wine build/win32/bin/mc2vr_body_retarget_test.exe <GAME_DIR>/mc2vr/mc2vr_carrier.log data/egoposer
add_executable(mc2vr_body_retarget_test EXCLUDE_FROM_ALL
    test_body_retarget.cpp
    ${PROJECT_SOURCE_DIR}/src/carrier/vr/body_retarget.cpp
    ${PROJECT_SOURCE_DIR}/src/carrier/vr/body_timing.cpp
    ${PROJECT_SOURCE_DIR}/src/carrier/vr/foot_plant.cpp
)
target_include_directories(mc2vr_body_retarget_test PRIVATE ${PROJECT_SOURCE_DIR}/src/carrier ${PROJECT_SOURCE_DIR}/src)
target_link_options(mc2vr_body_retarget_test PRIVATE -static -static-libgcc -static-libstdc++)
target_compile_options(mc2vr_body_retarget_test PRIVATE -msse2 -mfpmath=sse)

# The body's timing (vr/body_timing.cpp): the served bodies resampled to a
# frame's display time (exact at body times, monotonic between, the bounded
# extrapolation, the reset at a discontinuity) and the grip latch:
#   cmake --build build/win32 --target mc2vr_body_timing_test && wine build/win32/bin/mc2vr_body_timing_test.exe
add_executable(mc2vr_body_timing_test EXCLUDE_FROM_ALL
    test_body_timing.cpp
    ${PROJECT_SOURCE_DIR}/src/carrier/vr/body_timing.cpp
)
target_include_directories(mc2vr_body_timing_test PRIVATE ${PROJECT_SOURCE_DIR}/src/carrier ${PROJECT_SOURCE_DIR}/src)
target_link_options(mc2vr_body_timing_test PRIVATE -static -static-libgcc -static-libstdc++)
target_compile_options(mc2vr_body_timing_test PRIVATE -msse2 -mfpmath=sse)

# The build-time HLSL pipeline (cmake/hlsl.cmake): a shader compiled with the
# project's d3dcompiler_43 keeps the game's bool-register static branches.
#   cmake --build build/win32 --target mc2vr_hlsl_test && wine build/win32/bin/mc2vr_hlsl_test.exe
add_executable(mc2vr_hlsl_test EXCLUDE_FROM_ALL test_hlsl.cpp)
mc2vr_hlsl(mc2vr_hlsl_test hlsl/static_bool.hlsl ENTRY main PROFILE ps_3_0 SYMBOL test_static_bool_ps)
target_link_options(mc2vr_hlsl_test PRIVATE -static -static-libgcc -static-libstdc++)

# The carrier <-> poser server path across the architectures: this i386 exe
# drives the real vr/poser_link.cpp against the real x86_64 server (needs both
# builds and the exported data; docs/poser_server.md "Tests"):
#   cmake --build build/win32 --target mc2vr_poser_link_test && \
#   wine build/win32/bin/mc2vr_poser_link_test.exe build/win64/bin/mc2vr_poser.exe data/egoposer
add_executable(mc2vr_poser_link_test EXCLUDE_FROM_ALL
    test_poser_link.cpp
    ${PROJECT_SOURCE_DIR}/src/carrier/vr/poser_link.cpp
    ${PROJECT_SOURCE_DIR}/src/carrier/log.cpp
)
target_include_directories(mc2vr_poser_link_test PRIVATE ${PROJECT_SOURCE_DIR}/src/carrier ${PROJECT_SOURCE_DIR}/src)
target_include_directories(mc2vr_poser_link_test SYSTEM PRIVATE
    ${PROJECT_SOURCE_DIR}/vendor/openxr-sdk/include ${PROJECT_SOURCE_DIR}/vendor/vulkan-headers/include)
target_compile_features(mc2vr_poser_link_test PRIVATE cxx_std_23)
target_compile_definitions(mc2vr_poser_link_test PRIVATE UNICODE _UNICODE)
target_link_options(mc2vr_poser_link_test PRIVATE -static -static-libgcc -static-libstdc++)
