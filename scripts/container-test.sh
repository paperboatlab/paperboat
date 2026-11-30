#!/usr/bin/env bash
# usage: scripts/sandbox.sh <dir> scripts/container-test.sh [<catch2 args>...] : the container tests against rootless podman, in a sandbox only
set -euo pipefail
cd "$(dirname "$0")/.."
scripts/sandbox.sh --check
dir=${BUILD_DIR:-build}
[ -x "$dir/tests/paperboat_container_tests" ] || { echo "container-test.sh: no $dir/tests/paperboat_container_tests: run scripts/build.sh first" >&2; exit 1; }
nice -n 15 "$dir/tests/paperboat_container_tests" "$@"
