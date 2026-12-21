#!/usr/bin/env bash
# usage: scripts/station_host_sdk.sh <dir> [--sdk-only] : what paperboat-station (pb#301) builds against, in <dir>
#   <dir>/simplicial  Simplicial at SIMPLICIAL_COMMIT (a commit names its content: the pin)
#   <dir>/sdk         its native SDK, static (PAPERBOAT_SHARED_LIBS=OFF), installed: the host links its protocol
#                     (core::Session, serve, main) and never computes with it
#   <dir>/modules     with the tests (not --sdk-only): Simplicial's test station (engine/tests/module-station) and
#                     tests/station-host/hungry, nan and files built as station.wasm, with Simplicial's pinned wasi-sdk
# and prints the CMake arguments for scripts/build.sh. Built once per commit (a stamp in <dir>). Niced, JOBS (2).
set -euo pipefail
SIMPLICIAL_COMMIT=e7960951e041b6ce2185eef5ed1a61f0be888ae7  # v0.11.0, authenticated station transport for shared hubs
here=$(cd "$(dirname "$0")/.." && pwd)
dir=${1:?usage: scripts/station_host_sdk.sh <dir> [--sdk-only]}
sdk_only=${2:-}
mkdir -p "$dir"
dir=$(cd "$dir" && pwd)
src=$dir/simplicial
export CMAKE_GENERATOR=${CMAKE_GENERATOR:-Ninja} CMAKE_BUILD_PARALLEL_LEVEL=${JOBS:-2}

if [ "$(git -C "$src" rev-parse HEAD 2>/dev/null || true)" != "$SIMPLICIAL_COMMIT" ]; then
  rm -rf "$src"
  git init -q "$src"
  git -C "$src" fetch -q --depth 1 https://github.com/paperboatlab/simplicial "$SIMPLICIAL_COMMIT"
  git -C "$src" checkout -q FETCH_HEAD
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
toml_version=$(sed -n 's#.*tomlplusplus/archive/refs/tags/v\([0-9][0-9.]*\)\.tar\.gz.*#\1#p' "$src/engine/CMakeLists.txt" | head -n 1)
if [ -z "$toml_version" ]; then
  echo "Could not read the Simplicial SDK's Toml++ version" >&2
  exit 1
fi
args=(-DPAPERBOAT_SIMPLICIAL_SDK="$dir/sdk" -DPAPERBOAT_TOML_VERSION="$toml_version" -DPAPERBOAT_SIMPLICIAL_TOML_VERSION="$toml_version")

if [ "$sdk_only" != --sdk-only ]; then
  stamp="$SIMPLICIAL_COMMIT $(cat "$here"/tests/station-host/*/main.cpp "$here"/tests/station-host/*/domain/* | sha256sum | cut -d' ' -f1)"
  if [ "$(cat "$dir/modules.stamp" 2>/dev/null || true)" != "$stamp" ]; then
    eval "$("$src/scripts/wasm_toolchain.sh" "$dir/wasm-tools")"
    export WASI_SDK_PREFIX
    rm -rf "$dir/modules"
    "$src/scripts/build_station_module.sh" "$src/engine/tests/module-station" "$dir/modules/module-station" >&2
    "$src/scripts/build_station_module.sh" "$here/tests/station-host/hungry" "$dir/modules/hungry" >&2
    "$src/scripts/build_station_module.sh" "$here/tests/station-host/nan" "$dir/modules/nan" >&2
    "$src/scripts/build_station_module.sh" "$here/tests/station-host/files" "$dir/modules/files" >&2
    echo "$stamp" > "$dir/modules.stamp"
  fi
  args+=(-DPAPERBOAT_TEST_STATION_MODULE="$dir/modules/module-station/station.wasm"
         -DPAPERBOAT_TEST_STATION_DESCRIPTOR="$src/engine/tests/module-station/descriptor.toml"
         -DPAPERBOAT_TEST_HUNGRY_MODULE="$dir/modules/hungry/station.wasm"
         -DPAPERBOAT_TEST_NAN_MODULE="$dir/modules/nan/station.wasm"
         -DPAPERBOAT_TEST_FILES_MODULE="$dir/modules/files/station.wasm")
fi
printf '%s\n' "${args[@]}"
