# Tomas, who has Tank Lab on this computer, has an invitation to Furuta Lab on a server (server-hub/up.sh)
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.15.0 malachite=0.21.0 simplicial=0.18.0 articula=0.15.0
tank_lab
sh "$SHOTS_DIR/server-hub/up.sh" guest
