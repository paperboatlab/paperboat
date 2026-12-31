# No Modelica library installed
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.13.0 malachite=0.19.1 simplicial=0.16.0
paperboat package remove modelica-standard-library >/dev/null 2>&1 || true
paperboat addon remove modelica-library Modelica >/dev/null 2>&1 || true
