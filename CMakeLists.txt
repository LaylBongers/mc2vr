cmake_minimum_required(VERSION 3.25)

project(mc2vr LANGUAGES C CXX)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

# compile_commands.json for clangd (.clangd points it at build/win32), with
# include paths inline rather than in the MinGW toolchain's response files.
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_C_USE_RESPONSE_FILE_FOR_INCLUDES OFF)
set(CMAKE_CXX_USE_RESPONSE_FILE_FOR_INCLUDES OFF)

# Single output dir: launch.sh deploys from build/win32/bin/.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

# Two configures (docs/build.md): build/win32 (i386: the launcher, the
# carrier and their tests; the game is i386, and a 64-bit carrier silently
# fails to inject) and build/win64 (x86_64: only the poser server and its
# test, docs/poser_server.md). The toolchain file selects the compilers —
# refuse a native build so the mistake is loud instead of silent.
if(NOT CMAKE_C_COMPILER_TARGET AND NOT CMAKE_TOOLCHAIN_FILE AND NOT WIN32)
    message(FATAL_ERROR
        "Use the MinGW cross toolchains: "
        "cmake -B build/win32 -DCMAKE_TOOLCHAIN_FILE=cmake/i686-w64-mingw32.cmake, "
        "cmake -B build/win64 -DCMAKE_TOOLCHAIN_FILE=cmake/x86_64-w64-mingw32.cmake")
endif()
if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    add_subdirectory(src/poser)
    add_subdirectory(tools/test)
    return()
endif()
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(FATAL_ERROR "unexpected pointer size: use cmake/i686-w64-mingw32.cmake or cmake/x86_64-w64-mingw32.cmake")
endif()

include(cmake/hlsl.cmake)

add_subdirectory(vendor/safetyhook)
add_subdirectory(tools/hlslc)
add_subdirectory(vendor/lua-5.1.5)
add_subdirectory(tools/luac)
add_subdirectory(src/launcher)
add_subdirectory(src/game)
add_subdirectory(src/carrier)
add_subdirectory(tools/test)

# The mod's own wad (docs/mod_assets.md): assets/models/*.blend --(A: Blender's glTF exporter)-->
# build/assets/<name>.glb --(B: tools/mc2vr_assets, with the asset files assets/package.toml and
# assets/{models,rigs,templates,scripts}/<name>.toml)--> build/assets/<model>.model + build/data/mc2vr.wad.
# Outputs under <repo>/build/ (shared by both configures; launch.sh deploys the wad to
# <GAME_DIR>/mc2vr/data/). No game data needed, except for the overridden stock models (kind
# "model": head flags, rig records) and the patched world (kind "template"): opt in with
# -DMC2VR_GAME_DATA=<GAME_DIR>/data (launch.sh passes it); without it they are left out of the wad.
# rigs/ holds fragments (kind "model_fragment") the models include: globbed too (the wad depends on them).
find_package(Python3 REQUIRED COMPONENTS Interpreter)
find_program(BLENDER_EXECUTABLE blender)
if(NOT BLENDER_EXECUTABLE)
    message(FATAL_ERROR
        "Blender not found: it is a build dependency (it exports assets/models/*.blend for mc2vr.wad, "
        "docs/mod_assets.md). Install it (e.g. `pacman -S blender`) or pass -DBLENDER_EXECUTABLE=<path>.")
