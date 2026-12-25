# A folder with two folders and three scripts
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.11.0 malachite=0.16.1 simplicial=0.14.2 articula=0.11.0
mkdir data out
cp "$SHOTS_DIR/pendulum/untitled.jl" decay.jl
cp "$SHOTS_DIR/furuta-lab/design.jl" design.jl
printf 'using JulixPlot\nfig = Figure()\n' > plot.jl
cp "$SHOTS_DIR/furuta-lab/data/step.csv" data/
