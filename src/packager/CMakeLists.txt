# mc2vr_packager: the asset packager CLI over the asset library (docs/asset_library.md). A shipped
# program (native Linux, win64; the launcher will run it for client-side patching), built by src/assets'
# standalone project; the win32 configure builds it natively for the mc2vr_wad target (docs/build.md).
add_executable(mc2vr_packager main.cpp)
target_link_libraries(mc2vr_packager PRIVATE mc2vr_assets)
target_compile_options(mc2vr_packager PRIVATE -Wall -Wextra)
# Defaults relative to the repo.
get_filename_component(MC2VR_PACKAGER_REPO ${CMAKE_CURRENT_SOURCE_DIR}/../.. ABSOLUTE)
target_compile_definitions(mc2vr_packager PRIVATE MC2VR_REPO_DIR="${MC2VR_PACKAGER_REPO}")
if(WIN32)
    target_link_options(mc2vr_packager PRIVATE -static -static-libgcc -static-libstdc++)
endif()
