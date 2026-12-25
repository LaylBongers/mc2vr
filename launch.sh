#!/usr/bin/env bash

# Launch Mercenaries 2 under Steam Proton via the mc2vr launcher.
# Settings live in launch.conf.
#
# The launcher + carrier are built into build/win32/bin/, the 64-bit poser
# server into build/win64/bin/ (see README.md), and deployed to
# <GAME_DIR>/mc2vr/ before starting; the launcher then starts the poser
# server and the game, waits for boot-complete, and injects the carrier.

set -e
source "$(dirname "$0")/launch.conf"

MC2VR_ROOT="$(cd "$(dirname "$0")" && pwd)"
PROTON_PATH="$STEAM_HOME/steamapps/common/$PROTON_NAME"
DEPLOY_DIR="$GAME_DIR/mc2vr"

LAUNCHER_BIN="$MC2VR_ROOT/build/win32/bin/mc2vr_launcher.exe"
CARRIER_BIN="$MC2VR_ROOT/build/win32/bin/mc2vr_carrier.dll"
POSER_BIN="$MC2VR_ROOT/build/win64/bin/mc2vr_poser.exe"
EGO_DIR="$MC2VR_ROOT/data/egoposer"          # licensed inputs (README)
EGO_OUT="$MC2VR_ROOT/build/data/egoposer"    # exported from them (tools/egoposer_export.py)
MC2VR_WAD="$MC2VR_ROOT/build/data/mc2vr.wad"
SYMBOLS="$MC2VR_ROOT/data/symbols/mercenaries2_functions.tsv"

# Proton's environment: the compat data dir (Proton creates pfx/ inside on
# first run, but requires the dir) and the Steam client.
setup_proton() {
    mkdir -p "$COMPAT_DATA_PATH"
    export STEAM_COMPAT_DATA_PATH="$COMPAT_DATA_PATH"
    export STEAM_COMPAT_CLIENT_INSTALL_PATH="$STEAM_HOME"
}

# A CMake build tree: configured with a toolchain and built.
cmake_build() { # <build dir> <toolchain file> [cmake args]
    cmake -B "$1" -S "$MC2VR_ROOT" -DCMAKE_TOOLCHAIN_FILE="$2" "${@:3}" >&2
    cmake --build "$1" --parallel "$(nproc)" >&2
}

# The launcher and carrier (win32), and the poser server (win64, full-body
# pose, docs/poser_server.md: required), built if missing.
build_binaries() {
    if [ ! -f "$LAUNCHER_BIN" ] || [ ! -f "$CARRIER_BIN" ]; then
        echo "mc2vr is not built yet (or out of date). Building now:"
        cmake_build "$MC2VR_ROOT/build/win32" "$MC2VR_ROOT/cmake/i686-w64-mingw32.cmake" \
            -DMC2VR_GAME_DATA="$GAME_DIR/data"
    fi
    if [ ! -f "$POSER_BIN" ]; then
        echo "The poser server is not built yet. Building now:"
        cmake_build "$MC2VR_ROOT/build/win64" "$MC2VR_ROOT/cmake/x86_64-w64-mingw32.cmake"
    fi
}

# The poser server's data, derived from the licensed downloads in data/ (README
# "Full-body pose models") into build/data/egoposer/; copied to the deploy dir only.
prepare_egoposer_data() {
    for f in "$EGO_DIR/egoposer.pth" "$MC2VR_ROOT/data/smplh/male/model.npz"; do
        if [ ! -f "$f" ]; then
            echo "error: $f is missing; see README.md \"Full-body pose models\"" >&2
            exit 1
        fi
    done
    if [ ! -f "$EGO_OUT/egoposer.weights" ] || [ ! -f "$EGO_OUT/rest_joints.bin" ]; then
        echo "Exporting the EgoPoser data (tools/egoposer_export.py):"
        python3 -I "$MC2VR_ROOT/tools/egoposer_export.py" >&2
    fi
}

