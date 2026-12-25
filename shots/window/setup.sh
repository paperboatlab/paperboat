# window/setup.sh <name>: what the picture of that name shows. Runs in the test copy, where HOME is /home/mei.
f=$HOME/pendulum
rm -rf "$f"; mkdir "$f"; cd "$f"
. "$SHOTS_DIR/sets/organise/pendulum/shots-setup.sh"
if [ "$1" = paperboat-open-hub-over-app ]; then
  rm -rf "$HOME/Furuta Lab"; mkdir "$HOME/Furuta Lab"; cd "$HOME/Furuta Lab"
  furuta
  tank_lab
fi
printf '{"version": 1, "recent": [{"kind": "folder", "path": "%s", "app": "julix", "at": %s}]}\n' "$f" $(($(date +%s) - 600)) \
  > "$PAPERBOAT_HOME/recent.json"
