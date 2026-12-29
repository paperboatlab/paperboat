# Simplicial and Julix running, Julix one version behind, Articula not installed (a copy with no Articula)
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.11.1 malachite=0.18.0 articula=0.11.2 simplicial=0.15.0
pendulum
start simplicial "$HOME/work/pendulum" >/dev/null
start julix "$HOME/work/pendulum" >/dev/null
