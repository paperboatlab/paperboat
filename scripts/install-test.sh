#!/usr/bin/env bash
# usage: scripts/install-test.sh [<tag>] : install a release's packages on this fresh system the way
# docs/guides/install/linux.md says, then smoke-test a first run (pb#82). Linux: as root in a fresh container
# (scripts/install-test-container.sh starts one); macOS: with sudo, on a machine with no Paperboat yet.
# <tag> defaults to the newest release with this system's packages. INSTALL_TEST_FROM=<tag>|previous (Linux): that release's packages first, so the
# guide's install is an upgrade from it (dnf and apt must order them before <tag>'s). Each step runs even when one before it failed; the table at the end says
# which passed. Paperboat runs with its own PAPERBOAT_HOME and PAPERBOAT_RUNTIME_DIR, its daemon stopped at the end.
# In a container runtimes run natively (scripts/install-test-container.sh): podman is not covered there.
set -uo pipefail
# it installs packages as root: on Linux only in a throwaway container, never on a machine of yours
if [ "$(uname)" = Linux ] && [ ! -e /run/.containerenv ] && [ ! -e /.dockerenv ]; then
  echo "install-test.sh: not in a container; run scripts/install-test-container.sh <image>" >&2; exit 2
fi
here=$(cd "$(dirname "$0")" && pwd) guide=$(dirname "$here")/docs/guides/install/linux.md
repo=paperboatlab/paperboat  # the releases a user has before: paperboat's, a fork's run too
api() { curl -fsSL ${GH_TOKEN:+-H "Authorization: Bearer $GH_TOKEN"} "https://api.github.com/repos/$repo/$1"; }
# the newest release of any kind that has this system's packages: releases come newest first, a tag may have no release,
# and a release is out with Linux's files before macOS's are added to it
kind='(rpm|deb)'; [ "$(uname)" != Darwin ] || kind=pkg
tag=${1:-$(api 'releases?per_page=30' | grep -oE '"browser_download_url": *"[^"]*/releases/download/v[^"/]*/[^"]*\.'"$kind"'"' |
  head -1 | sed 's|.*/releases/download/||; s|/.*||')}
