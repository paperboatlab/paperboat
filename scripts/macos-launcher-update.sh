#!/usr/bin/env bash
# usage: scripts/macos-launcher-update.sh <pkg> <dmg> : macOS, with this build's pkg installed (/usr/local/bin/paperboat):
# `paperboat update --install --yes`, as the Launcher's Updates runs it, replaces the newest release's Launcher app in
# /Applications with <dmg>'s, beside <pkg> (pb#116). The release is a file:// one of the two; the password prompt is
# sudo (osascript's script as the CLI builds it, without `with administrator privileges`). Needs sudo, gh and jq.
set -euo pipefail
[ "$(uname)" = Darwin ] || { echo "macos-launcher-update.sh: macOS only" >&2; exit 2; }
[ $# = 2 ] || { sed -n 2p "$0" >&2; exit 2; }
pkg=$(cd "$(dirname "$1")" && pwd)/$(basename "$1") dmg=$(cd "$(dirname "$2")" && pwd)/$(basename "$2")
app=/Applications/paperboat-launcher.app dir=$(mktemp -d)
trap 'hdiutil detach -quiet "$dir/mnt" 2>/dev/null || :; rm -rf "$dir"' EXIT

# the Launcher a user has: the newest release's, marked so that a copy of the new one is told from it
repo=${GITHUB_REPOSITORY:-paperboatlab/paperboat}
tag=$(gh release list -R "$repo" -L 1 --json tagName -q '.[0].tagName')
gh release download "$tag" -R "$repo" -p 'paperboat-launcher-*-arm64.dmg' -D "$dir/old"
hdiutil attach "$dir"/old/*.dmg -mountpoint "$dir/mnt" -nobrowse -readonly
sudo rm -rf "$app" && cp -R "$dir/mnt/paperboat-launcher.app" /Applications/ && hdiutil detach -quiet "$dir/mnt"
touch "$app/Contents/old-launcher"
hdiutil attach "$dmg" -mountpoint "$dir/mnt" -nobrowse -readonly
want=$(defaults read "$dir/mnt/paperboat-launcher.app/Contents/Info" CFBundleShortVersionString) && hdiutil detach -quiet "$dir/mnt"
echo "the Launcher $(defaults read "$app/Contents/Info" CFBundleShortVersionString) updates to $want"

asset() { printf '{"name": "%s", "browser_download_url": "file://%s", "digest": "sha256:%s", "size": %s}' \
  "$(basename "$1")" "$1" "$(shasum -a 256 "$1" | cut -d' ' -f1)" "$(stat -f %z "$1")"; }
mkdir -p "$dir/gh/repos/paperboatlab/paperboat"
echo "[{\"tag_name\": \"v99.0.0\", \"html_url\": \"https://example.org/v99\", \"assets\": [$(asset "$pkg"), $(asset "$dmg")]}]" >"$dir/gh/repos/paperboatlab/paperboat/releases"
cat >"$dir/prompt" <<'SH'
#!/bin/bash
[ "$1" = osascript ] || { echo "not osascript: $1" >&2; exit 2; }
shift; a=()
while [ "$1" = -e ]; do a+=(-e "${2/ with administrator privileges/}"); shift 2; done
exec sudo osascript "${a[@]}" "$@"
SH
chmod +x "$dir/prompt"

PAPERBOAT_HOME="$dir/home" PAPERBOAT_RUNTIME_DIR="$dir/run" PAPERBOAT_GITHUB_API="file://$dir/gh" PAPERBOAT_UPDATE_RUNNER="$dir/prompt" \
  /usr/local/bin/paperboat update --install --yes --json | tee "$dir/out.json"
jq -e --arg d "$(basename "$dmg")" '.files | index($d)' "$dir/out.json" >/dev/null || { echo "the update didn't take the Launcher's dmg" >&2; exit 1; }
[ ! -e "$app/Contents/old-launcher" ] || { echo "$app is still the old one" >&2; exit 1; }
[ "$(defaults read "$app/Contents/Info" CFBundleShortVersionString)" = "$want" ]
codesign --verify --deep "$app"
"$app/Contents/MacOS/paperboat-launcher" --version
