# Julix has run a script, and later, while the Console is open, a hub is made in a terminal
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.15.0 malachite=0.21.0 simplicial=0.18.0 articula=0.15.0
pendulum
u=$(start julix "$HOME/work/pendulum")
julix "$u" open:untitled.jl press:F5 done
settled
( sleep 45; paperboat hub new "Tank Lab" ) > /dev/null 2>&1 < /dev/null &
