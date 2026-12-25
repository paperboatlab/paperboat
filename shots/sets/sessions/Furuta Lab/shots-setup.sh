# Furuta Lab with a second hub, Simplicial and Julix open on Furuta Lab
. "$SHOTS_DIR/lib.sh"
reset
pretend
furuta
tank_lab
start simplicial "$PWD" >/dev/null
start julix "$PWD" >/dev/null
