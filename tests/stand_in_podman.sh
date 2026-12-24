#!/bin/sh
# A Mac's podman, for tests/cli_test.cpp: its machine is stopped until `machine start`, and nothing that needs the machine
# answers before that. It runs no container: `run` writes a module build's two files into the work folder it is given,
# and the container is then listed as ended. Its state is in files beside it; `asked` has what it was asked.
d=${0%/*}
echo "$*" >>"$d/asked"
case "$1 ${2:-}" in
  "machine list")
    running=false
    [ -e "$d/up" ] && running=true
    echo "[{\"Name\": \"podman-machine-default\", \"Default\": true, \"Running\": $running, \"LastUp\": \"\"}]"
    exit ;;
  "machine start") : >"$d/up" && exit ;;
  "machine stop") rm -f "$d/up" && exit ;;
  "machine ssh") echo 01234567-89ab-cdef-0123-456789abcdef && exit ;;
esac
[ -e "$d/up" ] || { echo 'Error: unable to connect to Podman socket' >&2; exit 125; }
case $1 in
  info) echo '{"host": {"arch": "arm64", "security": {"rootless": true}}, "version": {"Version": "6.2.1"}}' ;;
  image) [ -e "$d/pulled" ] && echo arm64 ;;
  pull) : >"$d/pulled" ;;
  system) echo '[]' ;;
  run)
    before='' name='' out=''
    for a; do
      [ "$before" = --name ] && name=$a
      case $a in
        *:/work/out:*) out=${a%%:/work/out:*} ;;
        type=bind,src=*,dst=/work/out) out=${a#type=bind,src=} out=${out%,dst=/work/out} ;;
      esac
      before=$a
    done
    [ -n "$out" ] || { echo 'Error: no work folder' >&2; exit 125; }
    echo '{"abi": 1, "build_image": "stand-in", "sources": "s"}' >"$out/station.wasm.json"
    echo module >"$out/station.wasm"
    echo "$name" >"$d/name"
    echo "$name" ;;
  ps)
    if [ -e "$d/name" ]; then echo "[{\"Names\": [\"$(cat "$d/name")\"], \"State\": \"exited\", \"ExitCode\": 0, \"Labels\": {}}]"
    else echo '[]'; fi ;;
  rm) rm -f "$d/name" ;;
esac