endif()
set(MC2VR_ASSETS_DIR ${CMAKE_SOURCE_DIR}/assets)
set(MC2VR_ASSETS_OUT ${CMAKE_SOURCE_DIR}/build/assets)
set(MC2VR_ASSETS_TOOL ${CMAKE_SOURCE_DIR}/tools/mc2vr_assets)
set(MC2VR_WAD ${CMAKE_SOURCE_DIR}/build/data/mc2vr.wad)
# The asset files, one per asset: the glob re-configures when one is added or removed; they name the
# sources, so each is re-read at configure time when it changes.
file(GLOB MC2VR_ASSET_FILES CONFIGURE_DEPENDS
    ${MC2VR_ASSETS_DIR}/*.toml ${MC2VR_ASSETS_DIR}/models/*.toml ${MC2VR_ASSETS_DIR}/rigs/*.toml
    ${MC2VR_ASSETS_DIR}/templates/*.toml ${MC2VR_ASSETS_DIR}/scripts/*.toml)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${MC2VR_ASSET_FILES})
# The list itself, rewritten only when it changes: the wad DEPENDS on it, so a removed asset repacks.
file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/mc2vr_asset_files.txt CONTENT "${MC2VR_ASSET_FILES}")
execute_process(
    COMMAND ${Python3_EXECUTABLE} -I ${MC2VR_ASSETS_TOOL} sources
    OUTPUT_VARIABLE MC2VR_ASSET_SOURCES ERROR_VARIABLE _err RESULT_VARIABLE _rc
    OUTPUT_STRIP_TRAILING_WHITESPACE)
if(NOT _rc EQUAL 0)
    message(FATAL_ERROR "tools/mc2vr_assets sources failed: ${_err}")
endif()
string(REPLACE "\n" ";" MC2VR_ASSET_SOURCES "${MC2VR_ASSET_SOURCES}")
set(MC2VR_GLBS)
foreach(_src IN LISTS MC2VR_ASSET_SOURCES)
    get_filename_component(_stem ${_src} NAME_WE)
    set(_glb ${MC2VR_ASSETS_OUT}/${_stem}.glb)
    add_custom_command(
        OUTPUT ${_glb}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${MC2VR_ASSETS_OUT}
        COMMAND ${BLENDER_EXECUTABLE} -b --factory-startup -noaudio --python-exit-code 1 ${_src}
                --python ${CMAKE_SOURCE_DIR}/tools/blender_export_gltf.py -- ${_glb}
        DEPENDS ${_src} ${CMAKE_SOURCE_DIR}/tools/blender_export_gltf.py
        COMMENT "Exporting ${_stem}.blend to glTF"
        VERBATIM)
    list(APPEND MC2VR_GLBS ${_glb})
endforeach()
# Scripts (docs/mod_scripts.md): assets/scripts/<Module>.lua --(tools/luac under Wine)-->
# build/assets/<module>.luac, the chunk named <module> as the game's are.
execute_process(
    COMMAND ${Python3_EXECUTABLE} -I ${MC2VR_ASSETS_TOOL} script-sources
    OUTPUT_VARIABLE MC2VR_SCRIPT_SOURCES ERROR_VARIABLE _err RESULT_VARIABLE _rc
    OUTPUT_STRIP_TRAILING_WHITESPACE)
if(NOT _rc EQUAL 0)
    message(FATAL_ERROR "tools/mc2vr_assets script-sources failed: ${_err}")
endif()
string(REPLACE "\n" ";" MC2VR_SCRIPT_SOURCES "${MC2VR_SCRIPT_SOURCES}")
if(MC2VR_SCRIPT_SOURCES AND NOT MC2VR_WINE)
    message(FATAL_ERROR "wine not found: it runs the script compiler tools/luac (docs/build.md)")
endif()
set(MC2VR_LUACS)
foreach(_line IN LISTS MC2VR_SCRIPT_SOURCES)
    string(REGEX MATCH "^([^|]+)\\|(.+)$" _m "${_line}")
    set(_module ${CMAKE_MATCH_1})
    set(_src ${CMAKE_MATCH_2})
    set(_luac ${MC2VR_ASSETS_OUT}/${_module}.luac)
    add_custom_command(
        OUTPUT ${_luac}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${MC2VR_ASSETS_OUT}
        COMMAND ${CMAKE_COMMAND} -E env "WINEPREFIX=${MC2VR_HLSL_PREFIX}" WINEDEBUG=-all
                "${MC2VR_WINE}" "$<TARGET_FILE:mc2vr_luac>" "Z:${_src}" "Z:${_luac}" ${_module}
        DEPENDS mc2vr_luac ${_src}
        COMMENT "Lua ${_module}"
        VERBATIM)
    list(APPEND MC2VR_LUACS ${_luac})
endforeach()
file(GLOB MC2VR_ASSETS_TOOL_SOURCES CONFIGURE_DEPENDS ${MC2VR_ASSETS_TOOL}/*.py)
set(MC2VR_GAME_DATA "" CACHE PATH
    "<GAME_DIR>/data: the stock wads mc2vr.wad's model and template overrides read (empty: left out)")
set(MC2VR_GAME_DATA_ARGS)
set(MC2VR_GAME_DATA_WADS)
if(MC2VR_GAME_DATA)
    if(NOT EXISTS ${MC2VR_GAME_DATA}/vz.wad)
        message(FATAL_ERROR "MC2VR_GAME_DATA=${MC2VR_GAME_DATA}: no vz.wad there (<GAME_DIR>/data)")
    endif()
    set(MC2VR_GAME_DATA_ARGS --game-data ${MC2VR_GAME_DATA})
    file(GLOB MC2VR_GAME_DATA_WADS ${MC2VR_GAME_DATA}/*.wad)
else()
    message(STATUS "mc2vr.wad: patched stock models and world left out (no game data; -DMC2VR_GAME_DATA=<GAME_DIR>/data)")
endif()
add_custom_command(
    OUTPUT ${MC2VR_WAD}
    COMMAND ${Python3_EXECUTABLE} -I ${MC2VR_ASSETS_TOOL} build -o ${MC2VR_WAD}
            --glb-dir ${MC2VR_ASSETS_OUT} --model-dir ${MC2VR_ASSETS_OUT} --script-dir ${MC2VR_ASSETS_OUT}
            ${MC2VR_GAME_DATA_ARGS}
    DEPENDS ${MC2VR_ASSET_FILES} ${CMAKE_CURRENT_BINARY_DIR}/mc2vr_asset_files.txt ${MC2VR_GLBS} ${MC2VR_LUACS} ${MC2VR_ASSETS_TOOL_SOURCES}
            ${CMAKE_SOURCE_DIR}/tools/lua_dis.py
            ${CMAKE_SOURCE_DIR}/tools/tdb_dump.py
            ${MC2VR_GAME_DATA_WADS}
    COMMENT "Building mc2vr.wad"
    VERBATIM)
add_custom_target(mc2vr_wad ALL DEPENDS ${MC2VR_WAD})
