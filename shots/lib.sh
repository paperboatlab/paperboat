# Sourced by the shots-setup.sh of the scene folders (". "$SHOTS_DIR/lib.sh""). It runs in the copy of a test copy of
# Paperboat, where HOME is /home/mei, in the scene's folder. Nothing here runs on anybody's own Paperboat.
: "${SHOTS_DIR:?take the pictures with shots/take.sh}"
[ "$HOME" = /home/mei ] || { echo "not a test copy: HOME is $HOME" >&2; exit 2; }
set -e

# every scene starts with no hub, no trust, no history and nothing recent
reset() {
  rm -rf "$PAPERBOAT_HOME/hubs" "$PAPERBOAT_HOME/hubs.toml" "$PAPERBOAT_HOME/recent.json" \
    "$HOME/Documents/paperboat" "$PAPERBOAT_HOME/trusted-hubs.json"
}

# A releases list of GitHub that the copy reads instead of the real one: no scene depends on what is out today.
#   pretend [<repo>=<version>]…   the repos named have this release, the others none
pretend() {
  d=$HOME/pretend/github/repos/paperboatlab
  rm -rf "$HOME/pretend/github"
  for r in paperboat malachite julix articula simplicial; do
    mkdir -p "$d/$r"; echo '[]' > "$d/$r/releases"
  done
  for a in "$@"; do
    n=${a%=*} v=${a#*=}
    printf '[{"tag_name":"v%s","html_url":"https://github.com/paperboatlab/%s/releases/tag/v%s","assets":[{"name":"%s-%s.tar.gz","browser_download_url":"file:///nothing","size":1}]}]\n' "$v" "$n" "$v" "$n" "$v" > "$d/$n/releases"
  done
}

# start <app> <folder>: prints the address of the app, started on the folder
start() { paperboat app open "$1" "$2" --start --no-open | grep -o 'http://127\.0\.0\.1:[0-9]*' | head -1; }

# version <address>: a version of the hub as it is now, made by Malachite at that address
version() { curl -sf -XPOST -H "Origin: $1" "$1/api/versions/checkpoint" >/dev/null; }

# The model as a station and its linear form, as the two exports of Articula write them. Made once for a copy.
exports() {
  c=$PAPERBOAT_HOME/shots-cache
  if [ ! -f "$c/arm-motor.pst" ] || [ ! -f "$c/ArmMotor-lin.jl" ]; then
    mkdir -p "$c"
    (cd "$SHOTS_DIR/furuta-lab" && articula-server export ArmMotor.mo --model ArmMotor --as station --out "$c/arm-motor.pst" >&2 &&
      articula-server export ArmMotor.mo --model ArmMotor --as linear --lang julia --out "$c/ArmMotor-lin.jl" >&2)
  fi
}

# The hub Furuta Lab in the folder we are in, with the files that the examples of "Work across apps" make, each added
# in a version of its own. Stops Malachite again.
furuta() {
  exports
  paperboat hub new "Furuta Lab" --in "$PWD" >/dev/null
  paperboat hub config "Furuta Lab" author Mei >/dev/null
  u=$(start malachite "$PWD")
  s=$SHOTS_DIR/furuta-lab c=$PAPERBOAT_HOME/shots-cache
  cp "$s/ArmMotor.mo" .; version "$u"
  mkdir stations; cp "$c/arm-motor.pst" stations/; version "$u"
  cp "$s/speed.psf" .; version "$u"
  mkdir out; cp "$c/ArmMotor-lin.jl" out/; cp "$s/design.jl" .; version "$u"
  cp "$s/gains.toml" "$s/SpeedLoop.mo" .; version "$u"
  mkdir data; cp "$s/data/step.csv" data/; version "$u"
  cp "$s/arm-motor.md" .; version "$u"
  paperboat session stop --all >/dev/null
}

# A second hub, from the example Tank Lab, beside the folder we are in
tank_lab() {
  rm -rf "$HOME/Tank Lab"
  cp -r "$PAPERBOAT_HOME/cache/examples/malachite/tank-lab" "$HOME/Tank Lab"
  rm -rf "$HOME/Tank Lab/example.toml" "$HOME/Tank Lab/.paperboat"
  paperboat hub new "Tank Lab" --in "$HOME/Tank Lab" >/dev/null
  paperboat hub config "Tank Lab" author Mei >/dev/null
}

# julix <address> <script of steps…>: does something in Julix at that address, in a browser with no window
#   julix <address> open:<file> press:F5 done
julix() { node "$SHOTS_DIR/drive.mjs" "$@"; }

# A hub that is not there: https://hub.example.org answers on this computer, so the Launcher finds it
# (hub-server.mjs, and launcher-remote beside this file sends the name there)
remote_hub() {
  hub_server_stop
  openssl req -x509 -newkey rsa:2048 -nodes -days 2 -subj /CN=hub.example.org \
    -keyout "$PAPERBOAT_HOME/hub.key" -out "$PAPERBOAT_HOME/hub.crt" >/dev/null 2>&1
  nohup node "$SHOTS_DIR/hub-server.mjs" "$PAPERBOAT_HOME" >/dev/null 2>&1 &
}
hub_server_stop() { pkill -f "hub-server.mjs $PAPERBOAT_HOME" || true; }

# The folder of "Getting started" in the home, with its one script
pendulum() {
  rm -rf "$HOME/pendulum"; mkdir -p "$HOME/pendulum"
  cp "$SHOTS_DIR"/pendulum/* "$HOME/pendulum/"
}

# until Paperboat has nothing of its own left to build (it prepares a runtime's packages in the background), so that
# only what the scene started is listed as running
settled() {
  i=0
  while paperboat runtime ps | grep -q 'paperboatd'; do
    i=$((i + 1)); [ $i -lt 120 ] || { echo "paperboatd is still building after 10 minutes" >&2; return 1; }
    sleep 5
  done
}
