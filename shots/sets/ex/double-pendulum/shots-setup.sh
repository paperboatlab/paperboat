# the example modelica/05-double-pendulum
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.15.0 malachite=0.21.0 simplicial=0.18.0 articula=0.15.0
paperboat example copy modelica/05-double-pendulum --to "$PWD" >/dev/null
e=$PWD/05-double-pendulum
cp -a "$e/." . && rm -rf "$e"
