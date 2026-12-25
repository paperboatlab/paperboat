# No Modelica library installed
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.11.0 malachite=0.16.1 simplicial=0.14.2
paperboat package remove modelica-standard-library >/dev/null 2>&1 || true
paperboat addon remove modelica-library Modelica >/dev/null 2>&1 || true
