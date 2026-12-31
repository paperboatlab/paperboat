#!/usr/bin/env bash
# usage: scripts/sandbox.sh <dir> scripts/podman-images.sh save|load <archive.tar> : the runtimes' images (runtimes/*/runtime.toml) to or from one archive
# CI keeps the archive in actions/cache, keyed on the runtime.toml files, so the container tests don't pull them each run.
set -euo pipefail
cd "$(dirname "$0")/.."
[ $# -eq 2 ] || { sed -n 2p "$0" >&2; exit 2; }
scripts/sandbox.sh --check
case $1 in
  load) [ -f "$2" ] || { echo "podman-images.sh: no archive $2" >&2; exit 1; }
        nice -n 15 podman load -q -i "$2" ;;
  save) # not a disabled runtime's (enabled = false): it is never started
        refs=()  # a read loop, not mapfile: macOS's bash is 3.2 (#420)
        while IFS= read -r r; do refs+=("$r"); done < <(grep -L '^enabled *= *false' runtimes/*/runtime.toml | xargs -r sed -n 's/^ref *= *"\([^"]*\)".*/\1/p' | sort -u)
        [ ${#refs[@]} -gt 0 ] || { echo "podman-images.sh: no image ref in runtimes/*/runtime.toml" >&2; exit 1; }
        for r in "${refs[@]}"; do podman image exists "$r" || nice -n 15 scripts/image-pull.sh podman "$r"; done
        rm -f "$2" && nice -n 15 podman save -q -m -o "$2" "${refs[@]}" && ls -l "$2" ;;
  *) sed -n 2p "$0" >&2; exit 2 ;;
esac
