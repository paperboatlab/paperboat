# Furuta Lab with its package lab-tools, installed, and optimization installed by hand
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.11.1 malachite=0.18.0 simplicial=0.15.0 articula=0.11.2
furuta
lab_tools
paperboat package install optimization >/dev/null
