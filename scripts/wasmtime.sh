#!/usr/bin/env bash
# usage: scripts/wasmtime.sh [<dir>] : download Wasmtime's C API (the version the station modules run in, pb#300) into
# <dir> (default ~/.cache/paperboat-wasmtime), check its sha256 against the pin, unpack it, and print its folder, for
# `scripts/build.sh -DPAPERBOAT_WASMTIME="$(scripts/wasmtime.sh)"` (paperboat::module_host, the precompile cache).
# Linux x86_64 and arm64; the same pins as simplicial's scripts/wasm_toolchain.sh.
set -euo pipefail
dir=${1:-$HOME/.cache/paperboat-wasmtime}
version=48.0.11
[ "$(uname -s)" = Linux ] || { echo "wasmtime.sh: Linux only for now" >&2; exit 1; }
case "$(uname -m)" in
  x86_64) arch=x86_64 sha=e19c436df3926a5e7010fd2540e21e6d6d6e4542278bb4e8a332c8020844b8b6 ;;
  aarch64 | arm64) arch=aarch64 sha=38131da38244a637381e984a5423272f0049a89c0153cfd5e13ceee057d017b4 ;;
  *) echo "wasmtime.sh: no pinned Wasmtime for $(uname -m)" >&2; exit 1 ;;
esac
name=wasmtime-v$version-$arch-linux-c-api
mkdir -p "$dir"
if [ ! -f "$dir/$name.tar.xz" ]; then
  curl -sSfL --retry 3 -o "$dir/$name.tar.xz.part" "https://github.com/bytecodealliance/wasmtime/releases/download/v$version/$name.tar.xz"
  mv "$dir/$name.tar.xz.part" "$dir/$name.tar.xz"
fi
if ! echo "$sha  $dir/$name.tar.xz" | sha256sum -c --quiet - >&2; then
  rm -f "$dir/$name.tar.xz"
  echo "wasmtime.sh: $name.tar.xz: sha256 differs from the pinned one" >&2
  exit 1
fi
[ -d "$dir/$name" ] || tar -xf "$dir/$name.tar.xz" -C "$dir"
echo "$dir/$name"
