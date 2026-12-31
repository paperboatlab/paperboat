# server-hub/up.sh <people|guest|page>: a hub on a server that isn't one. The released `paperboat share` serves "Furuta Lab"
# to https://furuta-lab.tail1234.ts.net with stand-ins for Tailscale (apps/share/test/tailnet.ts) and for systemd, from
# a Paperboat home of its own, and front.mjs does what Tailscale does with a request. Run in a test copy (HOME is
# /home/mei). Leaves a paperboat://join link for the Launcher (launcher, beside this file) in $HOME/.server-hub/link.
#   people: Mei is the host, Tomas (may run code, in Julix) and Aiko (may edit) are in; the link is Mei's
#   guest:  Mei is the host and Aiko is in; the link is an invitation that Tomas has not used yet
#   page:   the same, and the link is the invitation's page in a browser
set -eu
mode=$1
name=${SERVER_HUB_NAME:-Furuta Lab}
d=$HOME/.server-hub
sh "$SHOTS_DIR/server-hub/down.sh"
rm -rf "$d"
mkdir -p "$d/pb" "$d/run" "$d/Furuta Lab"
ln -s "$PAPERBOAT_HOME/apps" "$d/pb/apps"
f="$SHOTS_DIR/furuta-lab"
cp "$f/arm-motor.md" "$f/ArmMotor.mo" "$f/SpeedLoop.mo" "$f/design.jl" "$f/gains.toml" "$f/speed.psf" "$d/Furuta Lab/"
mkdir "$d/Furuta Lab/data"; cp "$f/data/step.csv" "$d/Furuta Lab/data/"
node "$SHOTS_DIR/server-hub/stand.mjs" "$d"
server() {
  (export PAPERBOAT_HOME="$d/pb" PAPERBOAT_RUNTIME_DIR="$d/run" PATH="$d/tailnet/bin:$PATH" PAPERBOAT_SHARE_IDLE_MS=600000
    exec "$@")
}
server paperboat hub new "$name" --in "$d/Furuta Lab" > /dev/null
server paperboat hub config "$name" author Mei > /dev/null
server setsid nohup paperboat share --name "$name" --open anywhere > "$d/share.log" 2>&1 < /dev/null &
echo $! > "$d/share.pid"
i=0
until grep -q '/join#' "$d/share.log"; do
  i=$((i + 1)); [ $i -lt 120 ] || { cat "$d/share.log" >&2; exit 1; }
  sleep 1
done
port=$((39400 + $(cat "$PBD/slot")))
echo $port > "$d/port"
setsid nohup node "$SHOTS_DIR/server-hub/front.mjs" "$d" $port > "$d/front.log" 2>&1 < /dev/null &
echo $! > "$d/front.pid"
sleep 1
node "$SHOTS_DIR/server-hub/people.mjs" "$d" $port join "$mode"
# the command typed again gives a new host link, for the same person
if [ "$mode" = people ]; then
  server timeout 60 paperboat share --name "$name" --open anywhere > "$d/again.log" 2>&1
fi
node "$SHOTS_DIR/server-hub/people.mjs" "$d" $port link "$mode"
if [ "$mode" = people ]; then
  setsid nohup node "$SHOTS_DIR/server-hub/presence.mjs" "$d" $port > "$d/presence.log" 2>&1 < /dev/null &
  echo $! > "$d/presence.pid"
fi
# Mei has Malachite open too, for a page that shows who is in
if [ -n "${PRESENCE_MEI-}" ]; then
  setsid nohup node "$SHOTS_DIR/server-hub/presence.mjs" "$d" $port mei > "$d/presence.log" 2>&1 < /dev/null &
  echo $! > "$d/presence.pid"
  sleep 15
fi
