// The one way to Paperboat: the paperboat CLI with --json. In Electron this runs in the main process
// behind IPC; in the TUI in-process; tests use a fake.

import {spawn, type ChildProcess} from 'node:child_process';
import {createInterface} from 'node:readline';

export {CliError, type Transport} from './error.ts';
import {CliError, type Transport} from './error.ts';

/** A refusal's id in text mode: the CLI says it on a line of its own when PAPERBOAT_SAY_ID is set (src/cli/said.hpp);
 *  --json says it as `msg`. */
const SAID = /^paperboat-msg: (paperboat\.msg\.[a-z0-9-]+)$/;

/** A command typed in the Console ends with whoever runs it, at the latest, also where that process is killed or
 *  crashes and none of its code runs. So the command leads a group of its own, and this shell beside it reads a pipe
 *  from here, which closes when the command is to end or with this process. Then the shell ends the command ($1) and
 *  what it started. What has a session of its own (`s` in ps) was started to go on: an app's server, paperboatd.
 *
 *  The command may be long gone by then and its number ($1) another process's, so the shell notes when $1 began and
 *  ends nothing where one that began at another time has the number now. On Linux that is /proc's ticks since boot:
 *  \`ps -o lstart\` there is worked out from the clock, and moves when the clock is set. $2, for the tests: the time to
 *  have noted. */
export const END_WITH_PIPE = `began() { if [ -d /proc/$$ ]; then sed 's/.*) //' "/proc/$1/stat" 2>/dev/null | cut -d' ' -f20; else ps -o lstart= -p "$1"; fi; }
if [ $# -gt 1 ]; then start=$2; else start=$(began "$1"); fi
read _
[ -n "$start" ] || exit 0
now=$(began "$1")
[ -z "$now" ] || [ "$now" = "$start" ] || exit 0
of() { ps -A -o pid=,ppid=,pgid=,stat= | awk -v c="$1" '{up[$1] = $2; group[$1] = $3; state[$1] = $4}
  END {for (p in up) {for (q = p; q != c && (q in up) && state[q] !~ /s/; q = up[q]); if (q == c || group[p] == c) print p}}'; }
all=$(of "$1")
[ -z "$all" ] && exit
kill $all
# 15 s to end by itself, as a session that is stopped has
i=0
while [ $i -lt 30 ]; do
  ps -p "$(echo $all | tr ' ' ,)" >/dev/null || exit 0
  sleep 0.5
  i=$((i + 1))
done
kill -9 $all $(of "$1")`;

/** Typed commands that go on without the Launcher: a station's \`run\` is a session (it stands in Active sessions,
 *  paperboat#1028), and an update's package manager, run as root, is not cut off half way. */
const goesOn = (argv: string[]) => argv[0] === 'run' || (argv[0] === 'update' && argv.includes('--install'));

/** Ends \`p\` and what it started when the returned function is called, or when this process is gone. */
function endWithPipe(p: ChildProcess): () => void {
  const {pid} = p;
  if (!pid) return () => {}; // it never started
  const watch = spawn('/bin/sh', ['-c', END_WITH_PIPE, 'sh', String(pid)], {detached: true, stdio: ['pipe', 'ignore', 'ignore']});
  p.on('close', () => {
    try {
      process.kill(-pid, 0); // it left something in its group: that ends with this process still
    } catch {
      watch.kill();
    }
  });
  return () => void watch.stdin?.end();
}

/** The CLI at `bin` (default: $PAPERBOAT_BIN, else `paperboat` on PATH). */
export function cliTransport(bin = process.env.PAPERBOAT_BIN || 'paperboat', parent: NodeJS.ProcessEnv = process.env): Transport {
  const env = {...parent, PAPERBOAT_SAY_ID: '1'};
  return {
    call(argv, onLine, json = true, signal, run) {
      return new Promise((resolve, reject) => {
        if (signal?.aborted) return reject(new CliError('aborted', 0, {aborted: true}));
        const typed = run !== undefined && !goesOn(argv); // `run`: what was typed in the Console
        const p = spawn(bin, json ? [...argv, '--json'] : argv, {
          env: run ? {...env, PAPERBOAT_RUN: run} : env,
          stdio: ['ignore', 'pipe', 'pipe'],
          detached: typed,
        });
        const end = typed ? endWithPipe(p) : () => void p.kill();
        let settled = false;
        const onAbort = () => {
          if (settled) return;
          settled = true;
          end();
          reject(new CliError('aborted', 0, {aborted: true}));
        };
        signal?.addEventListener('abort', onAbort, {once: true});
        const finish = (fn: () => void) => {
          signal?.removeEventListener('abort', onAbort);
          if (settled) return;
          settled = true;
          fn();
        };
        let out = '';
        let err = '';
        let msg: string | undefined;
        p.stdout.on('data', d => (out += d));
        createInterface({input: p.stderr}).on('line', l => {
          const said = SAID.exec(l);
          if (said) return void (msg = said[1]);
          err += l + '\n';
          onLine?.(l);
        });
        p.on('error', e => finish(() => reject(new CliError(`${bin} could not start: ${e.message}`, 127))));
        p.on('close', code =>
          finish(() => {
            if (!json) {
              if (code === 0) return resolve(out);
              // the CLI says why on stderr as `paperboat: <why>`
              return reject(
                new CliError(
                  err.trim().replace(/^paperboat: /, '') || `paperboat ${argv.join(' ')} failed (${code})`,
                  code ?? 1,
                  msg ? {msg} : {},
                ),
              );
            }
            let j: unknown;
            try {
              j = out.trim() ? JSON.parse(out) : null;
            } catch {
              return reject(new CliError(err.trim() || `paperboat ${argv.join(' ')}: not JSON`, code ?? 1));
            }
            if (code === 0) return resolve(j);
            const {error, ...extra} = (j ?? {}) as {error?: string};
            reject(new CliError(error ?? (err.trim() || `paperboat ${argv.join(' ')} failed (${code})`), code ?? 1, extra));
          }),
        );
      });
    },
    stream(argv, onItem) {
      const p = spawn(bin, [...argv, '--json'], {env, stdio: ['ignore', 'pipe', 'ignore']});
      createInterface({input: p.stdout}).on('line', l => {
        try {
          onItem(JSON.parse(l));
        } catch {
          // not an item: skip
        }
      });
      const done = new Promise<void>(r => p.on('close', () => r()));
      return {stop: () => void p.kill(), done};
    },
  };
}
