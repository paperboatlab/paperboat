# a newer Paperboat to install, and Julix with a Julia session on the folder pendulum
. "$SHOTS_DIR/lib.sh"
reset
hub_server_stop
pendulum
u=$(start julix "$HOME/pendulum")
julix "$u" open:untitled.jl press:F5 done
settled
newer
