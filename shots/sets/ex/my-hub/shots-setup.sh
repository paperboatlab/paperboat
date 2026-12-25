# the example hubs/my-hub
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.11.0 malachite=0.16.1 simplicial=0.14.2 articula=0.11.0
paperboat example copy hubs/my-hub --to "$PWD" >/dev/null
e=$PWD/my-hub
cp -a "$e/." . && rm -rf "$e"
