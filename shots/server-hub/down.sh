# server-hub/down.sh: ends what up.sh started, each by the number of its process group
d=$HOME/.server-hub
for n in presence front share; do
  if [ -f "$d/$n.pid" ]; then
    group=$(cat "$d/$n.pid") i=0
    kill -- "-$group" 2> /dev/null || true
    # a share takes a while to end, and takes its sockets with it: the next one must not be there yet
    while kill -0 -- "-$group" 2> /dev/null && [ $i -lt 30 ]; do i=$((i + 1)); sleep 1; done
  fi
  rm -f "$d/$n.pid"
done
[ ! -d "$d/run" ] || PAPERBOAT_HOME="$d/pb" PAPERBOAT_RUNTIME_DIR="$d/run" paperboat daemon stop > /dev/null 2>&1 || true
sleep 2
