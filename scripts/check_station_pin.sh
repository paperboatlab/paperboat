#!/usr/bin/env bash
# usage: scripts/check_station_pin.sh [<Simplicial repository>] : the Simplicial paperboat-station is built from
# (SIMPLICIAL_COMMIT, scripts/station_host_sdk.sh) holds Simplicial's latest release. An older one runs a station that
# the released page can't work with: with Paperboat 0.17 and 0.18, Save results was greyed. A release's run asks
# (.github/workflows/package.yml).
set -euo pipefail
cd "$(dirname "$0")/.."
repo=${1:-https://github.com/paperboatlab/simplicial}
pin=$(sed -n 's/^SIMPLICIAL_COMMIT=\([0-9a-f]*\).*/\1/p' scripts/station_host_sdk.sh)
[ -n "$pin" ] || { echo "check_station_pin.sh: no SIMPLICIAL_COMMIT in scripts/station_host_sdk.sh" >&2; exit 2; }
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
git clone -q --bare --filter=tree:0 "$repo" "$dir"  # the history and the tags, no file
latest=$(git -C "$dir" tag -l 'v*' --sort=-v:refname | awk '/^v[0-9]+\.[0-9]+\.[0-9]+$/ && !n++')
[ -n "$latest" ] || { echo "check_station_pin.sh: no release tag in $repo" >&2; exit 2; }
git -C "$dir" merge-base --is-ancestor "$latest" "$pin" || {
  echo "::error::paperboat-station's Simplicial (${pin:0:12}) is behind Simplicial $latest: move SIMPLICIAL_COMMIT in scripts/station_host_sdk.sh" >&2
  exit 1
}
echo "paperboat-station's Simplicial (${pin:0:12}) holds $latest"
