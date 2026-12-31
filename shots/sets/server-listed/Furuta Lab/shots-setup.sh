# Furuta Lab and Tank Lab on this computer, and Mei's invitation as host to Rig Lab, a hub on a server with three
# people (server-hub/up.sh)
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.15.0 malachite=0.21.0 simplicial=0.18.0 articula=0.15.0
furuta
tank_lab
SERVER_HUB_NAME="Rig Lab" sh "$SHOTS_DIR/server-hub/up.sh" people
