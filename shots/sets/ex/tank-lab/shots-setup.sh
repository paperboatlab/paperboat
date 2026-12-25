# the example malachite/tank-lab
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.11.0 malachite=0.16.1 simplicial=0.14.2 articula=0.11.0
paperboat example copy malachite/tank-lab --to "$PWD" >/dev/null
e=$PWD/tank-lab
cp -a "$e/." . && rm -rf "$e"
