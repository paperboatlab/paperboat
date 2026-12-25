#!/bin/sh
# usage: sh /opt/pb/build-module.sh [<station dir> [<out dir>]] : in the build image (paperboat#300), build a
# station's module, station.wasm, from its folder as it is (main.cpp and domain/; default /work/project, read-only)
# against the engine's WebAssembly SDK ($PAPERBOAT_SDK) with the image's wasi-sdk ($WASI_SDK_PREFIX), and copy it
# with station.wasm.json (its ABI, $PAPERBOAT_BUILD_IMAGE and its sources' hash) to <out dir> (default /work/out).
# Toolkits to link in: STATION_TOOLKITS (;-separated: names of the toolkits under $PAPERBOAT_SDK/toolkits, with those
# they need, or static WebAssembly libraries). The web part of each toolkit it links that has one (the image bundles it at
# $PAPERBOAT_SDK/toolkits/<name>/web-dist/, paperboat#452) goes to <out dir>/web-parts/<name>/, for `paperboat module
# build` to put in the paperboat home. Prints the module's sha256.
# STATION_BUILD_DIR: build there and leave it, for the image's checks to look into.
set -eu
station=${1:-/work/project}
out=${2:-/work/out}
: "${PAPERBOAT_SDK:?not in the build image: no PAPERBOAT_SDK}" "${WASI_SDK_PREFIX:?not in the build image: no WASI_SDK_PREFIX}"
[ -f "$station/main.cpp" ] || { echo "build-module: $station has no main.cpp: not a C++ station" >&2; exit 2; }
build=${STATION_BUILD_DIR:-}
if [ -z "$build" ]; then
  build=$(mktemp -d "${TMPDIR:-/tmp}/station-module.XXXXXX")
  trap 'rm -rf "$build"' EXIT
fi
cmake -S "$PAPERBOAT_SDK/lib/cmake/Paperboat/station_module" -B "$build" -G Ninja -DSTATION_DIR="$station" \
  -DCMAKE_TOOLCHAIN_FILE="$WASI_SDK_PREFIX/share/cmake/wasi-sdk-p1.cmake" -DWASI_SDK_PREFIX="$WASI_SDK_PREFIX" \
  -DCMAKE_BUILD_TYPE=Release -DPAPERBOAT_SDK="$PAPERBOAT_SDK" -DSTATION_TOOLKITS="${STATION_TOOLKITS:-}" >&2
cmake --build "$build" --parallel "${CMAKE_BUILD_PARALLEL_LEVEL:-2}" --target station_module station_module_about >&2
cp "$build/station.wasm" "$build/station.wasm.json" "$out/"
for t in $(printf '%s' "${STATION_TOOLKITS:-}" | tr ';' ' '); do
  case $t in */*|.*|'') continue ;; esac  # a name, never a path
  part="$PAPERBOAT_SDK/toolkits/$t/web-dist"
  [ -f "$part/index.js" ] || continue
  mkdir -p "$out/web-parts/$t"
  cp "$part/index.js" "$out/web-parts/$t/"
  [ ! -f "$part/index.css" ] || cp "$part/index.css" "$out/web-parts/$t/"
done
sha256sum "$out/station.wasm" | cut -d' ' -f1
