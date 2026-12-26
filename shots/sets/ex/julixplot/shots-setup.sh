# the example julix/03-julixplot
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.11.1 malachite=0.18.0 simplicial=0.15.0 articula=0.11.2
paperboat example copy julix/03-julixplot --to "$PWD" >/dev/null
e=$PWD/03-julixplot
cp -a "$e/." . && rm -rf "$e"
