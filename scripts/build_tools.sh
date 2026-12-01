#!/usr/bin/env bash
# Builds the engine's offline tools (bozo-recomp, bozo-externals) into build/tools, without the game.
# Run it under the bench lock: scripts/bench_run.sh --alone 15 "tools" scripts/build_tools.sh
source "$(dirname "$0")/common.sh"
[ -f "$ROOT/BozoEngine/.release" ] || cmake -P "$ROOT/cmake/bozo_engine_fetch.cmake"
cmake -S "$ROOT/BozoEngine" -B "$ROOT/build/tools" -G Ninja -DCMAKE_BUILD_TYPE=Release -DBOZO_BUILD_TOOLS=OFF -DBOZO_APP=OFF
cmake --build "$ROOT/build/tools" -j "$JOBS" --target bozo-recomp bozo-externals
