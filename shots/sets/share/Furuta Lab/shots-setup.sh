# the hub Furuta Lab, shared, with Mei in it on the note arm-motor; the scene's browser comes in as Tomas
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.15.0 malachite=0.21.0 simplicial=0.18.0 articula=0.15.0
furuta
h="$HOME/work/share/Furuta Lab"
rm -rf "$h" && mkdir -p "$h" && cp -a . "$h" && rm "$h/shots-setup.sh"
# the hub's id and the code are fixed, so the scene can name the address and type the code
sed -i 's/^id = .*/id = "h_000000furutalab1"/' "$h/.paperboat/hub.toml"
# the share program itself, as `paperboat share <folder> --run-code` runs it: one hub, on this computer alone
main=$(dirname "$(command -v paperboat)")/../share/paperboat/share/main.mjs
# stopped by the PIDs that the last run wrote down
halt() { for f in "$@"; do [ ! -f "$f" ] || kill "$(cat "$f")" 2>/dev/null || true; rm -f "$f"; done; sleep 2; }
share() {
  halt "$HOME/share.pid" "$HOME/share-guest.pid"
  node "$main" "$h" --run-code > "$HOME/share.log" 2>&1 < /dev/null &
  echo $! > "$HOME/share.pid"
  for _ in $(seq 1 40); do grep -q 'Developer code' "$HOME/share.log" && break; sleep 2; done
}
share
code=paper-party-grass-tanks-wheat
f=$(sed -n 's/^Developer code in //p' "$HOME/share.log")
[ -z "$f" ] || { echo "$code" > "$f"; share; }
u=$(sed -n 's/^Shared hub //p' "$HOME/share.log")
node "$SHOTS_DIR/share-guest.mjs" "$u" "$code" Mei > "$HOME/share-guest.log" 2>&1 < /dev/null &
echo $! > "$HOME/share-guest.pid"
for _ in $(seq 1 40); do grep -q -E '^in|rror' "$HOME/share-guest.log" && break; sleep 2; done
