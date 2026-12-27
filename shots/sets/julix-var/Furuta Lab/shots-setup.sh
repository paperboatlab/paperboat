# the hub Furuta Lab, with Julix open on it and design.jl run: Simplicial lists its variables
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.13.0 malachite=0.19.1 simplicial=0.16.0 articula=0.13.0
furuta
u=$(start julix "$PWD")
julix "$u" open:design.jl press:F5 done wait:3
# Julix gives its variables to the stations that run when a script ends, and Simplicial opens after this: once more then
( sleep 25; julix "$u" open:design.jl press:F5 done wait:5 ) > /dev/null 2>&1 < /dev/null &
