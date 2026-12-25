# A hub, two scripts and a folder that were opened before, for the Start page
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.11.0 malachite=0.16.1 simplicial=0.14.2 articula=0.11.0
cp "$SHOTS_DIR/pendulum/untitled.jl" decay.jl
h="$HOME/work/Furuta Lab"
rm -rf "$h"; mkdir -p "$h"
paperboat hub new "Furuta Lab" --in "$h" >/dev/null
cp "$SHOTS_DIR/furuta-lab/design.jl" "$h/"
now=$(date +%s)
cat > "$PAPERBOAT_HOME/recent.json" <<JSON
{"version": 1, "recent": [
  {"kind": "hub", "path": "$h", "app": "julix", "at": $((now - 600))},
  {"kind": "file", "path": "$h/design.jl", "app": "julix", "at": $((now - 3600))},
  {"kind": "file", "path": "$PWD/decay.jl", "app": "julix", "at": $((now - 90000))}
]}
JSON
