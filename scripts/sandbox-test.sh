#!/usr/bin/env bash
# usage: scripts/sandbox-test.sh : sandbox.sh's own test. With nothing set it refuses (--check) or makes a sandbox
# of its own (--), and nothing in that one is yours: not your home, runtime dir, daemon socket or podman store.
set -euo pipefail
cd "$(dirname "$0")/.."
uid=$(id -u)
# Each step that can wait for something without an end (podman, xvfb-run's X server, the user database) ends after
# $limit s, saying what was still running. In Python, as a Mac has no timeout(1).
limit=120  # on CI the whole script takes under 10 s
exec 3>&2  # where that is said, whatever a step does with its own stderr
within() {  # <command>...
  local code=0
  python3 -c '
import os, signal, subprocess, sys
p = subprocess.Popen(sys.argv[3:], preexec_fn=os.setpgrp)  # a group of its own: what it started ends with it
try:
    code = p.wait(float(sys.argv[1]))
    sys.exit(code if code >= 0 else 128 - code)
except subprocess.TimeoutExpired:
    ps = subprocess.run(["ps", "-A", "-o", "pgid=,args="], capture_output=True, text=True).stdout
    left = [l.split(None, 1)[1][:200] for l in ps.splitlines() if l.split()[0] == str(p.pid)]
    said = "sandbox-test.sh: line %s: no end after %s s; still running:\n  %s\n" % (sys.argv[2], sys.argv[1], "\n  ".join(left))
    os.write(3, said.encode())
    os.killpg(p.pid, signal.SIGKILL)
    sys.exit(124)
' "$limit" "${BASH_LINENO[0]}" "$@" || code=$?
  # ends the script from inside $( ) or a pipeline too: a step that timed out is never taken for the refusal it expected
  [ $code != 124 ] || { kill $$; exit 1; }
  return $code
}
# your home from the user database, as sandbox.sh takes it: run in a sandbox (npm test), HOME is the sandbox's
me=$(within getent passwd "$uid" 2>/dev/null | cut -d: -f6) || true
# macOS has no getent: its directory service (#417)
[ -n "$me" ] || me=$(within dscl . -read "/Users/$(id -un)" NFSHomeDirectory 2>/dev/null | sed -n 's/^NFSHomeDirectory: //p') || true
me=${me:-$HOME}
t=$(cd "$(mktemp -d)" && pwd -P)  # resolved, as sandbox.sh shows the sandbox: macOS's /var is /private/var (#419)
bare=(env -i "HOME=$me" "PATH=$PATH" "XDG_CACHE_HOME=$t/cache")  # no sandbox, as a fresh shell has it
cleanup() {
  for p in "$t"/run.*; do [ -f "$p" ] && kill "$(cat "$p")" 2>/dev/null || true; done  # podman info's pause process
  rm -rf "/run/user/$uid/pb-sandbox/$(cat "$t/id" 2>/dev/null || echo none)"
  chmod -R u+w "$t" 2>/dev/null; rm -rf "$t"
}
trap cleanup EXIT
fail() { echo "sandbox-test.sh: $1" >&2; exit 1; }

! within "${bare[@]}" scripts/sandbox.sh --check 2>/dev/null || fail "--check passed outside a sandbox"
! within "${bare[@]}" scripts/sandbox.sh "$me/.local/share" true 2>/dev/null || fail "a sandbox in ~/.local/share was let through"
! within "${bare[@]}" scripts/sandbox.sh "$me" true 2>/dev/null || fail "a sandbox at \$HOME was let through"
! within "${bare[@]}" scripts/sandbox.sh "$(dirname "$me")" true 2>/dev/null || fail "a sandbox holding your home was let through"

# -- with nothing set: a sandbox of its own, under XDG_CACHE_HOME, that --check takes
within "${bare[@]}" scripts/sandbox.sh -- bash -c 'env; basename "$XDG_RUNTIME_DIR" > "$0/id"; [ "$(uname)" != Darwin ] && command -v podman >/dev/null &&
  podman info --format "GRAPHROOT={{.Store.GraphRoot}}" && [ -d "$XDG_RUNTIME_DIR/libpod/locks" ] && echo FILELOCKS
  scripts/sandbox.sh --check && echo CHECKED
  p=$XDG_RUNTIME_DIR/libpod/tmp/pause.pid; [ ! -f "$p" ] || cp "$p" "$0/run.pause"' "$t" > "$t/env" ||
  fail "-- with nothing set did not run in a sandbox: $(cat "$t/env")"
