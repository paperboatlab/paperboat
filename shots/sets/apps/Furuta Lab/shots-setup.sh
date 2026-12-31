# Simplicial and Julix running, Julix one version behind, Articula not installed (a copy with no Articula)
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.15.0 malachite=0.21.0 articula=0.15.0 simplicial=0.18.0
pendulum
start simplicial "$HOME/work/pendulum" >/dev/null
start julix "$HOME/work/pendulum" >/dev/null
