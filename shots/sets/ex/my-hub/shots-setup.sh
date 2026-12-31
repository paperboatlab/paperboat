# the example hubs/my-hub
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.13.0 malachite=0.19.1 simplicial=0.16.0 articula=0.13.0
paperboat example copy hubs/my-hub --to "$PWD" >/dev/null
e=$PWD/my-hub
cp -a "$e/." . && rm -rf "$e"
