# The hub Furuta Lab with the files of "Work across apps"
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.11.1 malachite=0.18.0 simplicial=0.15.0 articula=0.11.2
furuta
printf '# an older fit of the motor\n' > old-fit.jl
cp data/step.csv data/noise.csv
