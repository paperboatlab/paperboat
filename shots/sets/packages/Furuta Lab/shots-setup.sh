# Furuta Lab with its package lab-tools, installed, and optimization installed by hand
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.11.0 malachite=0.16.1 simplicial=0.14.2 articula=0.11.0
furuta
lab_tools
paperboat package install optimization >/dev/null
