# Julix open on the folder pendulum, nothing run
. "$SHOTS_DIR/lib.sh"
reset
hub_server_stop
pretend julix=0.11.1
pendulum
start julix "$HOME/work/pendulum" >/dev/null
