#!/usr/bin/env bash
# usage: scripts/wasmtime.sh [<dir>] : download Wasmtime's C API (the version the station modules run in, pb#300) into
# <dir> (default ~/.cache/paperboat-wasmtime), check its sha256 against the pin, unpack it, and print its folder, for
# `scripts/build.sh -DPAPERBOAT_WASMTIME="$(scripts/wasmtime.sh)"` (paperboat::module_host: the precompile cache and
# the station host's engine, pb#301). Every platform paperboat's packages and W5's runners use: Linux and macOS,
# x86_64 and arm64, and Windows (MSVC) x86_64 and arm64. The prebuilt release, never built here (no Rust toolchain);
# the pins are the release's own asset digests, and Linux's are the same as simplicial's scripts/wasm_toolchain.sh.
set -euo pipefail
dir=${1:-$HOME/.cache/paperboat-wasmtime}
version=48.0.11
case "$(uname -s)" in
  Linux) os=linux ext=tar.xz ;;
  Darwin) os=macos ext=tar.xz ;;
  MINGW* | MSYS* | CYGWIN*) os=windows ext=zip ;;
  *) echo "wasmtime.sh: no pinned Wasmtime for $(uname -s)" >&2; exit 1 ;;
esac
case "$(uname -m)" in
  x86_64 | amd64) arch=x86_64 ;;
  aarch64 | arm64) arch=aarch64 ;;
  *) echo "wasmtime.sh: no pinned Wasmtime for $(uname -m)" >&2; exit 1 ;;
esac
case "$arch-$os" in
  x86_64-linux) sha=e19c436df3926a5e7010fd2540e21e6d6d6e4542278bb4e8a332c8020844b8b6 ;;
  aarch64-linux) sha=38131da38244a637381e984a5423272f0049a89c0153cfd5e13ceee057d017b4 ;;
  x86_64-macos) sha=a8b4282ed019176508a08354e185035ad7c5730919f254c9aa5fecc2f0577cb4 ;;
  aarch64-macos) sha=b9136e7a23ba1755546630808ebee3a23492f27acfdf9eb0630a582738bcede4 ;;
  x86_64-windows) sha=ac85fed2dc7cfed8daab447afc436968e1ac18028a03ae39fd4d33ebd4c4c06d ;;
  aarch64-windows) sha=69a49641f11a9df159439e337b55ad152160ba7d75212a7bdb99cb16268d4091 ;;
esac
name=wasmtime-v$version-$arch-$os-c-api
sha256() { if command -v sha256sum >/dev/null; then sha256sum "$1"; else shasum -a 256 "$1"; fi | cut -d' ' -f1; }
mkdir -p "$dir"
if [ ! -f "$dir/$name.$ext" ]; then
  curl -sSfL --retry 3 -o "$dir/$name.$ext.part" "https://github.com/bytecodealliance/wasmtime/releases/download/v$version/$name.$ext"
  mv "$dir/$name.$ext.part" "$dir/$name.$ext"
fi
if [ "$(sha256 "$dir/$name.$ext")" != "$sha" ]; then
  rm -f "$dir/$name.$ext"
  echo "wasmtime.sh: $name.$ext: sha256 differs from the pinned one" >&2
  exit 1
fi
if [ ! -d "$dir/$name" ]; then
  if [ "$ext" = zip ]; then unzip -q "$dir/$name.$ext" -d "$dir"; else tar -xf "$dir/$name.$ext" -C "$dir"; fi
fi
echo "$dir/$name"
