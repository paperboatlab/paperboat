# Julix on the folder pendulum, its script run: one Julia session
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.11.0
pendulum
u=$(start julix "$HOME/work/pendulum")
julix "$u" open:untitled.jl press:F5 done
settled
