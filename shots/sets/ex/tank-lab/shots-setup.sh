# the example malachite/tank-lab
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.15.0 malachite=0.21.0 simplicial=0.18.0 articula=0.15.0
paperboat example copy malachite/tank-lab --to "$PWD" >/dev/null
e=$PWD/tank-lab
cp -a "$e/." . && rm -rf "$e"
