# Mei, the host of Furuta Lab on a server, has Malachite open, Aiko has joined, and Tomas has an invitation not used yet
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.15.0 malachite=0.21.0 simplicial=0.18.0 articula=0.15.0
PRESENCE_MEI=1 sh "$SHOTS_DIR/server-hub/up.sh" page
