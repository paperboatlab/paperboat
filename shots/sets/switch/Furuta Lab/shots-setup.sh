# Furuta Lab with Articula, Simplicial and Malachite running on it
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.11.0 malachite=0.16.1 simplicial=0.14.2 articula=0.11.0
furuta
for a in articula simplicial malachite; do start "$a" "$PWD" >/dev/null; done