grep -qx CHECKED "$t/env" || fail "--check refused the sandbox -- made"
get() { sed -n "s/^$1=//p" "$t/env"; }
sb=$(get PAPERBOAT_SANDBOX)
case $sb in "$t/cache/pbs/"?*) ;; *) fail "the sandbox ($sb) is not in XDG_CACHE_HOME/pbs" ;; esac
for v in PAPERBOAT_HOME PAPERBOAT_RUNTIME_DIR XDG_DATA_HOME XDG_STATE_HOME XDG_CONFIG_HOME TMPDIR CONTAINERS_STORAGE_CONF HOME XDG_DOCUMENTS_DIR; do
  case $(get $v) in "$sb"/*) ;; *) fail "$v ($(get $v)) is not in the sandbox $sb" ;; esac
done
[ "$(uname)" != Darwin ] || [ -L "$(get TMPDIR)" ] || fail "TMPDIR ($(get TMPDIR)) goes through no link on macOS, as a Mac's does"
case $(get XDG_RUNTIME_DIR) in "/run/user/$uid/pb-sandbox/"?* | "$sb"/*) ;; *) fail "XDG_RUNTIME_DIR ($(get XDG_RUNTIME_DIR)) is not the sandbox's" ;; esac
if [ "$(uname)" != Darwin ] && command -v podman >/dev/null; then  # macOS: no podman in a sandbox (#418)
  case $(get GRAPHROOT) in "$sb"/*) ;; *) fail "podman's store ($(get GRAPHROOT)) is not in the sandbox" ;; esac
  grep -qx FILELOCKS "$t/env" || fail "podman's locks are not the sandbox's own (lock_type file): /dev/shm's are shared"
fi

# in the sandbox, one variable back at your own default: refused
with() { within "${bare[@]}" scripts/sandbox.sh -- env "$@" scripts/sandbox.sh --check 2>/dev/null; }
! with XDG_RUNTIME_DIR="/run/user/$uid" || fail "--check took your own XDG_RUNTIME_DIR"
! with PAPERBOAT_HOME="$me/.local/share/paperboat" || fail "--check took your own PAPERBOAT_HOME"
! with PAPERBOAT_RUNTIME_DIR="/run/user/$uid/paperboat" || fail "--check took your own paperboatd socket"
! with HOME="$me" || fail "--check took your own HOME (new hubs in your ~/Documents/paperboat)"
! with XDG_DOCUMENTS_DIR="$me/Documents" || fail "--check took your own Documents"
! within "${bare[@]}" scripts/sandbox.sh "$me/Documents/pbs" true 2>/dev/null || fail "a sandbox in ~/Documents was let through"
! with -u CONTAINERS_STORAGE_CONF || fail "--check took podman's default store"
! with CONTAINER_HOST=unix:///run/user/$uid/podman/podman.sock || fail "--check took a podman service"
# a podman whose store is not the sandbox's: refused, but on macOS, where a sandbox has no podman and a podman machine's
# store is always in its VM (#418)
mkdir "$t/vm" && printf '#!/bin/sh\n[ "$*" = "info --format {{.Store.GraphRoot}}" ] && echo /var/home/core/.local/share/containers/storage\n' > "$t/vm/podman"
chmod +x "$t/vm/podman"
if [ "$(uname)" = Darwin ]; then with PATH="$t/vm:$PATH" || fail "--check refused a sandbox on macOS for a podman machine's store"
else ! with PATH="$t/vm:$PATH" || fail "--check took a podman store outside the sandbox"; fi
# a sandbox that holds your home: every one of your places would be "in" it
! with PAPERBOAT_SANDBOX="$(dirname "$me")" PAPERBOAT_HOME="$me/.local/share/paperboat" || fail "--check took a sandbox holding your home"
! with PAPERBOAT_SANDBOX=/ || fail "--check took / as a sandbox"
! within "${bare[@]}" scripts/sandbox.sh "$t/cache/pbs" true 2>/dev/null || fail "a sandbox that is pbs itself, not a folder in it, was let through"
! within "${bare[@]}" scripts/sandbox.sh "$me/.cache/pbs" true 2>/dev/null || fail "~/.cache/pbs itself was let through as a sandbox"
# relative values: what they name depends on the folder a test runs in
! with PAPERBOAT_HOME=home || fail "--check took a relative PAPERBOAT_HOME"
! with PAPERBOAT_LAUNCHER_SOCKET=run/l.sock || fail "--check took a relative PAPERBOAT_* path"
# another podman or docker service: its store, whatever GraphRoot says
! with CONTAINER_CONNECTION=default || fail "--check took CONTAINER_CONNECTION"
! with DOCKER_HOST=unix:///run/user/$uid/podman/podman.sock || fail "--check took DOCKER_HOST"
# any other PAPERBOAT_* path of yours: refused by --check, and dropped by -- (a running Launcher's socket)
! with PAPERBOAT_LAUNCHER_SOCKET="$me/.local/share/paperboat/launcher/launcher.sock" || fail "--check took your Launcher's socket"
[ -z "$(within "${bare[@]}" PAPERBOAT_LAUNCHER_SOCKET=/run/user/$uid/l.sock PAPERBOAT_DATA_DIR="$me/x" scripts/sandbox.sh -- sh -c 'echo $PAPERBOAT_LAUNCHER_SOCKET$PAPERBOAT_DATA_DIR')" ] ||
  fail "-- kept a PAPERBOAT_* variable of yours"
[ "$(within "${bare[@]}" PAPERBOATD=/usr/bin/paperboatd scripts/sandbox.sh -- printenv PAPERBOATD)" = /usr/bin/paperboatd ] || fail "-- dropped PAPERBOATD"
[ "$(within "${bare[@]}" PAPERBOAT_DOWNLOADS="$t/archives" scripts/sandbox.sh -- printenv PAPERBOAT_DOWNLOADS)" = "$t/archives" ] ||
  fail "-- dropped PAPERBOAT_DOWNLOADS"
# a sandbox inside the sandbox is the same one: `npm test` under scripts/sandbox.sh -- stays in it
[ "$(within "${bare[@]}" scripts/sandbox.sh -- scripts/sandbox.sh -- printenv PAPERBOAT_SANDBOX)" = "$sb" ] || fail "-- in a sandbox made another"
# your desktop: -- drops its display, session bus, compositor sockets and session type (an e2e's Electron opened on your
# screen, then wanted your Wayland in its Xvfb), --check refuses them
desk=(WAYLAND_DISPLAY=wayland-0 WAYLAND_SOCKET=3 DISPLAY=:0 XAUTHORITY=/run/user/$uid/xauth DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/$uid/bus
  SWAYSOCK=/run/user/$uid/sway.sock I3SOCK=/run/user/$uid/i3.sock HYPRLAND_INSTANCE_SIGNATURE=x NIRI_SOCKET=/run/user/$uid/niri.sock GNOME_SETUP_DISPLAY=:1
  XDG_SESSION_TYPE=wayland ELECTRON_OZONE_PLATFORM_HINT=wayland)  # these two make Electron pick Wayland: P1
left=$(within "${bare[@]}" "${desk[@]}" XDG_RUNTIME_DIR=/run/user/$uid scripts/sandbox.sh -- env | grep -E '^(WAYLAND_DISPLAY|WAYLAND_SOCKET|DISPLAY|XAUTHORITY|DBUS_SESSION_BUS_ADDRESS|SWAYSOCK|I3SOCK|HYPRLAND_INSTANCE_SIGNATURE|NIRI_SOCKET|GNOME_SETUP_DISPLAY|XDG_SESSION_TYPE|ELECTRON_OZONE_PLATFORM_HINT)=' || true)
[ -z "$left" ] || fail "-- kept your desktop: $(echo $left)"
for d in "${desk[@]}"; do ! with "$d" || fail "--check took ${d%%=*}"; done
! with DISPLAY=:0 XAUTHORITY="$sb/tmp/xvfb-run.x/Xauthority.y" WAYLAND_DISPLAY=wayland-0 || fail "--check took WAYLAND_DISPLAY beside an Xvfb"
# an Xvfb started in the sandbox (xvfb-run under it: its XAUTHORITY in the sandbox's TMPDIR) is the sandbox's own display
with DISPLAY=:99 XAUTHORITY="$sb/tmp/xvfb-run.x/Xauthority.y" || fail "--check refused an Xvfb started in the sandbox"
[ "$(within "${bare[@]}" scripts/sandbox.sh -- env DISPLAY=:99 XAUTHORITY="$sb/tmp/xvfb-run.x/Xauthority.y" scripts/sandbox.sh -- printenv DISPLAY)" = :99 ] ||
  fail "-- in a sandbox dropped its own Xvfb"
if command -v xvfb-run >/dev/null; then
  within "${bare[@]}" DISPLAY=:0 scripts/sandbox.sh -- xvfb-run -a scripts/sandbox.sh --check || fail "--check refused xvfb-run in the sandbox"
fi
# the finder and its test, as another repository carries them (scripts/finder), here pinning this sandbox.sh: with its
# copy at hand it needs no network
sum=$(sha256sum < scripts/sandbox.sh | cut -d' ' -f1)
mkdir -p "$t/repo/scripts" "$t/pinned/paperboatlab"
sed "s/^sum=/sum=$sum/" scripts/finder/sandbox.sh > "$t/repo/scripts/sandbox.sh"
cp scripts/finder/sandbox-test.sh "$t/repo/scripts/"
chmod +x "$t/repo/scripts/sandbox.sh"
cp scripts/sandbox.sh "$t/pinned/paperboatlab/sandbox-$sum.sh"
within env XDG_CACHE_HOME="$t/pinned" https_proxy=http://127.0.0.1:9 "$t/repo/scripts/sandbox-test.sh" >/dev/null ||
  fail "the finder's test (scripts/finder) failed"
echo "sandbox-test.sh: ok"
