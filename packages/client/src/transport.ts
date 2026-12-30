// The one way to Paperboat: the paperboat CLI with --json. In Electron this runs in the main process
// behind IPC; in the TUI in-process; tests use a fake.

import {spawn} from 'node:child_process';
import {createInterface} from 'node:readline';

export {CliError, type Transport} from './error.ts';
import {CliError, type Transport} from './error.ts';

/** A refusal's id in text mode: the CLI says it on a line of its own when PAPERBOAT_SAY_ID is set (src/cli/said.hpp);
 *  --json says it as `msg`. */
const SAID = /^paperboat-msg: (paperboat\.msg\.[a-z0-9-]+)$/;

/** The CLI at `bin` (default: $PAPERBOAT_BIN, else `paperboat` on PATH). */
export function cliTransport(bin = process.env.PAPERBOAT_BIN || 'paperboat', parent: NodeJS.ProcessEnv = process.env): Transport {
  const env = {...parent, PAPERBOAT_SAY_ID: '1'};
  return {
    call(argv, onLine, json = true, signal, run) {
      return new Promise((resolve, reject) => {
        if (signal?.aborted) return reject(new CliError('aborted', 0, {aborted: true}));
        const p = spawn(bin, json ? [...argv, '--json'] : argv, {
          env: run ? {...env, PAPERBOAT_RUN: run} : env,
          stdio: ['ignore', 'pipe', 'pipe'],
        });
        let settled = false;
        const onAbort = () => {
          if (settled) return;
          settled = true;
          p.kill();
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
