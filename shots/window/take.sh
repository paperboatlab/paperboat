#!/usr/bin/env bash
# window/take.sh <name> <out folder>: a picture of an app's window as the Launcher opens it, for what a browser does
# not have (Connect to a hub…). Writes <name>-light.png and <name>-dark.png. In a shell that sourced a test copy's
# env.sh, with SHOTS_DIR set (take.sh does that).
set -euo pipefail
name=$1 out=$2
here=$(cd "$(dirname "$0")" && pwd)
inhome sh "$here/setup.sh" "$name"
launcher=${PBD_LAUNCHER:-$SHOTS_LAUNCHER_BIN}
port=$((39200 + $(cat "$PBD/slot")))
rm -rf "$PAPERBOAT_HOME/launcher"   # its window state: a first start
paperboat daemon stop >/dev/null 2>&1 || true
inhome paperboat runtime ps >/dev/null 2>&1 || true
# never on your screen: the copy's own runtime folder, no session bus, a virtual display
(cd "$HOME" && XDG_RUNTIME_DIR=$PAPERBOAT_RUNTIME_DIR XDG_SESSION_TYPE=x11 DBUS_SESSION_BUS_ADDRESS=unix:path=/dev/null \
  PAPERBOAT_BIN=$PBD/pb/usr/bin/paperboat exec setsid inhome xvfb-run -a -s "-screen 0 3200x2200x24" nice \
  "$launcher" --no-sandbox --ozone-platform=x11 --force-device-scale-factor=2 --remote-debugging-port=$port) >/dev/null 2>&1 &
pid=$!
stop() { kill -- -$pid 2>/dev/null || true; paperboat session stop --all >/dev/null 2>&1 || true; paperboat daemon stop >/dev/null 2>&1 || true
  # its folders: Shots refuses one of the same name that it did not make
  inhome sh -c 'rm -rf "$HOME/pendulum" "$HOME/Furuta Lab"'; }
trap stop EXIT
for i in $(seq 60); do curl -sf "http://127.0.0.1:$port/json/list" | grep -q '"page"' && break; sleep 1; done
node "$here/take.mjs" "$port" "$name" "$out"
