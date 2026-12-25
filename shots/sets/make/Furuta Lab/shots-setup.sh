# Furuta Lab with a script, a model and a table of measurements
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.11.0 malachite=0.16.1 simplicial=0.14.2 articula=0.11.0
mkdir data
cp "$SHOTS_DIR/furuta-lab/design.jl" "$SHOTS_DIR/furuta-lab/ArmMotor.mo" .
cp "$SHOTS_DIR/furuta-lab/data/step.csv" data/
paperboat hub new "Furuta Lab" --in "$PWD" >/dev/null
paperboat hub config "Furuta Lab" author Mei >/dev/null
