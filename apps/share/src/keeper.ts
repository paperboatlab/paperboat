// A share that is killed (SIGKILL, or a crash of Node) stops nothing itself, and on Linux and macOS what it started
// then goes on. The keeper is a shell that is told what the share has started. When the share's end of the pipe closes,
// however the share ended, it stops what is left as the share does: SIGTERM, and SIGKILL to what still lives after GRACE.
import {spawn, type ChildProcess} from 'node:child_process';
import type {Socket} from 'node:net';

/** How long a server has after SIGTERM while it lives, as `paperboat session stop` gives: one that writes a file finishes it. */
export const GRACE = 15_000;

const SCRIPT = `kept=
while read -r what pid; do
  if [ "$what" = + ]; then kept="$kept $pid"
  else left=; for p in $kept; do [ "$p" = "$pid" ] || left="$left $p"; done; kept=$left; fi
done
[ "$kept" ] || exit 0
kill -s TERM -- $kept 2>/dev/null
n=0
while [ "$kept" ] && [ $n -lt ${GRACE / 1000} ]; do
  sleep 1; n=$((n+1))
  left=; for p in $kept; do kill -s 0 -- "$p" 2>/dev/null && left="$left $p"; done; kept=$left
done
[ "$kept" ] && kill -s KILL -- $kept 2>/dev/null`;

let keeper: ChildProcess | undefined;

// Windows has no /bin/sh, and ends what a process started in another way. `group`: the child leads a process group of its
// own, and the whole of it is stopped.
export function keep(child: ChildProcess, group = false) {
  if (process.platform === 'win32' || !child.pid) return;
  const pid = group ? -child.pid : child.pid;
  if (!keeper) {
    // a session of its own: what a terminal sends to the share's group doesn't end the keeper first
    keeper = spawn('/bin/sh', ['-c', SCRIPT], {detached: true, stdio: ['pipe', 'ignore', 'ignore']});
    keeper.on('error', () => {});
    keeper.unref();
    // neither keeps the share running
    (keeper.stdin as Socket | null)?.on('error', () => {}).unref();
  }
  keeper.stdin?.write('+ ' + pid + '\n');
  child.once('exit', () => keeper?.stdin?.write('- ' + pid + '\n'));
}
