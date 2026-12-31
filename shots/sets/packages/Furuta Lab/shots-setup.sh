# Furuta Lab with its package lab-tools, installed, and optimization installed by hand
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.13.0 malachite=0.19.1 simplicial=0.16.0 articula=0.13.0
furuta
lab_tools
paperboat package install optimization >/dev/null
