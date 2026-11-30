#!/usr/bin/env bash
# usage: scripts/macos-finder-engines.sh [<paperboat>] : macOS, with podman from Homebrew (/opt/homebrew/bin, installed
# when missing): paperboat started with launchd's PATH, as an app opened from the Finder has, still finds podman (pb#118).
# Its own PAPERBOAT_HOME and PAPERBOAT_RUNTIME_DIR, and the daemon it starts stops at the end. Default: /usr/local/bin/paperboat.
set -euo pipefail
[ "$(uname)" = Darwin ] || { echo "macos-finder-engines.sh: macOS only" >&2; exit 2; }
pb=${1:-/usr/local/bin/paperboat}
[ -x /opt/homebrew/bin/podman ] || brew install podman
dir=$(mktemp -d)
run() { env -i HOME="$HOME" PATH=/usr/bin:/bin:/usr/sbin:/sbin PAPERBOAT_HOME="$dir/home" PAPERBOAT_RUNTIME_DIR="$dir/run" "$pb" "$@"; }
trap 'run daemon stop >/dev/null 2>&1 || true; rm -rf "$dir"' EXIT
out=$(run runtime list) || { cat "$dir/run/paperboatd.log" 2>/dev/null; exit 1; }
echo "$out"
# podman needs a machine to answer `podman info`; found, it says that, never "not installed"
echo "$out" | grep -qE '^(✓ |  )podman  ' || { echo "no podman backend in paperboat runtime list" >&2; exit 1; }
if echo "$out" | grep -q 'podman is not installed'; then echo "paperboatd didn't find /opt/homebrew/bin/podman off PATH" >&2; exit 1; fi
