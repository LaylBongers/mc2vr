#!/usr/bin/env bash

# Build and start the GTK4 asset editor (docs/editor.md) on the repo's assets/,
# with the game data from launch.conf (GAME_DIR/data). Extra arguments go to the
# editor, e.g. ./launch_editor.sh --open rigs/player_gear.toml --host models/pmc_hum_jen.toml

set -e
MC2VR_ROOT="$(cd "$(dirname "$0")" && pwd)"
BUILD_DIR="$MC2VR_ROOT/build/editor"
EDITOR_BIN="$BUILD_DIR/bin/mc2vr_editor"

GAME_ARGS=()
if [ -f "$MC2VR_ROOT/launch.conf" ]; then
    source "$MC2VR_ROOT/launch.conf"
    GAME_ARGS=(--game-data "$GAME_DIR/data")
else
    echo "launch.conf not found: starting without game data (no stock-based views)" >&2
fi

# GTK4 and libepoxy are system dependencies, never vendored (docs/editor.md).
if ! pkg-config --exists 'gtk4 >= 4.10' epoxy; then
    echo "error: the editor needs GTK4 (>= 4.10) and libepoxy, found via pkg-config (gtk4, epoxy);" \
         "install them with your distribution's packages" >&2
    exit 1
fi

if [ ! -f "$BUILD_DIR/CMakeCache.txt" ]; then
    cmake -S "$MC2VR_ROOT/src/assets" -B "$BUILD_DIR" >&2
fi
cmake --build "$BUILD_DIR" --target mc2vr_editor --parallel "$(nproc)" >&2

exec "$EDITOR_BIN" --assets "$MC2VR_ROOT/assets" "${GAME_ARGS[@]}" "$@"
