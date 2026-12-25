# the example julix/03-julixplot
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.11.0 malachite=0.16.1 simplicial=0.14.2 articula=0.11.0
paperboat example copy julix/03-julixplot --to "$PWD" >/dev/null
e=$PWD/03-julixplot
cp -a "$e/." . && rm -rf "$e"
