#!/usr/bin/env bash
# usage: scripts/station_host_sdk.sh <dir> [--sdk-only] : what paperboat-station (pb#301) builds against, in <dir>
#   <dir>/simplicial  Simplicial at SIMPLICIAL_COMMIT (a commit names its content: the pin)
#   <dir>/sdk         its native SDK, static (PAPERBOAT_SHARED_LIBS=OFF), installed: the host links its protocol
#                     (core::Session, serve, main) and never computes with it
#   <dir>/toml-<sha>  the toml++ CMakeLists.txt pins, which the SDK and Paperboat's build both compile: the host
#                     links both, and two releases of it can't share a binary
#   <dir>/simplicial-abi2, simplicial-abi3  with the tests: released Simplicials whose modules the host still runs
#   <dir>/modules     with the tests (not --sdk-only): Simplicial's test station (engine/tests/module-station), of the
#                     pin and of the two released ones, and tests/station-host/hungry, nan, files and page-data built
#                     as station.wasm, with Simplicial's pinned wasi-sdk
# and prints the CMake arguments for scripts/build.sh. Built once per commit (a stamp in <dir>). Niced, JOBS (2).
set -euo pipefail
SIMPLICIAL_COMMIT=4cf91852d744907e1351ae749e29aa1222844231  # draft: simplicial#1122's head, to be repinned to the release with it
# the released modules the tests run beside the pin's: station ABI 2, and ABI 3 before pb_page_data
SIMPLICIAL_ABI2_COMMIT=ae058b73e7b4eb7a368fdab40527a9860aeb7f7d  # v0.4.1: core::set_schema_keys, simplicial#442
SIMPLICIAL_ABI3_COMMIT=e7960951e041b6ce2185eef5ed1a61f0be888ae7  # v0.11.0
here=$(cd "$(dirname "$0")/.." && pwd)
dir=${1:?usage: scripts/station_host_sdk.sh <dir> [--sdk-only]}
sdk_only=${2:-}
mkdir -p "$dir"
dir=$(cd "$dir" && pwd)
src=$dir/simplicial
export CMAKE_GENERATOR=${CMAKE_GENERATOR:-Ninja} CMAKE_BUILD_PARALLEL_LEVEL=${JOBS:-2}

