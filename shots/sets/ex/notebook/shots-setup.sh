# the example julix/02-notebook
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.15.0 malachite=0.21.0 simplicial=0.18.0 articula=0.15.0
paperboat example copy julix/02-notebook --to "$PWD" >/dev/null
e=$PWD/02-notebook
cp -a "$e/." . && rm -rf "$e"
