# the example simplicial/06-robot-pick-place-python
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.11.0 malachite=0.16.1 simplicial=0.14.2 articula=0.11.0
paperboat example copy simplicial/06-robot-pick-place-python --to "$PWD" >/dev/null
e=$PWD/06-robot-pick-place-python
cp -a "$e/." . && rm -rf "$e"
# its station, running for as long as the picture is taken
paperboat run . > "$HOME/station.log" 2>&1 < /dev/null &
for _ in $(seq 1 60); do grep -q -E 'running paperboat-station|^error' "$HOME/station.log" && break; sleep 3; done
sleep 8