toml_url=$(sed -n 's/^set(PAPERBOAT_TOML_URL \(.*\))$/\1/p' "$here/cmake/pins.cmake")
toml_sha=$(sed -n 's/^set(PAPERBOAT_TOML_SHA256 \(.*\))$/\1/p' "$here/cmake/pins.cmake")
[ -n "$toml_url" ] && [ -n "$toml_sha" ] || { echo "no toml++ pin in $here/cmake/pins.cmake" >&2; exit 1; }
toml_src=$dir/toml-${toml_sha:0:12}
if [ ! -d "$toml_src" ]; then
  # the copy in $PAPERBOAT_DOWNLOADS (CI's cache, under cmake/pins.cmake's name) when there is one
  toml_tar=${PAPERBOAT_DOWNLOADS:-$dir}/$toml_sha-${toml_url##*/}
  if [ ! -f "$toml_tar" ]; then
    curl -sSfL --retry 7 --retry-all-errors -o "$toml_tar.part" "$toml_url" ||
      { echo "station_host_sdk.sh: could not download $toml_url" >&2; exit 1; }
    mv "$toml_tar.part" "$toml_tar"
  fi
  if command -v sha256sum >/dev/null; then sum=$(sha256sum "$toml_tar"); else sum=$(shasum -a 256 "$toml_tar"); fi
  [ "${sum%% *}" = "$toml_sha" ] || { rm -f "$toml_tar"; echo "$toml_url: sha256 differs from the pinned one" >&2; exit 1; }
  rm -rf "$toml_src.part" && mkdir -p "$toml_src.part"
  tar -xzf "$toml_tar" -C "$toml_src.part" --strip-components=1
  mv "$toml_src.part" "$toml_src"
  [ -n "${PAPERBOAT_DOWNLOADS:-}" ] || rm -f "$toml_tar"
fi

# Simplicial's CMake downloads its own pins and gives up at the first HTTP error (a 504): a command one of whose
# downloads failed runs again after growing pauses, keeping what it has downloaded
with_retries() {
  local pause log=$dir/retries.log
  for pause in 15 45 90 ''; do
    if "$@" 2>&1 | tee "$log" >&2; then rm -f "$log"; return; fi
    [ -n "$pause" ] && grep -q 'download.*failed' "$log" || return 1
    echo "station_host_sdk.sh: a download failed: trying again in $pause s" >&2
    # pocketfft's header is downloaded in place: what a failure left there would pass for it
    find "$dir" -name pocketfft_hdronly.h -delete
    sleep "$pause"
  done
}

checkout() {  # <folder> <commit>: Simplicial at that commit
  if [ "$(git -C "$1" rev-parse HEAD 2>/dev/null || true)" != "$2" ]; then
    rm -rf "$1"
    git init -q "$1"
    git -C "$1" fetch -q --depth 1 https://github.com/paperboatlab/simplicial "$2"
    git -C "$1" checkout -q FETCH_HEAD
  fi
}
checkout "$src" "$SIMPLICIAL_COMMIT"

# paperboat::runtime, which the host links beside the SDK, leaves nlohmann_json's release out of its namespace: the SDK
# must name it the same way
json_name=-DNLOHMANN_JSON_NAMESPACE_NO_VERSION=1
if [ "$(cat "$dir/sdk.stamp" 2>/dev/null || true)" != "$SIMPLICIAL_COMMIT $toml_sha $json_name" ]; then
  rm -rf "$dir/sdk" "$dir/sdk-build"
  with_retries nice -n 15 cmake -S "$src/engine" -B "$dir/sdk-build" -DCMAKE_BUILD_TYPE=Release -DPAPERBOAT_BUILD_TESTS=OFF -DPAPERBOAT_BUILD_TOOLS=OFF \
    -DPAPERBOAT_SHARED_LIBS=OFF -DPAPERBOAT_INSTALL=ON -DCMAKE_INSTALL_PREFIX="$dir/sdk" ${CMAKE_OSX_DEPLOYMENT_TARGET:+-DCMAKE_OSX_DEPLOYMENT_TARGET=$CMAKE_OSX_DEPLOYMENT_TARGET} \
    -DFETCHCONTENT_SOURCE_DIR_TOMLPLUSPLUS="$toml_src" -DCMAKE_CXX_FLAGS="$json_name"
  nice -n 15 cmake --build "$dir/sdk-build" >&2
  nice -n 15 cmake --install "$dir/sdk-build" >&2
  # IXWebSocket (BSD-3-Clause) is linked in too: its licence beside the others the SDK installs
  doc=$(dirname "$(find "$dir/sdk" -path '*/doc/paperboat/LICENSE' | head -1)")
  # its sources are in ixwebsocket-src-<hash of the SDK's patch> (ixwebsocket-src in an SDK that patched nothing)
  mkdir -p "$doc/ixwebsocket" && cp "$dir"/sdk-build/_deps/ixwebsocket-src*/LICENSE.txt "$doc/ixwebsocket/"
  echo "$toml_sha" > "$dir/sdk/tomlplusplus.sha256"
  echo "$SIMPLICIAL_COMMIT $toml_sha $json_name" > "$dir/sdk.stamp"
fi
args=(-DPAPERBOAT_SIMPLICIAL_SDK="$dir/sdk" -DFETCHCONTENT_SOURCE_DIR_TOMLPLUSPLUS="$toml_src")

abi2=$dir/simplicial-abi2 abi3=$dir/simplicial-abi3
checkout "$abi2" "$SIMPLICIAL_ABI2_COMMIT"
checkout "$abi3" "$SIMPLICIAL_ABI3_COMMIT"

if [ "$sdk_only" != --sdk-only ]; then
  stamp="$SIMPLICIAL_COMMIT $SIMPLICIAL_ABI2_COMMIT $SIMPLICIAL_ABI3_COMMIT $(cat "$here"/tests/station-host/*/main.cpp "$here"/tests/station-host/*/domain/* | sha256sum | cut -d' ' -f1)"
  if [ "$(cat "$dir/modules.stamp" 2>/dev/null || true)" != "$stamp" ]; then
    eval "$("$src/scripts/wasm_toolchain.sh" "$dir/wasm-tools")"
    export WASI_SDK_PREFIX
    rm -rf "$dir/modules"
    with_retries "$src/scripts/build_station_module.sh" "$src/engine/tests/module-station" "$dir/modules/module-station"
    with_retries "$src/scripts/build_station_module.sh" "$here/tests/station-host/hungry" "$dir/modules/hungry"
    with_retries "$src/scripts/build_station_module.sh" "$here/tests/station-host/nan" "$dir/modules/nan"
    with_retries "$src/scripts/build_station_module.sh" "$here/tests/station-host/files" "$dir/modules/files"
    with_retries "$src/scripts/build_station_module.sh" "$here/tests/station-host/page-data" "$dir/modules/page-data"
    with_retries "$abi2/scripts/build_station_module.sh" "$abi2/engine/tests/module-station" "$dir/modules/module-station-abi2"
    with_retries "$abi3/scripts/build_station_module.sh" "$abi3/engine/tests/module-station" "$dir/modules/module-station-abi3"
    echo "$stamp" > "$dir/modules.stamp"
  fi
  args+=(-DPAPERBOAT_TEST_STATION_MODULE="$dir/modules/module-station/station.wasm"
         -DPAPERBOAT_TEST_STATION_DESCRIPTOR="$src/engine/tests/module-station/descriptor.toml"
         -DPAPERBOAT_TEST_HUNGRY_MODULE="$dir/modules/hungry/station.wasm"
         -DPAPERBOAT_TEST_NAN_MODULE="$dir/modules/nan/station.wasm"
         -DPAPERBOAT_TEST_FILES_MODULE="$dir/modules/files/station.wasm"
         -DPAPERBOAT_TEST_PAGE_DATA_MODULE="$dir/modules/page-data/station.wasm"
         -DPAPERBOAT_TEST_ABI2_MODULE="$dir/modules/module-station-abi2/station.wasm"
         -DPAPERBOAT_TEST_ABI2_DESCRIPTOR="$abi2/engine/tests/module-station/descriptor.toml"
         -DPAPERBOAT_TEST_ABI3_MODULE="$dir/modules/module-station-abi3/station.wasm"
         -DPAPERBOAT_TEST_ABI3_DESCRIPTOR="$abi3/engine/tests/module-station/descriptor.toml"
         -DPAPERBOAT_TEST_BOARD="$src/engine/tests/boards/rover")
fi
printf '%s\n' "${args[@]}"
