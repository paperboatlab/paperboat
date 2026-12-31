# Furuta Lab with Articula, Simplicial and Malachite running on it
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.15.0 malachite=0.21.0 simplicial=0.18.0 articula=0.15.0
furuta
for a in articula simplicial malachite; do start "$a" "$PWD" >/dev/null; done