# The mod's own wad (docs/mod_assets.md): the win32 build makes it (target
# mc2vr_wad, from assets/); built here only if it is missing.
build_mod_wad() {
    if [ ! -f "$MC2VR_WAD" ]; then
        echo "Building mc2vr.wad (CMake target mc2vr_wad):"
        cmake -B "$MC2VR_ROOT/build/win32" -S "$MC2VR_ROOT" \
            -DCMAKE_TOOLCHAIN_FILE="$MC2VR_ROOT/cmake/i686-w64-mingw32.cmake" \
            -DMC2VR_GAME_DATA="$GAME_DIR/data" >&2
        cmake --build "$MC2VR_ROOT/build/win32" --target mc2vr_wad >&2
    fi
}

# Everything into <GAME_DIR>/mc2vr/ (cp -u: only what changed). Our data,
# the mod wad included, goes to its data/, never into the game's data folder.
deploy() {
    mkdir -p "$DEPLOY_DIR/data"
    cp -u "$LAUNCHER_BIN" "$CARRIER_BIN" "$POSER_BIN" "$DEPLOY_DIR/"
    cp -u "$EGO_OUT/egoposer.weights" "$EGO_OUT/rest_joints.bin" "$DEPLOY_DIR/data/"
    cp -u "$MC2VR_WAD" "$DEPLOY_DIR/data/"
    # Function names for debug_trace_samples (tools/ghidra_export_functions.py), if exported.
    if [ -f "$SYMBOLS" ]; then
        cp -u "$SYMBOLS" "$DEPLOY_DIR/data/"
    fi
    # The OpenXR host is gone (OpenXR runs in the game process): drop a stale copy.
    rm -f "$DEPLOY_DIR/mc2vr_host.exe" "$DEPLOY_DIR/mc2vr_host.log"
    # Config: deploy only if absent — edits to the deployed mc2vr.conf persist
    # across launches (see conf/mc2vr.conf). Required: the carrier stops without it.
    if [ ! -f "$DEPLOY_DIR/mc2vr.conf" ]; then
        cp "$MC2VR_ROOT/conf/mc2vr.conf" "$DEPLOY_DIR/mc2vr.conf"
    fi
}

# MC2VR_VK_VALIDATION=1: the Khronos validation layer (with synchronization
# validation) in the game's Vulkan stack, logged to <deploy dir>/mc2vr_vk_validation.log.
# Needs the 32-bit layer (lib32-vulkan-validation-layers): the game's Vulkan
# calls go through Proton's i386 Unix side. Slow; a short run is enough.
enable_vk_validation() {
    export VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation
    export VK_LAYER_VALIDATE_SYNC=true
    export VK_LAYER_REPORT_FLAGS=error,warn,perf
    export VK_LAYER_DEBUG_ACTION=VK_DBG_LAYER_ACTION_LOG_MSG
    export VK_LAYER_LOG_FILENAME="$DEPLOY_DIR/mc2vr_vk_validation.log"
    # No per-message cap: DXVK's own repeated messages (16x16 internal copies,
    # 2026-11-10) would otherwise use up the cap of an ID ours could share.
    export VK_LAYER_ENABLE_MESSAGE_LIMIT=false
    rm -f "$VK_LAYER_LOG_FILENAME"
    echo "Vulkan validation on: $VK_LAYER_LOG_FILENAME"
}

# MC2VR_PROTON_LOG=1: Proton's own log (Wine's crash and loader messages,
# what the carrier's crash report can't see) in <deploy dir>/steam-<id>.log.
# Uses Proton's default WINEDEBUG channels unless WINEDEBUG is set; +seh logs
# every first-chance exception, so the file grows fast with debug_watch on.
enable_proton_log() {
    export PROTON_LOG=1
    export PROTON_LOG_DIR="$DEPLOY_DIR"
    echo "Proton log on: $DEPLOY_DIR/steam-*.log"
}

setup_proton
build_binaries
prepare_egoposer_data
build_mod_wad
deploy
if [ -n "$MC2VR_VK_VALIDATION" ]; then enable_vk_validation; fi
if [ -n "$MC2VR_PROTON_LOG" ]; then enable_proton_log; fi

cd "$GAME_DIR"
exec "$PROTON_PATH/proton" run "$DEPLOY_DIR/mc2vr_launcher.exe" "$@"
