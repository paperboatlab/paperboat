#!/usr/bin/env bash
# usage: scripts/wasmtime.sh [<dir>] : download Wasmtime's C API (the version the station modules run in, pb#300) into
# <dir> (default ~/.cache/paperboat-wasmtime), check its sha256 against the pin, unpack it, and print its folder, for
# `scripts/build.sh -DPAPERBOAT_WASMTIME="$(scripts/wasmtime.sh)"` (paperboat::module_host: the precompile cache and
# the station host's engine, pb#301). Every platform paperboat's packages and W5's runners use: Linux and macOS,
# x86_64 and arm64, and Windows (MSVC) x86_64 and arm64. The prebuilt release, never built here (no Rust toolchain);
# the pins are the release's own asset digests, and Linux's are the same as simplicial's scripts/wasm_toolchain.sh.
# The archive is kept in $PAPERBOAT_DOWNLOADS when that is set (CI's cache), else in <dir>.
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
store=${PAPERBOAT_DOWNLOADS:-$dir}
archive=$store/$name.$ext
mkdir -p "$dir" "$store"
[ ! -f "$archive" ] || [ "$(sha256 "$archive")" = "$sha" ] || rm -f "$archive"  # a bad copy is downloaded again
if [ -f "$archive" ]; then
  echo "wasmtime.sh: $name.$ext is in $store: nothing downloaded" >&2
else
  echo "wasmtime.sh: downloading $name.$ext" >&2
  url=https://github.com/bytecodealliance/wasmtime/releases/download/v$version/$name.$ext
  # tried again after 1, 2, 4 ... 64 seconds, whatever failed: a 504, a name that doesn't resolve
  curl -sSfL --retry 7 --retry-all-errors -o "$archive.part" "$url" ||
    { echo "wasmtime.sh: could not download $url, and $store holds no copy of it" >&2; exit 1; }
  mv "$archive.part" "$archive"
fi
if [ "$(sha256 "$archive")" != "$sha" ]; then
  rm -f "$archive"
  echo "wasmtime.sh: $name.$ext: sha256 differs from the pinned one" >&2
  exit 1
fi
if [ ! -d "$dir/$name" ]; then
  if [ "$ext" = zip ]; then unzip -q "$archive" -d "$dir"; else tar -xf "$archive" -C "$dir"; fi
fi
echo "$dir/$name"
