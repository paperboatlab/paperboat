# the example modelica/05-double-pendulum
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.11.0 malachite=0.16.1 simplicial=0.14.2 articula=0.11.0
paperboat example copy modelica/05-double-pendulum --to "$PWD" >/dev/null
e=$PWD/05-double-pendulum
cp -a "$e/." . && rm -rf "$e"
