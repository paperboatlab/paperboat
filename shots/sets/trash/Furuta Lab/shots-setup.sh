# The hub Furuta Lab with the files of "Work across apps"
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.13.0 malachite=0.19.1 simplicial=0.16.0 articula=0.13.0
furuta
printf '# an older fit of the motor\n' > old-fit.jl
cp data/step.csv data/noise.csv
