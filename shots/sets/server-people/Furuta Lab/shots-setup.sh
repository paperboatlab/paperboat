# Mei, the host of Furuta Lab on a server, has the link that makes her the host; Tomas and Aiko are in (server-hub/up.sh)
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.13.0 malachite=0.19.1 simplicial=0.16.0 articula=0.13.0
sh "$SHOTS_DIR/server-hub/up.sh" people
