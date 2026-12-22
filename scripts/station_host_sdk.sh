#!/usr/bin/env bash
# usage: scripts/station_host_sdk.sh <dir> [--sdk-only|--page-data-api] : the host SDK and test fixtures, in <dir>
#   <dir>/simplicial  Simplicial at SIMPLICIAL_COMMIT (a commit names its content: the pin)
#   <dir>/sdk         its native SDK, static (PAPERBOAT_SHARED_LIBS=OFF), installed: the host links its protocol
#                     (core::Session, serve, main) and never computes with it
#   <dir>/toml-<sha>  the toml++ CMakeLists.txt pins, which the SDK and Paperboat's build both compile: the host
#                     links both, and two releases of it can't share a binary
#   <dir>/modules     with the tests (not --sdk-only): Simplicial's test station (engine/tests/module-station) and
#                     tests/station-host/hungry, nan and files built as station.wasm, with Simplicial's pinned wasi-sdk
# and prints the CMake arguments for scripts/build.sh. Built once per commit (a stamp in <dir>). Niced, JOBS (2).
set -euo pipefail
SIMPLICIAL_COMMIT=e7960951e041b6ce2185eef5ed1a61f0be888ae7  # v0.11.0, authenticated station transport for shared hubs
# Keep the released ABI 2 fixture separate from the host SDK pin above.
SIMPLICIAL_ABI2_COMMIT=ae058b73e7b4eb7a368fdab40527a9860aeb7f7d  # v0.4.1: core::set_schema_keys, simplicial#442
# This test-only receiver exercises the optional ABI 3 page-data exports from Simplicial PR #649. Keep the
# unmerged revision out of the host SDK pin until that PR lands.
SIMPLICIAL_PAGE_DATA_COMMIT=0f4c7212ddfe06485f5d274b8505fabb3174ac13
here=$(cd "$(dirname "$0")/.." && pwd)
dir=${1:?usage: scripts/station_host_sdk.sh <dir> [--sdk-only|--page-data-api]}
mode=${2:-}
sdk_only=false
if [ "$mode" = --sdk-only ]; then
  sdk_only=true
  mode=
elif [ "$mode" = --page-data-api ] && [ "${3:-}" = --sdk-only ]; then
  sdk_only=true
fi
mkdir -p "$dir"
dir=$(cd "$dir" && pwd)
src=$dir/simplicial
abi2_src=$dir/simplicial-abi2-fixture
page_data_src=$dir/simplicial-page-data-fixture
export CMAKE_GENERATOR=${CMAKE_GENERATOR:-Ninja} CMAKE_BUILD_PARALLEL_LEVEL=${JOBS:-2}

toml_url=$(sed -n 's/^set(PAPERBOAT_TOML_URL \(.*\))$/\1/p' "$here/CMakeLists.txt")
toml_sha=$(sed -n 's/^set(PAPERBOAT_TOML_SHA256 \(.*\))$/\1/p' "$here/CMakeLists.txt")
[ -n "$toml_url" ] && [ -n "$toml_sha" ] || { echo "no toml++ pin in $here/CMakeLists.txt" >&2; exit 1; }
toml_src=$dir/toml-${toml_sha:0:12}
if [ ! -d "$toml_src" ]; then
  curl -sSfL --retry 3 -o "$toml_src.tar.gz" "$toml_url"
  if command -v sha256sum >/dev/null; then sum=$(sha256sum "$toml_src.tar.gz"); else sum=$(shasum -a 256 "$toml_src.tar.gz"); fi
  [ "${sum%% *}" = "$toml_sha" ] || { rm -f "$toml_src.tar.gz"; echo "$toml_url: sha256 differs from the pinned one" >&2; exit 1; }
  rm -rf "$toml_src.part" && mkdir -p "$toml_src.part"
  tar -xzf "$toml_src.tar.gz" -C "$toml_src.part" --strip-components=1
  mv "$toml_src.part" "$toml_src" && rm -f "$toml_src.tar.gz"
fi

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

