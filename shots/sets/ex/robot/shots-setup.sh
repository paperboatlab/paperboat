# the example simplicial/06-robot-pick-place-python
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.11.0 malachite=0.16.1 simplicial=0.14.2 articula=0.11.0
paperboat example copy simplicial/06-robot-pick-place-python --to "$PWD" >/dev/null
e=$PWD/06-robot-pick-place-python
cp -a "$e/." . && rm -rf "$e"
