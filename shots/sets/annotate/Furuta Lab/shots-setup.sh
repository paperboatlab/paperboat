# the hub Furuta Lab, and a picture of Julix's window on it with design.jl run, for the scene to hand to the capture:
# the tool's browser has no screen to capture
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.11.0 malachite=0.16.1 simplicial=0.14.2 articula=0.11.0
furuta
# photographed from a copy of the folder, where this script doesn't show
w="$HOME/work/annotate/Furuta Lab"
rm -rf "$w" && mkdir -p "$w" && cp -a . "$w" && rm "$w/shots-setup.sh"
u=$(start julix "$w")
julix "$u" open:design.jl press:F5 wait:100 shot:.window
paperboat session stop --all >/dev/null
