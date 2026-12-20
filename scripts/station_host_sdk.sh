#!/usr/bin/env bash
# usage: scripts/station_host_sdk.sh <dir> [--sdk-only] : what paperboat-station (pb#301) builds against, in <dir>
#   <dir>/simplicial  Simplicial at SIMPLICIAL_COMMIT (a commit names its content: the pin)
#   <dir>/sdk         its native SDK, static (PAPERBOAT_SHARED_LIBS=OFF), installed: the host links its protocol
#                     (core::Session, serve, main) and never computes with it
#   <dir>/modules     with the tests (not --sdk-only): Simplicial's test station (engine/tests/module-station) and
#                     tests/station-host/hungry, nan and files built as station.wasm, with Simplicial's pinned wasi-sdk
# and prints the CMake arguments for scripts/build.sh. Built once per commit (a stamp in <dir>). Niced, JOBS (2).
set -euo pipefail
SIMPLICIAL_COMMIT=dc69d8a1d6dd2545070102cf37086c84b4831ab6  # merged stage 8: saved-flow folder context and ABI 3
# Keep the released ABI 2 fixture separate from the host SDK pin above.
SIMPLICIAL_ABI2_COMMIT=ae058b73e7b4eb7a368fdab40527a9860aeb7f7d  # v0.4.1: core::set_schema_keys, simplicial#442
# This test-only receiver exercises the optional ABI 3 page-data exports from Simplicial PR #649. Keep the
# unmerged revision out of the host SDK pin until that PR lands.
SIMPLICIAL_PAGE_DATA_COMMIT=164f129f2d7ea9387c1ecd0c42db30dcd9aaa4d8
here=$(cd "$(dirname "$0")/.." && pwd)
dir=${1:?usage: scripts/station_host_sdk.sh <dir> [--sdk-only]}
sdk_only=${2:-}
mkdir -p "$dir"
dir=$(cd "$dir" && pwd)
src=$dir/simplicial
abi2_src=$dir/simplicial-abi2-fixture
page_data_src=$dir/simplicial-page-data-fixture
export CMAKE_GENERATOR=${CMAKE_GENERATOR:-Ninja} CMAKE_BUILD_PARALLEL_LEVEL=${JOBS:-2}

if [ "$(git -C "$src" rev-parse HEAD 2>/dev/null || true)" != "$SIMPLICIAL_COMMIT" ]; then
  rm -rf "$src"
  git init -q "$src"
  git -C "$src" fetch -q --depth 1 https://github.com/paperboatlab/simplicial "$SIMPLICIAL_COMMIT"
  git -C "$src" checkout -q FETCH_HEAD
fi

if [ "$(git -C "$abi2_src" rev-parse HEAD 2>/dev/null || true)" != "$SIMPLICIAL_ABI2_COMMIT" ]; then
  rm -rf "$abi2_src"
  git init -q "$abi2_src"
  git -C "$abi2_src" fetch -q --depth 1 https://github.com/paperboatlab/simplicial "$SIMPLICIAL_ABI2_COMMIT"
  git -C "$abi2_src" checkout -q FETCH_HEAD
fi

if [ "$(git -C "$page_data_src" rev-parse HEAD 2>/dev/null || true)" != "$SIMPLICIAL_PAGE_DATA_COMMIT" ]; then
  rm -rf "$page_data_src"
  git init -q "$page_data_src"
  git -C "$page_data_src" fetch -q --depth 1 https://github.com/paperboatlab/simplicial "$SIMPLICIAL_PAGE_DATA_COMMIT"
  git -C "$page_data_src" checkout -q FETCH_HEAD
fi

