#!/usr/bin/env bash
# usage: scripts/macos-launcher-update.sh <pkg> <dmg> : macOS, with this build's pkg installed (/usr/local/bin/paperboat):
# `paperboat update --install --yes`, as the Launcher's Updates runs it, replaces the newest release's Launcher app in
# /Applications with <dmg>'s, beside <pkg> (pb#116). The release is a file:// one of the two; the password prompt is
# sudo (osascript's script as the CLI builds it, without `with administrator privileges`). First a pkg changed while the
# prompt is open is refused, and an app that can't be replaced is kept. Needs sudo, gh and jq.
set -euo pipefail
[ "$(uname)" = Darwin ] || { echo "macos-launcher-update.sh: macOS only" >&2; exit 2; }
[ $# = 2 ] || { sed -n 2p "$0" >&2; exit 2; }
pkg=$(cd "$(dirname "$1")" && pwd)/$(basename "$1") dmg=$(cd "$(dirname "$2")" && pwd)/$(basename "$2")
app=/Applications/paperboat-launcher.app dir=$(mktemp -d)
trap 'hdiutil detach -quiet "$dir/mnt" 2>/dev/null || :; rm -rf "$dir"' EXIT

# the Launcher a user has: the newest dmg released (a release is out before macOS's files are added to it), marked so that
# a copy of the new one is told from it
repo=paperboatlab/paperboat  # the releases a user has before: paperboat's, a fork's run too
tag=$(gh api "repos/$repo/releases?per_page=50" -q '[.[] | select(any(.assets[]; .name | endswith("-arm64.dmg")))][0].tag_name')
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
# TAMPER: while the prompt is open, a process of the user's changes the checked pkg in its cache
cat >"$dir/prompt" <<'SH'
#!/bin/bash
[ "$1" = osascript ] || { echo "not osascript: $1" >&2; exit 2; }
shift; a=()
while [ "$1" = -e ]; do a+=(-e "${2/ with administrator privileges/}"); shift 2; done
[ -z "${TAMPER:-}" ] || echo tampered >>"$2"  # $1 the script, $2 the pkg
exec sudo osascript "${a[@]}" "$@"
SH
chmod +x "$dir/prompt"
update() { PAPERBOAT_HOME="$dir/home" PAPERBOAT_RUNTIME_DIR="$dir/run" PAPERBOAT_GITHUB_API="file://$dir/gh" PAPERBOAT_UPDATE_RUNNER="$dir/prompt" \
  /usr/local/bin/paperboat update --install --yes --json | tee "$dir/out.json"; }
# the marker breaks the old app's seal, so no codesign here: its executable is all there
old() { [ -e "$app/Contents/old-launcher" ] && [ -x "$app/Contents/MacOS/paperboat-launcher" ] || { echo "$1: $app isn't the old one, whole" >&2; exit 1; }; }
when() { pkgutil --pkg-info org.paperboatlab.paperboat.cli | sed -n 's/^install-time: //p'; }

# a file changed after the CLI checked it is never installed: root checks its own copy
t=$(when)
! TAMPER=1 update || { echo "a tampered pkg was installed" >&2; exit 1; }
jq -e '.error | contains("changed after it was checked")' "$dir/out.json" >/dev/null
[ "$(when)" = "$t" ] || { echo "the pkg was installed after all" >&2; exit 1; }
old "tampered"

# the old app can't be moved aside: it stays, and the error says the CLI is installed but the Launcher not
sudo chflags uchg "$app"
! update || { sudo chflags nouchg "$app"; echo "an update that couldn't replace the app said it did" >&2; exit 1; }
sudo chflags nouchg "$app"
jq -e '.installed == "99.0.0" and (.error | contains("Launcher'"'"'s app was not updated"))' "$dir/out.json" >/dev/null
[ ! -e "$app.new" ] && [ ! -e "$app.old" ]
old "partial"

update
jq -e --arg d "$(basename "$dmg")" '.files | index($d)' "$dir/out.json" >/dev/null || { echo "the update didn't take the Launcher's dmg" >&2; exit 1; }
[ ! -e "$app/Contents/old-launcher" ] || { echo "$app is still the old one" >&2; exit 1; }
[ "$(defaults read "$app/Contents/Info" CFBundleShortVersionString)" = "$want" ]
codesign --verify --deep "$app"
"$app/Contents/MacOS/paperboat-launcher" --version
