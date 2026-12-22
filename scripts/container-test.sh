#!/usr/bin/env bash
# usage: scripts/container-test.sh [<catch2 args>...] : the container tests against rootless podman, in a sandbox only
# (the one you are in, else this checkout's own: scripts/sandbox.sh --)
# A hang fails fast (pb#79): past CONTAINER_TEST_TIMEOUT (30m; all of them take 17-18, 23 on a slow machine, and CI runs
# them in two halves) they get SIGABRT, on which Catch2 names the test, its
# section and the last line that passed; then the logs of the daemon and runtimes it was waiting on, and that daemon ends.
set -euo pipefail
cd "$(dirname "$0")/.."
[ -n "${PAPERBOAT_SANDBOX:-}" ] || exec scripts/sandbox.sh -- scripts/container-test.sh "$@"
scripts/sandbox.sh --check
dir=${BUILD_DIR:-build}
[ -x "$dir/tests/paperboat_container_tests" ] || { echo "container-test.sh: no $dir/tests/paperboat_container_tests: run scripts/build.sh first" >&2; exit 1; }
# macOS: a sandbox has no podman, so the podman cases say "skipped on macOS" (#418); its timeout is new in macOS 26
[ "$(uname)" != Darwin ] || echo "container-test.sh: on macOS a sandbox has no podman: its cases are skipped (#418)" >&2
run=(nice -n 15 "$dir/tests/paperboat_container_tests" "$@")
[ "$(uname)" = Darwin ] && ! command -v timeout >/dev/null || run=(timeout -s ABRT -k 30s "${CONTAINER_TEST_TIMEOUT:-30m}" "${run[@]}")
code=0
"${run[@]}" || code=$?
if [ $code -eq 124 ]; then
  echo "container-test.sh: still running after ${CONTAINER_TEST_TIMEOUT:-30m}: stopped. Its daemon's and runtimes' logs:" >&2
  for f in "${TMPDIR:-/tmp}"/pb-ct-*/daemon.log "${TMPDIR:-/tmp}"/pb-ct-*/state/leases/*/log.txt; do
    [ -f "$f" ] && { echo "== $f"; tail -n 60 "$f"; } >&2
  done
  pkill -f "paperboatd --socket ${TMPDIR:-/tmp}/pb-ct-" || true  # its daemon, whose cleaner ends its containers
fi
exit $code
