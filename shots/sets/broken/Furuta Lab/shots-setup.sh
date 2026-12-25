# The package optimization installed, its Simplicial toolkit then removed from the disk by hand
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.11.0 malachite=0.16.1 simplicial=0.14.2 articula=0.11.0
paperboat package install optimization >/dev/null
rm -rf "$PAPERBOAT_HOME/toolkits/optimization"
