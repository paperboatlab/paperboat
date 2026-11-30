#!/usr/bin/env bash
# usage: scripts/sandbox.sh <dir> <command>... | scripts/sandbox.sh --check : run a command against a private podman and paperboatd under <dir>
# <dir> gets its own podman store, PAPERBOAT_RUNTIME_DIR, PAPERBOAT_HOME, XDG_DATA_HOME, XDG_STATE_HOME, XDG_CONFIG_HOME
# and TMPDIR, and XDG_RUNTIME_DIR is a folder of its own (/run/user/<uid>/pb-sandbox/<id>): nothing touches your own
# containers, images, daemon or Paperboat data. --check (what the podman and paperboatd scripts call first) fails unless all of them are in one.
set -euo pipefail
vars=(PAPERBOAT_RUNTIME_DIR PAPERBOAT_HOME XDG_DATA_HOME XDG_STATE_HOME XDG_CONFIG_HOME TMPDIR)
# your own places, whatever the environment says: a sandbox must be none of them and inside none of them
owned=("$HOME" "$HOME/.local" "$HOME/.config" "/run/user/$(id -u)" /tmp /var/tmp /)

inside() { case $(realpath -m "$1")/ in "$(realpath -m "$2")"/*) return 0 ;; esac; return 1; }
private() {  # a sandbox dir: not one of yours, nor in ~/.local, ~/.config or your runtime dir
  local d; d=$(realpath -m "$1")
  for o in "${owned[@]}"; do [ "$d" != "$(realpath -m "$o")" ] || return 1; done
  for o in "$HOME/.local" "$HOME/.config" "/run/user/$(id -u)"; do ! inside "$d" "$o" || return 1; done
}

if [ "${1:-}" = --check ]; then
  fail() { echo "sandbox.sh: $1: run it under scripts/sandbox.sh <dir> ..." >&2; exit 1; }
  sb=${PAPERBOAT_SANDBOX:-}
  [ -n "$sb" ] && private "$sb" || fail "not in a sandbox (PAPERBOAT_SANDBOX)"
  for v in "${vars[@]}"; do
    [ -n "${!v:-}" ] && inside "${!v}" "$sb" || fail "$v (${!v:-unset}) is not in the sandbox $sb"
  done
  rt=${XDG_RUNTIME_DIR:-unset}
  inside "$rt" "$sb" || inside "$rt" "/run/user/$(id -u)/pb-sandbox" ||
    fail "XDG_RUNTIME_DIR ($rt) is neither in the sandbox nor in /run/user/$(id -u)/pb-sandbox"
  [ -n "${CONTAINERS_STORAGE_CONF:-}" ] && inside "$CONTAINERS_STORAGE_CONF" "$sb" || fail "CONTAINERS_STORAGE_CONF is not the sandbox's"
  [ -z "${CONTAINER_HOST:-}" ] || fail "CONTAINER_HOST is set: podman would use that service's store"
  if command -v podman >/dev/null; then
    graph=$(podman info --format '{{.Store.GraphRoot}}')
    inside "$graph" "$sb" || fail "podman's store ($graph) is not in the sandbox"
  fi
  exit 0
fi

[ $# -ge 2 ] || { sed -n 2p "$0" >&2; exit 2; }
dir=$(realpath -m "$1"); shift
private "$dir" || { echo "sandbox.sh: $dir can't be a sandbox (one of your own places)" >&2; exit 2; }
mkdir -p "$dir"/{storage,tmp,paperboat,home,data,state,config}
chmod 700 "$dir/paperboat"
# podman's runtime files: a folder of the sandbox's own in /run/user/<uid>, the one place SELinux and AppArmor let
# pasta open a network namespace; in <dir> where there is none
run=$dir/run
if [ -d "/run/user/$(id -u)" ]; then run=/run/user/$(id -u)/pb-sandbox/$(printf %s "$dir" | sha256sum | cut -c1-12); fi
mkdir -p "$run" && chmod 700 "$run"
cat > "$dir/storage.conf" <<CONF
[storage]
driver = "overlay"
rootless_storage_path = "$dir/storage"  # shortcut: rootless only (podman 4 ignores graphroot then); graphroot for root
runroot = "$run/containers"
CONF
# cgroupfs and a file for events: the private XDG_RUNTIME_DIR has no session bus for systemd's
cat > "$dir/containers.conf" <<CONF
[engine]
tmp_dir = "$run/libpod"
cgroup_manager = "cgroupfs"
events_logger = "file"
CONF
export PAPERBOAT_SANDBOX=$dir CONTAINERS_STORAGE_CONF=$dir/storage.conf CONTAINERS_CONF_OVERRIDE=$dir/containers.conf
export PAPERBOAT_RUNTIME_DIR=$dir/paperboat PAPERBOAT_HOME=$dir/home TMPDIR=$dir/tmp XDG_RUNTIME_DIR=$run
export XDG_DATA_HOME=$dir/data XDG_STATE_HOME=$dir/state XDG_CONFIG_HOME=$dir/config
unset CONTAINER_HOST DBUS_SESSION_BUS_ADDRESS
exec "$@"
