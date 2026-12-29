# The package optimization installed, its Simplicial toolkit then removed from the disk by hand
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.11.1 malachite=0.18.0 simplicial=0.15.0 articula=0.11.2
paperboat package install optimization >/dev/null
rm -rf "$PAPERBOAT_HOME/toolkits/optimization"
