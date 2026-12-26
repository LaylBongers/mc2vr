# mc2vr_packager: the asset packager CLI over the asset library (docs/asset_library.md), the C++
# port of tools/mc2vr_assets (same commands and arguments). A shipped program (native Linux, win64;
# the launcher will run it for client-side patching), built by src/assets' standalone project
# (build/host); not yet used by the mc2vr_wad target.
add_executable(mc2vr_packager main.cpp)
target_link_libraries(mc2vr_packager PRIVATE mc2vr_assets)
target_compile_options(mc2vr_packager PRIVATE -Wall -Wextra)
# Defaults relative to the repo (as the Python tool's REPO).
get_filename_component(MC2VR_PACKAGER_REPO ${CMAKE_CURRENT_SOURCE_DIR}/../.. ABSOLUTE)
target_compile_definitions(mc2vr_packager PRIVATE MC2VR_REPO_DIR="${MC2VR_PACKAGER_REPO}")
if(WIN32)
    target_link_options(mc2vr_packager PRIVATE -static -static-libgcc -static-libstdc++)
endif()
