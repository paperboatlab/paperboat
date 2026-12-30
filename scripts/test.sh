#!/usr/bin/env bash
# usage: scripts/test.sh [<catch2 args>...] : the unit and CLI tests in BUILD_DIR=build (no podman: scripts/container-test.sh),
# in the sandbox you are in or this checkout's own (scripts/sandbox.sh --)
set -euo pipefail
cd "$(dirname "$0")/.."
[ -n "${PAPERBOAT_SANDBOX:-}" ] || exec scripts/sandbox.sh -- scripts/test.sh "$@"  # never your Launcher or data
dir=${BUILD_DIR:-build}
[ -x "$dir/tests/paperboat_tests" ] || { echo "test.sh: no $dir/tests/paperboat_tests: run scripts/build.sh first" >&2; exit 1; }
nice -n 15 "$dir/tests/paperboat_tests" "$@"
nice -n 15 "$dir/tests/paperboat_cli_tests" "$@"
nice -n 15 "$dir/tests/paperboat_files_tests" "$@"
nice -n 15 "$dir/tests/paperboat_local_tests" "$@"
nice -n 15 "$dir/tests/paperboat_shares_tests" "$@"
nice -n 15 "$dir/tests/paperboat_pbr_tests" "$@"
nice -n 15 "$dir/tests/paperboat_pbr_service_tests" "$@"
nice -n 15 "$dir/tests/paperboat_trash_tests" "$@"
# the precompile cache through Wasmtime, when built with it (PAPERBOAT_WASMTIME)
if [ -x "$dir/tests/paperboat_module_host_tests" ]; then nice -n 15 "$dir/tests/paperboat_module_host_tests" "$@"; fi
