#!/usr/bin/env bash
# usage: scripts/macos-pkg-upgrade.sh <pkg> : macOS: <pkg>, this build's, installs over the released pkgs users have
# (pb#117): the newest release's, and the newest one whose receipt is a plain 0.2.0 (paperboat-0.2.0-Darwin.pkg, before
# pb#115). After each, paperboat --version and pkgutil's receipt are this build's. Needs sudo and gh.
set -euo pipefail
[ "$(uname)" = Darwin ] || { echo "macos-pkg-upgrade.sh: macOS only" >&2; exit 2; }
[ $# = 1 ] || { sed -n 2p "$0" >&2; exit 2; }
pkg=$1 want=$(basename "$1" -Darwin.pkg) && want=${want#paperboat-}
repo=paperboatlab/paperboat dir=$(mktemp -d)  # the releases a user has before: paperboat's, a fork's run too
trap 'rm -rf "$dir"' EXIT
receipt() { pkgutil --pkg-info org.paperboatlab.paperboat.cli | sed -n 's/^version: //p'; }
q='[.[] | select(any(.assets[]; .name | %s))][0].tag_name'
plain=$(gh api "repos/$repo/releases?per_page=50" -q "$(printf "$q" '. == "paperboat-0.2.0-Darwin.pkg"')")
newest=$(gh api "repos/$repo/releases?per_page=50" -q "$(printf "$q" 'endswith("-Darwin.pkg")')")
for tag in $(printf '%s\n' "$plain" "$newest" | awk 'NF && !seen[$0]++'); do
  gh release download "$tag" -R "$repo" -p '*-Darwin.pkg' -D "$dir/$tag"
  sudo installer -pkg "$dir/$tag"/*-Darwin.pkg -target /
  echo "$tag installed: receipt $(receipt), $(/usr/local/bin/paperboat --version)"
  [ "$tag" != "$plain" ] || [ "$(receipt)" = 0.2.0 ] || { echo "$tag's receipt isn't 0.2.0" >&2; exit 1; }
  sudo installer -pkg "$pkg" -target /
  [ "$(/usr/local/bin/paperboat --version)" = "paperboat $want" ] || { echo "over $tag: $(/usr/local/bin/paperboat --version), not $want" >&2; exit 1; }
  [ "$(receipt)" = "$want" ] || { echo "over $tag: the receipt says $(receipt), not $want" >&2; exit 1; }
  echo "over $tag: paperboat $want, receipt $want"
done