if [ "$(cat "$dir/sdk.stamp" 2>/dev/null || true)" != "$SIMPLICIAL_COMMIT" ]; then
  rm -rf "$dir/sdk" "$dir/sdk-build"
  nice -n 15 cmake -S "$src/engine" -B "$dir/sdk-build" -DCMAKE_BUILD_TYPE=Release -DPAPERBOAT_BUILD_TESTS=OFF -DPAPERBOAT_BUILD_TOOLS=OFF \
    -DPAPERBOAT_SHARED_LIBS=OFF -DPAPERBOAT_INSTALL=ON -DCMAKE_INSTALL_PREFIX="$dir/sdk" ${CMAKE_OSX_DEPLOYMENT_TARGET:+-DCMAKE_OSX_DEPLOYMENT_TARGET=$CMAKE_OSX_DEPLOYMENT_TARGET} >&2
  nice -n 15 cmake --build "$dir/sdk-build" >&2
  nice -n 15 cmake --install "$dir/sdk-build" >&2
  # IXWebSocket (BSD-3-Clause) is linked in too: its licence beside the others the SDK installs
  doc=$(dirname "$(find "$dir/sdk" -path '*/doc/paperboat/LICENSE' | head -1)")
  mkdir -p "$doc/ixwebsocket" && cp "$dir/sdk-build/_deps/ixwebsocket-src/LICENSE.txt" "$doc/ixwebsocket/"
  echo "$SIMPLICIAL_COMMIT" > "$dir/sdk.stamp"
fi
args=(-DPAPERBOAT_SIMPLICIAL_SDK="$dir/sdk")

if [ "$sdk_only" != --sdk-only ]; then
  stamp="$SIMPLICIAL_COMMIT $SIMPLICIAL_ABI2_COMMIT $SIMPLICIAL_PAGE_DATA_COMMIT $(cat "$here"/tests/station-host/*/main.cpp "$here"/tests/station-host/*/domain/* | sha256sum | cut -d' ' -f1)"
  if [ "$(cat "$dir/modules.stamp" 2>/dev/null || true)" != "$stamp" ]; then
    eval "$("$page_data_src/scripts/wasm_toolchain.sh" "$dir/wasm-tools")"
    export WASI_SDK_PREFIX
    rm -rf "$dir/modules"
    "$abi2_src/scripts/build_station_module.sh" "$abi2_src/engine/tests/module-station" "$dir/modules/module-station-abi2" >&2
    "$page_data_src/scripts/build_station_module.sh" "$page_data_src/engine/tests/module-station" "$dir/modules/module-station" >&2
    "$src/scripts/build_station_module.sh" "$src/engine/tests/module-station" "$dir/modules/module-station-stage8" >&2
    "$page_data_src/scripts/build_station_module.sh" "$here/tests/station-host/hungry" "$dir/modules/hungry" >&2
    "$page_data_src/scripts/build_station_module.sh" "$here/tests/station-host/nan" "$dir/modules/nan" >&2
    "$page_data_src/scripts/build_station_module.sh" "$here/tests/station-host/files" "$dir/modules/files" >&2
    echo "$stamp" > "$dir/modules.stamp"
  fi
  args+=(-DPAPERBOAT_TEST_STATION_MODULE="$dir/modules/module-station-stage8/station.wasm"
         -DPAPERBOAT_TEST_STATION_DESCRIPTOR="$src/engine/tests/module-station/descriptor.toml"
         -DPAPERBOAT_TEST_ABI2_MODULE="$dir/modules/module-station-abi2/station.wasm"
         -DPAPERBOAT_TEST_ABI2_DESCRIPTOR="$abi2_src/engine/tests/module-station/descriptor.toml"
         -DPAPERBOAT_TEST_HUNGRY_MODULE="$dir/modules/hungry/station.wasm"
         -DPAPERBOAT_TEST_NAN_MODULE="$dir/modules/nan/station.wasm"
         -DPAPERBOAT_TEST_FILES_MODULE="$dir/modules/files/station.wasm"
         -DPAPERBOAT_TEST_PAGE_DATA_COMMIT="$SIMPLICIAL_PAGE_DATA_COMMIT"
         -DPAPERBOAT_TEST_PAGE_DATA_MODULE="$dir/modules/module-station/station.wasm"
         -DPAPERBOAT_TEST_PAGE_DATA_DESCRIPTOR="$page_data_src/engine/tests/module-station/descriptor.toml"
         -DPAPERBOAT_TEST_STAGE8_MODULE="$dir/modules/module-station-stage8/station.wasm"
         -DPAPERBOAT_TEST_STAGE8_DESCRIPTOR="$src/engine/tests/module-station/descriptor.toml")
fi
printf '%s\n' "${args[@]}"