sdk_source=$src
sdk_commit=$SIMPLICIAL_COMMIT
sdk_prefix=$dir/sdk
sdk_build=$dir/sdk-build
sdk_stamp=$dir/sdk.stamp
if [ "$mode" = --page-data-api ]; then
  sdk_source=$page_data_src
  sdk_commit=$SIMPLICIAL_PAGE_DATA_COMMIT
  sdk_prefix=$dir/page-data-sdk
  sdk_build=$dir/page-data-sdk-build
  sdk_stamp=$dir/page-data-sdk.stamp
elif [ "$mode" != "" ] && [ "$mode" != --sdk-only ]; then
  echo "unknown mode: $mode" >&2
  exit 2
fi

if [ "$(cat "$sdk_stamp" 2>/dev/null || true)" != "$sdk_commit $toml_sha" ]; then
  rm -rf "$sdk_prefix" "$sdk_build"
  nice -n 15 cmake -S "$sdk_source/engine" -B "$sdk_build" -DCMAKE_BUILD_TYPE=Release -DPAPERBOAT_BUILD_TESTS=OFF -DPAPERBOAT_BUILD_TOOLS=OFF \
    -DPAPERBOAT_SHARED_LIBS=OFF -DPAPERBOAT_INSTALL=ON -DCMAKE_INSTALL_PREFIX="$sdk_prefix" ${CMAKE_OSX_DEPLOYMENT_TARGET:+-DCMAKE_OSX_DEPLOYMENT_TARGET=$CMAKE_OSX_DEPLOYMENT_TARGET} \
    -DFETCHCONTENT_SOURCE_DIR_TOMLPLUSPLUS="$toml_src" >&2
  nice -n 15 cmake --build "$sdk_build" >&2
  nice -n 15 cmake --install "$sdk_build" >&2
  # IXWebSocket (BSD-3-Clause) is linked in too: its licence beside the others the SDK installs
  doc=$(dirname "$(find "$sdk_prefix" -path '*/doc/paperboat/LICENSE' | head -1)")
  mkdir -p "$doc/ixwebsocket" && cp "$sdk_build/_deps/ixwebsocket-src/LICENSE.txt" "$doc/ixwebsocket/"
  echo "$toml_sha" > "$sdk_prefix/tomlplusplus.sha256"
  echo "$sdk_commit $toml_sha" > "$sdk_stamp"
fi
args=(-DPAPERBOAT_SIMPLICIAL_SDK="$sdk_prefix" -DFETCHCONTENT_SOURCE_DIR_TOMLPLUSPLUS="$toml_src")
if [ "$mode" = --page-data-api ]; then
  args+=(-DPAPERBOAT_TEST_PAGE_DATA_API=ON)
fi

if [ "$sdk_only" = false ]; then
  stamp="$SIMPLICIAL_COMMIT $SIMPLICIAL_ABI2_COMMIT $SIMPLICIAL_PAGE_DATA_COMMIT $(cat "$here"/tests/station-host/*/main.cpp "$here"/tests/station-host/*/domain/* | sha256sum | cut -d' ' -f1)"
  if [ "$(cat "$dir/modules.stamp" 2>/dev/null || true)" != "$stamp" ]; then
    eval "$("$page_data_src/scripts/wasm_toolchain.sh" "$dir/wasm-tools")"
    export WASI_SDK_PREFIX
    rm -rf "$dir/modules"
    "$abi2_src/scripts/build_station_module.sh" "$abi2_src/engine/tests/module-station" "$dir/modules/module-station-abi2" >&2
    "$page_data_src/scripts/build_station_module.sh" "$here/tests/station-host/page-data" "$dir/modules/module-station" >&2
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
         -DPAPERBOAT_TEST_PAGE_DATA_DESCRIPTOR="$here/tests/station-host/page-data/descriptor.toml"
         -DPAPERBOAT_TEST_STAGE8_MODULE="$dir/modules/module-station-stage8/station.wasm"
         -DPAPERBOAT_TEST_STAGE8_DESCRIPTOR="$src/engine/tests/module-station/descriptor.toml")
fi
printf '%s\n' "${args[@]}"
