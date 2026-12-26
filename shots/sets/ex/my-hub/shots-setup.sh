# the example hubs/my-hub
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.11.1 malachite=0.19.0 simplicial=0.15.0 articula=0.11.2
paperboat example copy hubs/my-hub --to "$PWD" >/dev/null
e=$PWD/my-hub
cp -a "$e/." . && rm -rf "$e"
