# The hub "Tank study" after the steps of "Make a hub and go back in its history": levels.md added, edited, restored
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.11.1 malachite=0.18.0 simplicial=0.15.0 articula=0.11.2
paperboat hub new "Tank study" >/dev/null
paperboat hub config "Tank study" author Mei >/dev/null
h="$HOME/Documents/paperboat/Tank study"
u=$(start malachite "$h")
printf '# levels\n\nThe tank drains through a valve. Its time constant is 3 minutes.\n' > "$h/levels.md"; version "$u"
sleep 2
sed -i 's/3 minutes/8 minutes/' "$h/levels.md"; version "$u"
sleep 2
added=$(paperboat hub history "Tank study" levels.md | awk 'END {print $1}')
paperboat hub restore "Tank study" "$added" levels.md >/dev/null
paperboat session stop --all >/dev/null
