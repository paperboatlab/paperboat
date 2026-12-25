# The package optimization installed by hand, beside the julixplot that Julix brings
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.11.0 malachite=0.16.1 simplicial=0.14.2 articula=0.11.0
paperboat package install optimization >/dev/null
