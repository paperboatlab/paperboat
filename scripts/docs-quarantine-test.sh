#!/usr/bin/env bash
# The quarantine lines of docs/user/install.md (Known limitations) run without an error on macOS, from the folder
# the files were saved in, whether or not they carry the quarantine attribute (a browser sets it; curl, gh and
# `paperboat update` don't), and they clear it. Run on macOS: scripts/docs-quarantine-test.sh
set -euo pipefail
[ "$(uname)" = Darwin ] || { echo "skip: macOS only"; exit 0; }
here=$(cd "$(dirname "$0")" && pwd) guide=$(dirname "$here")/docs/user/install.md
# the xattr lines of the fenced block, the doc's own text
lines=$(awk '/^  ```sh/{f=1;next} /^  ```/{f=0} f&&/xattr/{sub(/^  /,"");print}' "$guide")
files=$(grep -c . <<<"$lines" || true)
[ "$files" = 2 ] || { echo "FAIL: expected 2 xattr lines in $guide, got $files"; exit 1; }
grep -q '^ *cd ' <(awk '/^  ```sh/{f=1;next} /^  ```/{f=0} f' "$guide") || { echo "FAIL: the doc doesn't cd to where the files were saved"; exit 1; }
grep -q '~/Downloads' <<<"$lines" && { echo "FAIL: the doc's lines assume ~/Downloads"; exit 1; }
first=$(sed -n 1p <<<"$lines") second=$(sed -n 2p <<<"$lines")
tmp=$(mktemp -d) && trap 'rm -rf "$tmp"' EXIT
for mode in browser plain; do
  d="$tmp/$mode dl"; mkdir -p "$d" "$tmp/$mode/paperboat-launcher.app/Contents"
  touch "$d/paperboat-0.9.0-Darwin.pkg" "$d/paperboat-launcher-0.9.0-arm64.dmg" "$tmp/$mode/paperboat-launcher.app/Contents/x"
  if [ $mode = browser ]; then
    for f in "$d"/* "$tmp/$mode/paperboat-launcher.app" "$tmp/$mode/paperboat-launcher.app/Contents/x"; do
      xattr -w com.apple.quarantine '0083;5f5e1000;Safari;' "$f"; done
  fi
  # the doc's lines, the app path pointing at the copy under test
  (cd "$d" && eval "$first") || { echo "FAIL ($mode): $first"; exit 1; }
  eval "${second//\/Applications/$tmp/$mode}" || { echo "FAIL ($mode): $second"; exit 1; }
  left=$(xattr -r "$d" "$tmp/$mode/paperboat-launcher.app" 2>&1 | grep -c quarantine || true)
  [ "$left" = 0 ] || { echo "FAIL ($mode): quarantine left"; exit 1; }
  echo "ok $mode"
done