[ -n "$tag" ] || { echo "install-test.sh: no release with packages found" >&2; exit 2; }
version=${tag#v}
work=$(mktemp -d) && cd "$work"
export PAPERBOAT_HOME=$work/home PAPERBOAT_RUNTIME_DIR=$work/run
mkdir -m 700 "$PAPERBOAT_RUNTIME_DIR"
pb=paperboat; [ "$(uname)" = Darwin ] && pb=/usr/local/bin/paperboat
results=()
step() {  # step <name> <command>...: run it, keep going, remember the result
  echo "::group::$1"; "${@:2}"; local r=$?; echo "::endgroup::"
  results+=("$1|$([ $r = 0 ] && echo ok || echo FAIL)"); [ $r = 0 ] || echo "FAIL: $1" >&2
}
finish() {
  $pb app stop malachite >/dev/null 2>&1; $pb daemon stop >/dev/null 2>&1
  [ -f "$PAPERBOAT_RUNTIME_DIR/paperboatd.log" ] && { echo "::group::paperboatd.log"; tail -50 "$PAPERBOAT_RUNTIME_DIR/paperboatd.log"; echo "::endgroup::"; }
  local os; os=$( (. /etc/os-release 2>/dev/null && echo "$ID $VERSION_ID") || echo "macOS $(sw_vers -productVersion)")
  local table; table=$(printf '| %s · %s | |\n| --- | --- |\n' "$os" "$tag"; printf '| %s |\n' "${results[@]/|/ | }")
  printf '\n%s\n' "$table"; [ -z "${GITHUB_STEP_SUMMARY:-}" ] || printf '%s\n\n' "$table" >>"$GITHUB_STEP_SUMMARY"
  printf '%s\n' "${results[@]}" | grep -q '|FAIL$' && exit 1; exit 0
}
trap finish EXIT

download() {  # a release's assets matching a pattern (of <tag>, else the tested one), into the current folder
  local urls u; urls=$(api "releases/tags/${2:-$tag}" | grep -o '"browser_download_url": *"[^"]*"' | cut -d'"' -f4 | grep -E "$1")
  [ -n "$urls" ] || { echo "$tag has no assets matching $1" >&2; return 1; }
  for u in $urls; do echo "${u##*/}"; curl -fsSLO "$u" || return 1; done
}

# the guide's code block after a line (its section Fedora or Ubuntu and Debian), as it is written: the fence's lines
guide_block() { awk -v h="$1" 'index($0, h) == 1 {f = 1; next} f && !c && /^```/ {c = 1; next}
  c && /^```/ {exit} c {print}' "$guide"; }

install_linux() {
  . /etc/os-release
  local block pat
  case "$ID" in
    fedora) block=$( ([ "$VERSION_ID" -ge 42 ] || guide_block 'On Fedora 40 and 41'); guide_block '## Fedora') pat='\.x86_64\.rpm$' ;;
    *) block=$(guide_block '## Ubuntu and Debian') pat='_amd64\.deb$' ;;
  esac
  download "$pat" || return 1
  echo "$block"; [ -n "$block" ] || { echo "no install lines in $guide" >&2; return 1; }
  # a container's root has no sudo and its package manager would ask: what a user types yes to
  bash -euxc "$(command -v sudo >/dev/null || echo 'sudo() { "$@"; }')
$block"
}

from=${INSTALL_TEST_FROM:-}  # releases come newest first: the one after <tag> is the one before it
[ "$from" != previous ] || from=$(api 'releases?per_page=50' | grep -o '"tag_name": *"v[^"]*"' | cut -d'"' -f4 | grep -A1 -xF "$tag" | sed -n 2p)
install_before() {  # the release a user upgrades from, installed as it was
  [ -n "$from" ] || { echo "no release before $tag" >&2; return 1; }
  mkdir "$work/before" && cd "$work/before" || return 1
  if command -v dnf >/dev/null; then download '\.x86_64\.rpm$' "$from" && dnf install ./*.rpm
  else download '_amd64\.deb$' "$from" && apt-get install ./*.deb; fi
  local r=$?; cd "$work"; return $r
}
packages() {  # every package is the tag's: 0.2.0-0.beta.21 for v0.2.0-beta.21, 0.2.0-1 for v0.2.0 (rpm and deb alike)
  local want got pre=${version#*-}; [ "$pre" = "$version" ] && want=${version}-1 || want=${version%%-*}-0.$pre
  if command -v dnf >/dev/null; then got=$(rpm -q --qf '%{VERSION}-%{RELEASE}\n' paperboat-cli paperboat-devel paperboat-launcher)
  else got=$(dpkg-query -W -f '${Version}\n' paperboat-cli paperboat-devel paperboat-launcher); fi
  echo "$got"; [ "$(echo "$got" | sort -u)" = "$want" ]
}

install_macos() {
  download '(-Darwin\.pkg|-arm64\.dmg)$' || return 1
  sudo installer -pkg paperboat-*-Darwin.pkg -target / || return 1
  hdiutil attach paperboat-launcher-*-arm64.dmg -mountpoint "$work/dmg" -nobrowse || return 1
  sudo rm -rf /Applications/paperboat-launcher.app && sudo cp -R "$work/dmg/paperboat-launcher.app" /Applications/
  local r=$?; hdiutil detach "$work/dmg"; return $r
}

daemon_cycle() {  # it starts when needed (a runtime list), answers, and stops
  $pb runtime list && $pb daemon status | grep -F "${work##*/}/run" && $pb daemon stop &&
    ! $pb daemon status
}

example_open() {  # an example opened without a window: its app's server answers its URL
  local id out url
  id=$($pb example list --app malachite --json | grep -o '"id": *"[^"]*"' | head -1 | cut -d'"' -f4)
  [ -n "$id" ] || { echo "no malachite example" >&2; return 1; }
  out=$($pb example open "$id" --no-open --json) || { echo "$out"; return 1; }
  url=$(echo "$out" | grep -o '"url": *"[^"]*"' | tail -1 | cut -d'"' -f4)
  echo "$id: $url"; curl -fsS -o /dev/null -w '%{http_code}\n' "$url"
}

launcher_starts() {  # macOS: opened as from the Finder (launchd's PATH), it reaches the CLI
  local app=/Applications/paperboat-launcher.app/Contents/MacOS/paperboat-launcher r=1
  "$app" --version | grep -Fx "$version" || { "$app" --version; return 1; }  # About's version: the CLI's
  env -i HOME="$HOME" PAPERBOAT_HOME="$PAPERBOAT_HOME" PAPERBOAT_RUNTIME_DIR="$PAPERBOAT_RUNTIME_DIR" "$app" >"$work/launcher.log" 2>&1 &
  local pid=$!
  for _ in $(seq 60); do pgrep -f '^/usr/local/bin/paperboat' >/dev/null && { r=0; break; }; sleep 1; done
  kill $pid; cat "$work/launcher.log"; return $r
}

if [ -n "${INSTALL_TEST_FROM:-}" ]; then step "install ${from:-the release before} first" install_before; fi
if [ "$(uname)" = Darwin ]; then step install install_macos; else step install install_linux; step "packages are $tag's" packages; fi
step version sh -c "$pb --version | grep -Fx 'paperboat $version'"
step daemon daemon_cycle
step 'channel beta' $pb channel beta
for app in simplicial malachite articula julix; do
  step "app install $app" $pb app install "$app"
done
step 'example open' example_open
if [ "$(uname)" = Darwin ]; then step 'launcher starts' launcher_starts
else step 'launcher --version' sh -c "paperboat-launcher --no-sandbox --version | tee /dev/stderr | grep -Fx '$version'"; fi  # --no-sandbox: root
step 'app uninstall --all' $pb app uninstall --all
