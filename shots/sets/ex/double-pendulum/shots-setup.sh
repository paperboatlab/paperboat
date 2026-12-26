# the example modelica/05-double-pendulum
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.11.1 malachite=0.18.0 simplicial=0.15.0 articula=0.11.2
paperboat example copy modelica/05-double-pendulum --to "$PWD" >/dev/null
e=$PWD/05-double-pendulum
cp -a "$e/." . && rm -rf "$e"
