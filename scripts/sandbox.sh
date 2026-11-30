#!/usr/bin/env bash
# usage: scripts/sandbox.sh <dir> <command>... | scripts/sandbox.sh --check : run a command against a private podman and paperboatd under <dir>
# <dir> gets its own podman store (graphroot, runroot, tmp_dir), PAPERBOAT_RUNTIME_DIR and TMPDIR, so nothing touches
# your own containers, images or daemon. --check (what the podman scripts call first) fails unless that is the case.
set -euo pipefail
default_graph=${XDG_DATA_HOME:-$HOME/.local/share}/containers/storage
default_pb=${XDG_RUNTIME_DIR:-/nonexistent}/paperboat

if [ "${1:-}" = --check ]; then
  fail() { echo "sandbox.sh: $1: run it under scripts/sandbox.sh <dir> ..." >&2; exit 1; }
  [ -n "${PAPERBOAT_RUNTIME_DIR:-}" ] || fail "PAPERBOAT_RUNTIME_DIR is not set (paperboatd's sockets would be yours)"
  [ "$(realpath -m "$PAPERBOAT_RUNTIME_DIR")" != "$(realpath -m "$default_pb")" ] || fail "PAPERBOAT_RUNTIME_DIR is your own"
  [ -n "${CONTAINERS_STORAGE_CONF:-}" ] && [ -f "$CONTAINERS_STORAGE_CONF" ] || fail "CONTAINERS_STORAGE_CONF is not a private storage.conf"
  [ -z "${CONTAINER_HOST:-}" ] || fail "CONTAINER_HOST is set: podman would use that service's store"
  graph=$(podman info --format '{{.Store.GraphRoot}}')
  [ "$(realpath -m "$graph")" != "$(realpath -m "$default_graph")" ] || fail "podman's store is your own ($graph)"
  exit 0
fi

[ $# -ge 2 ] || { sed -n 2p "$0" >&2; exit 2; }
dir=$(realpath -m "$1"); shift
case $dir in /|"$HOME"|"$(realpath -m "$default_graph")"*) echo "sandbox.sh: $dir can't be a sandbox" >&2; exit 2 ;; esac
mkdir -p "$dir"/{storage,run,tmp,paperboat}
chmod 700 "$dir/paperboat"
cat > "$dir/storage.conf" <<CONF
[storage]
driver = "overlay"
rootless_storage_path = "$dir/storage"  # shortcut: rootless only (podman 4 ignores graphroot then); graphroot for root
runroot = "$dir/run"
CONF
cat > "$dir/containers.conf" <<CONF
[engine]
tmp_dir = "$dir/run/libpod"
CONF
export CONTAINERS_STORAGE_CONF=$dir/storage.conf CONTAINERS_CONF_OVERRIDE=$dir/containers.conf
export PAPERBOAT_RUNTIME_DIR=$dir/paperboat TMPDIR=$dir/tmp
unset CONTAINER_HOST
exec "$@"
