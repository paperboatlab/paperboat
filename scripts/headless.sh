#!/usr/bin/env bash
# usage: scripts/headless.sh <command>... : <command> on a display of its own: an Xvfb (xvfb-run -a), started under
# scripts/sandbox.sh so it is the sandbox's. macOS has no X display to give it: there it runs as it is, on your screen,
# and PAPERBOAT_E2E_BACKGROUND=1 (scripts/macos-test.sh) keeps its windows from taking the focus or the mouse.
set -euo pipefail
[ $# -ge 1 ] || { sed -n 2p "$0" >&2; exit 2; }
[ "$(uname)" = Darwin ] && exec "$@"
exec xvfb-run -a "$@"
