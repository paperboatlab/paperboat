# Julix open on the folder pendulum, nothing run
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.13.0
pendulum
start julix "$HOME/work/pendulum" >/dev/null
