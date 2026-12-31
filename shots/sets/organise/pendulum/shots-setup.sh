# A folder with two folders and three scripts
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.15.0 malachite=0.21.0 simplicial=0.18.0 articula=0.15.0
mkdir data out
cp "$SHOTS_DIR/pendulum/untitled.jl" decay.jl
cp "$SHOTS_DIR/furuta-lab/design.jl" design.jl
printf 'using JulixPlot\nfig = Figure()\n' > plot.jl
cp "$SHOTS_DIR/furuta-lab/data/step.csv" data/
