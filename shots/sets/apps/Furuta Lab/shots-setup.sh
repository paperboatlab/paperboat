# Simplicial and Julix running, Julix one version behind, Articula not installed (a copy with no Articula)
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.11.0 malachite=0.16.1 articula=0.11.0 simplicial=0.14.2
pendulum
start simplicial "$HOME/work/pendulum" >/dev/null
start julix "$HOME/work/pendulum" >/dev/null
