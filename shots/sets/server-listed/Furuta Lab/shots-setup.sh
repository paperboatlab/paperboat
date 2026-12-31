# Furuta Lab and Tank Lab on this computer, and Mei's invitation as host to Rig Lab, a hub on a server with three
# people (server-hub/up.sh)
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.13.0 malachite=0.19.1 simplicial=0.16.0 articula=0.13.0
furuta
tank_lab
SERVER_HUB_NAME="Rig Lab" sh "$SHOTS_DIR/server-hub/up.sh" people
