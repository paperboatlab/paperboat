// What a command typed in the Console leaves behind: nothing, however the one that runs it ends. No paperboat needed:
// the program stands in for the CLI.

import assert from 'node:assert/strict';
import {spawn, spawnSync} from 'node:child_process';
import {chmodSync, existsSync, mkdtempSync, readFileSync, rmSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join} from 'node:path';
import {after, test} from 'node:test';
import {cliTransport} from '../src/transport.ts';

const dir = mkdtempSync(join(tmpdir(), 'pb-ends-'));
after(() => rmSync(dir, {recursive: true, force: true}));
// It waits for good, with a child in its group, one in a group of its own (as the CLI's children are) and one with a
// session of its own (as an app's server and paperboatd are); each writes its name and pid to $PIDS once it is there.
const bin = join(dir, 'program');
writeFileSync(
  bin,
  `#!/usr/bin/env python3
import os, subprocess, time
def child(name, how):
    subprocess.Popen(['python3', '-c', how + '; import os, time; open(os.environ["PIDS"], "a").write("' + name + ' %d\\\\n" % os.getpid()); time.sleep(120)'])
child('same-group', 'pass')
child('own-group', 'import os; os.setpgid(0, 0)')
child('own-session', 'import os; os.setsid()')
open(os.environ['PIDS'], 'a').write('program %d\\n' % os.getpid())
time.sleep(120)
`,
);
chmodSync(bin, 0o755);

const ALL = ['program', 'same-group', 'own-group', 'own-session'];
const until = async (so: () => boolean, what: string) => {
  for (let i = 0; i < 200; i++) {
    if (so()) return;
    await new Promise(r => setTimeout(r, 50));
  }
  assert.fail(what);
};
const alive = (pid: number) => {
  const state = spawnSync('ps', ['-o', 'stat=', '-p', String(pid)], {encoding: 'utf8'}).stdout.trim();
  return state !== '' && !state.startsWith('Z');
};
let made = 0;
/** A fresh $PIDS, and the four processes once all have written it. */
function pids() {
  const file = join(dir, `pids-${++made}`);
  const read = () =>
    Object.fromEntries((existsSync(file) ? readFileSync(file, 'utf8') : '').split('\n').flatMap(l => (l ? [l.split(' ')] : [])));
  const all = async () => {
    await until(() => Object.keys(read()).length === ALL.length, 'the program and its children never started');
    return read() as Record<string, string>;
  };
  return {file, all};
}
const stop = (started: Record<string, string>) => {
  for (const pid of Object.values(started)) if (alive(+pid)) process.kill(+pid, 'SIGKILL');
};
const left = (started: Record<string, string>) => ALL.filter(name => alive(+started[name]));

test('aborted, a typed command ends with what it started; what has a session of its own goes on', async () => {
  const {file, all} = pids();
  const ac = new AbortController();
  const call = cliTransport(bin, {...process.env, PIDS: file}).call(['session', 'logs', 'x'], undefined, false, ac.signal, 'you-1');
  const started = await all();
  try {
    ac.abort();
    await assert.rejects(call, /aborted/);
    await until(() => left(started).join() === 'own-session', `left: ${left(started).join()}`);
  } finally {
    stop(started);
  }
});

/** Another process that runs `argv` as the Console does, killed once it has started everything. */
async function crashed(argv: string[]) {
  const {file, all} = pids();
  const transport = new URL('../src/transport.ts', import.meta.url).href;
  const host = spawn(
    process.execPath,
    [
      '--input-type=module',
      '-e',
      `import {cliTransport} from ${JSON.stringify(transport)};
      await cliTransport(${JSON.stringify(bin)}).call(${JSON.stringify(argv)}, undefined, false, undefined, 'you-1');`,
    ],
    {env: {...process.env, PIDS: file}, stdio: 'ignore'},
  );
  const started = await all();
  host.kill('SIGKILL');
  return started;
}

test('the process that runs a typed command is killed: the command ends with what it started', async () => {
  const started = await crashed(['runtime', 'events']);
  try {
    await until(() => left(started).join() === 'own-session', `left: ${left(started).join()}`);
  } finally {
    stop(started);
  }
});

test('a station’s run and an update go on: the one is a session, the other isn’t cut off', async () => {
  for (const argv of [
    ['run', '02-cart-pole'],
    ['update', '--install', '--yes'],
  ]) {
    const started = await crashed(argv);
    try {
      await new Promise(r => setTimeout(r, 1500));
      assert.deepEqual(left(started), ALL, argv.join(' '));
    } finally {
      stop(started);
    }
  }
});
