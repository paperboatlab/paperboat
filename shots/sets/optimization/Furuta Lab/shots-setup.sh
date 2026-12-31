# The package optimization installed by hand, beside the julixplot that Julix brings
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.15.0 malachite=0.21.0 simplicial=0.18.0 articula=0.15.0
paperboat package install optimization >/dev/null
