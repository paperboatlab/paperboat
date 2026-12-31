# Furuta Lab with its package lab-tools, installed, and optimization installed by hand
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.15.0 malachite=0.21.0 simplicial=0.18.0 articula=0.15.0
furuta
lab_tools
paperboat package install optimization >/dev/null
