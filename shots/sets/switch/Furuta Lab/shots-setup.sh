# Furuta Lab with Articula, Simplicial and Malachite running on it
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.11.1 malachite=0.18.0 simplicial=0.15.0 articula=0.11.2
furuta
for a in articula simplicial malachite; do start "$a" "$PWD" >/dev/null; done
