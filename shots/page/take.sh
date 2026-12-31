#!/usr/bin/env bash
# page/take.sh <name> <out folder>: a picture of a page as a browser shows it to somebody without Paperboat: the page
# of an invitation's link. Writes <name>-light.png and <name>-dark.png. In a shell that sourced a test copy's env.sh,
# with SHOTS_DIR set (take.sh does that).
set -euo pipefail
name=$1 out=$2
here=$(cd "$(dirname "$0")" && pwd)
stop() { inhome sh "$SHOTS_DIR/server-hub/down.sh" > /dev/null 2>&1 || true; }
trap stop EXIT
paperboat daemon stop > /dev/null 2>&1 || true
inhome sh "$SHOTS_DIR/server-hub/up.sh" page
inhome node "$here/take.mjs" "$name" "$here"
for s in light dark; do mv "$here/$name-$s.raw.png" "$out/$name-$s.png"; done
