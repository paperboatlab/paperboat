#!/usr/bin/env bash
# usage: scripts/sandbox-test.sh : scripts/sandbox.sh finds paperboat's sandbox. It refuses outside one, -- makes one, and
# with no copy of the file it pins, or another one, it runs nothing. Paperboat's CI tests the sandbox itself.
set -euo pipefail
cd "$(dirname "$0")/.."
me=$(getent passwd "$(id -u)" 2>/dev/null | cut -d: -f6) || true  # your home: in a sandbox HOME is the sandbox's
[ -n "$me" ] || me=$(dscl . -read "/Users/$(id -un)" NFSHomeDirectory 2>/dev/null | sed -n 's/^NFSHomeDirectory: //p') || true
me=${me:-$HOME}
t=$(cd "$(mktemp -d)" && pwd -P)
run=  # the sandbox's folder in /run/user; t/pause.pid: podman info's process in it
cleanup() {
  [ ! -f "$t/pause.pid" ] || kill "$(cat "$t/pause.pid")" 2>/dev/null || true
  [ -z "${run##*/}" ] || rm -rf "/run/user/$(id -u)/pb-sandbox/${run##*/}"
  chmod -R u+w "$t" 2>/dev/null; rm -rf "$t"
}
trap cleanup EXIT
fail() { echo "sandbox-test.sh: $1" >&2; exit 1; }
cache=${XDG_CACHE_HOME:-$me/.cache}
sum=$(sed -n 's/^sum=\([0-9a-f]*\).*/\1/p' scripts/sandbox.sh)
bare=(env -i "HOME=$me" "PATH=$PATH")  # no sandbox, as a fresh shell has it

# outside a sandbox --check refuses, in the sandbox's own words (this fetches the pinned file where it isn't yet)
out=$("${bare[@]}" "XDG_CACHE_HOME=$cache" scripts/sandbox.sh --check 2>&1) && fail "--check passed outside a sandbox"
case $out in *"not in a sandbox"*) ;; *) fail "$out" ;; esac

# from here a cache of this test's own, and no network
copy=$t/cache/paperboatlab/sandbox-$sum.sh
mkdir -p "${copy%/*}" && cp "$cache/paperboatlab/sandbox-$sum.sh" "$copy"
bare+=("XDG_CACHE_HOME=$t/cache" https_proxy=http://127.0.0.1:9)
"${bare[@]}" scripts/sandbox.sh -- bash -c 'printf "%s\n" "$PAPERBOAT_SANDBOX" "$XDG_RUNTIME_DIR" "$TMPDIR"
  scripts/sandbox.sh --check || exit 1
  p=$XDG_RUNTIME_DIR/libpod/tmp/pause.pid; [ ! -f "$p" ] || cp "$p" "$0/pause.pid"' "$t" > "$t/out" ||
  fail "-- made no sandbox that --check takes"
sb=$(sed -n 1p "$t/out") run=$(sed -n 2p "$t/out")
case $sb in "$t/cache/pbs/"?*) ;; *) fail "-- made no sandbox of its own ($sb)" ;; esac
[ "$(uname)" != Darwin ] || [ -L "$(sed -n 3p "$t/out")" ] || fail "TMPDIR goes through no link on macOS, as a Mac's does"

nothing() {  # <why>: sandbox.sh ends with an error, and the command is not run
  out=$("${bare[@]}" scripts/sandbox.sh -- echo ran 2>"$t/err") && fail "$1, and sandbox.sh ended well"
  [ -z "$out" ] || fail "$1, and the command ran"
}
echo 'exec "$@"' > "$copy"; nothing "the copy is another file"  # sourced, it would run the command
rm "$copy"; nothing "there is no copy and no network"
# it did try to fetch: the error is the one of the proxy nobody answers at, not of a command line curl can't take
grep -q 127.0.0.1 "$t/err" || fail "the fetch never reached for the network: $(cat "$t/err")"
echo "sandbox-test.sh: ok"
