# the four apps installed, and the Cart-Pole station of the examples unpacked (it shows under Installed)
. "$SHOTS_DIR/lib.sh"
reset
pretend malachite=0.18.0 julix=0.11.1 articula=0.11.2 simplicial=0.15.0
rm -rf "$PAPERBOAT_HOME/stations" "$HOME/cart-pole-src"
cp -r "$PAPERBOAT_HOME/cache/examples/simplicial/02-cart-pole-cpp" "$HOME/cart-pole-src"
rm "$HOME/cart-pole-src/example.toml"
simplicial pack "$HOME/cart-pole-src" --out "$HOME/cart-pole-src/station.pst" >/dev/null
simplicial unpack "$HOME/cart-pole-src/station.pst" --dir "$PAPERBOAT_HOME/stations/02-cart-pole-cpp" >/dev/null
rm -rf "$HOME/cart-pole-src"
