# The asset library (docs/asset_library.md): the engine's wad / UCFX / Model / TDB formats, the
# asset files and their inheritance, the package build. GTK-free, dependencies vendored (zlib,
# toml++). Targets: native Linux and win64 (cmake/x86_64-w64-mingw32.cmake) only; nothing links it
# as win32 (the launcher will run the win64 packager as a process). Fixed-width on-disk fields, IEEE
# double arithmetic without contraction: the byte-exact outputs depend on it.
#
# Standalone (native host build of the library, the packager and the tests):
#   cmake -S src/assets -B build/host && cmake --build build/host && ctest --test-dir build/host
# From a parent project: add_subdirectory(src/assets) gives the mc2vr_assets library; the parent
# adds src/packager itself if it wants the CLI.
cmake_minimum_required(VERSION 3.25)

if(NOT DEFINED PROJECT_NAME)
    project(mc2vr_assets LANGUAGES C CXX)
    if(NOT CMAKE_BUILD_TYPE)
        set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
    endif()
    set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
    set(MC2VR_ASSETS_STANDALONE ON)
endif()

get_filename_component(MC2VR_ASSETS_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../.. ABSOLUTE)

# 64-bit only: on i386 the double arithmetic would need -msse2 -mfpmath=sse to stay byte-exact, and
# no 32-bit program links the library (docs/asset_library.md "Build").
if(CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(FATAL_ERROR "mc2vr_assets targets native Linux and win64 only (64-bit)")
endif()

if(NOT TARGET mc2vr_zlib)
    add_subdirectory(${MC2VR_ASSETS_ROOT}/vendor/zlib-1.4 ${CMAKE_CURRENT_BINARY_DIR}/vendor_zlib)
endif()
if(NOT TARGET mc2vr_tomlplusplus)
    add_subdirectory(${MC2VR_ASSETS_ROOT}/vendor/tomlplusplus ${CMAKE_CURRENT_BINARY_DIR}/vendor_tomlplusplus)
endif()

add_library(mc2vr_assets STATIC
    common.cpp
    pynum.cpp
    value.cpp
    ucfx.cpp
    model.cpp
    wad.cpp
    json.cpp
    gltf.cpp
    rigid.cpp
    rigs.cpp
    heads.cpp
    inherit.cpp
    assets.cpp
    models.cpp
    templates.cpp
    scripts.cpp
    package.cpp
)
# Headers are included as "assets/<name>.hpp".
target_include_directories(mc2vr_assets PUBLIC ${MC2VR_ASSETS_ROOT}/src)
target_link_libraries(mc2vr_assets PUBLIC mc2vr_zlib PRIVATE mc2vr_tomlplusplus)
target_compile_features(mc2vr_assets PUBLIC cxx_std_20)
target_compile_options(mc2vr_assets PRIVATE -Wall -Wextra
    # The reference's float results are reproduced bit for bit: no FMA contraction (x86-64 does
    # its doubles in SSE2, no x87 excess precision).
    -ffp-contract=off)

if(MC2VR_ASSETS_STANDALONE)
    add_subdirectory(${MC2VR_ASSETS_ROOT}/src/packager ${CMAKE_BINARY_DIR}/packager)
    enable_testing()
    add_executable(mc2vr_assets_test ${MC2VR_ASSETS_ROOT}/tools/test/test_assets.cpp)
    target_link_libraries(mc2vr_assets_test PRIVATE mc2vr_assets)
    target_compile_definitions(mc2vr_assets_test PRIVATE MC2VR_REPO_DIR="${MC2VR_ASSETS_ROOT}")
    if(WIN32)
        target_link_options(mc2vr_assets_test PRIVATE -static -static-libgcc -static-libstdc++)
    endif()
    add_test(NAME mc2vr_assets_test COMMAND mc2vr_assets_test)
endif()
