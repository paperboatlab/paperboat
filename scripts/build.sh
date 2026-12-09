#!/usr/bin/env bash
# usage: scripts/build.sh [<cmake configure args>...] : configure and build paperboat, its tests too (BUILD_DIR=build, BUILD_TYPE=Debug, JOBS=2;
#   TARGET: that target only, and what it needs)
# Through ccache when it is installed (CI keeps its cache between runs). Niced, two jobs by default; CI sets JOBS=4.
set -euo pipefail
cd "$(dirname "$0")/.."
dir=${BUILD_DIR:-build}
export CMAKE_GENERATOR=${CMAKE_GENERATOR:-Ninja} CMAKE_BUILD_PARALLEL_LEVEL=${JOBS:-2}
if command -v ccache >/dev/null; then
  export CMAKE_CXX_COMPILER_LAUNCHER=${CMAKE_CXX_COMPILER_LAUNCHER:-ccache} CMAKE_C_COMPILER_LAUNCHER=${CMAKE_C_COMPILER_LAUNCHER:-ccache}
  ccache -z >/dev/null
fi
nice -n 15 cmake -S . -B "$dir" -DCMAKE_BUILD_TYPE="${BUILD_TYPE:-Debug}" "$@"
nice -n 15 cmake --build "$dir" ${TARGET:+--target "$TARGET"}
if command -v ccache >/dev/null; then ccache -s; fi
