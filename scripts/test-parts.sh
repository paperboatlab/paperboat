#!/usr/bin/env bash
# usage: [SHARD=<machine>/<machines>] scripts/test-parts.sh <parts> <seed> [<catch2 args>...] : scripts/test.sh in <parts>
# parts side by side on this machine. Each part runs its share of every binary's cases, ordered by the one <seed> and then
# cut, so together they are every case once, and each has a sandbox of its own (a home, temp and runtime folders) in /tmp:
# short, for the sockets in it. They share the machine's ports: a case that starts a server has a port that no other such
# case has. With SHARD, <machines> machines share the cases between them, all with one <seed>, and this is <machine>'s
# share, from 0. A part with no case of some binary passes it: there are binaries with fewer cases than parts.
# On Linux a part's TMPDIR is behind a link, as a Mac's sandbox has it (sandbox.sh).
# Each part's output is printed once all have ended; fails when any part did.
set -euo pipefail
cd "$(dirname "$0")/.."
[ $# -ge 2 ] || { sed -n 2p "$0" >&2; exit 2; }
parts=$1 seed=$2; shift 2
shard=${SHARD:-0/1}
machine=${shard%/*} machines=${shard#*/}
link=()
[ "$(uname)" != Linux ] || link=(bash -c 'mkdir -p "$TMPDIR/r" && ln -sfn r "$TMPDIR/l" && TMPDIR="$TMPDIR/l" exec "$@"' _)
base=/tmp/pb-parts-$(id -u)-$(pwd -P | cksum | cut -d ' ' -f 1)
mkdir -p "$base"
pids=()
for ((i = 0; i < parts; i++)); do
  scripts/sandbox.sh "$base/$i" ${link[@]+"${link[@]}"} scripts/test.sh "$@" --order rand --rng-seed "$seed" \
    --shard-count "$((machines * parts))" --shard-index "$((machine * parts + i))" --allow-running-no-tests > "$base/$i.log" 2>&1 &
  pids+=($!)
done
failed=()
for ((i = 0; i < parts; i++)); do
  wait "${pids[i]}" || failed+=("$((i + 1))")
  echo "── part $((i + 1)) of $parts, seed $seed ──"
  cat "$base/$i.log"
done
[ ${#failed[@]} = 0 ] || { echo "test-parts.sh: failed: part ${failed[*]} of $parts, seed $seed" >&2; exit 1; }
