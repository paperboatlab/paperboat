# No Modelica library installed
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.11.1 malachite=0.18.0 simplicial=0.15.0
paperboat package remove modelica-standard-library >/dev/null 2>&1 || true
paperboat addon remove modelica-library Modelica >/dev/null 2>&1 || true
