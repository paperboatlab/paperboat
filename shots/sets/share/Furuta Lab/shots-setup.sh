# the hub Furuta Lab, shared, with Mei in it on the note arm-motor; the scene's browser comes in as Tomas
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.11.0 malachite=0.16.1 simplicial=0.14.2 articula=0.11.0
furuta
h="$HOME/work/share/Furuta Lab"
rm -rf "$h" && mkdir -p "$h" && cp -a . "$h" && rm "$h/shots-setup.sh"
# the hub's id and the code are fixed, so the scene can name the address and type the code
sed -i 's/^id = .*/id = "h_000000furutalab1"/' "$h/.paperboat/hub.toml"
share() {
  pkill -f "paperboat/share/main.mjs $h" || true; pkill -f "node .*share-guest[.]mjs http" || true; sleep 2
  paperboat share "$h" > "$HOME/share.log" 2>&1 < /dev/null &
  for _ in $(seq 1 40); do grep -q 'Developer code' "$HOME/share.log" && break; sleep 2; done
}
share
code=paper-party-grass-tanks-wheat
f=$(sed -n 's/^Developer code in //p' "$HOME/share.log")
[ -z "$f" ] || { echo "$code" > "$f"; share; }
u=$(sed -n 's/^Shared hub //p' "$HOME/share.log")
node "$SHOTS_DIR/share-guest.mjs" "$u" "$code" Mei > "$HOME/share-guest.log" 2>&1 < /dev/null &
for _ in $(seq 1 40); do grep -q -E '^in|rror' "$HOME/share-guest.log" && break; sleep 2; done
