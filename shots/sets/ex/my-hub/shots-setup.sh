# the example hubs/my-hub
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.15.0 malachite=0.21.0 simplicial=0.18.0 articula=0.15.0
paperboat example copy hubs/my-hub --to "$PWD" >/dev/null
e=$PWD/my-hub
cp -a "$e/." . && rm -rf "$e"
