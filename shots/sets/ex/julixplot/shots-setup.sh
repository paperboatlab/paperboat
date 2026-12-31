# the example julix/03-julixplot
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.15.0 malachite=0.21.0 simplicial=0.18.0 articula=0.15.0
paperboat example copy julix/03-julixplot --to "$PWD" >/dev/null
e=$PWD/03-julixplot
cp -a "$e/." . && rm -rf "$e"
