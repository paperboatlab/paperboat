# Furuta Lab with its own settings
. "$SHOTS_DIR/lib.sh"
reset
pretend
furuta
paperboat hub config "Furuta Lab" keep 1y >/dev/null
paperboat hub config "Furuta Lab" ignore ".paperboat/out/ out/ *.tmp *.log build/" >/dev/null
