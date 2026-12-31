// The contract: the real paperboat binary's --json against the types. Needs a build
// ($PAPERBOAT_BIN, else <repo>/build/paperboat); skipped without one. No daemon.

import '../../../scripts/own-folders.mts';
import assert from 'node:assert/strict';
import {existsSync, mkdirSync, mkdtempSync, rmSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join} from 'node:path';
import {after, test} from 'node:test';
import {createClient} from '../src/client.ts';
import {cliTransport} from '../src/transport.ts';

const bin = process.env.PAPERBOAT_BIN || new URL('../../../build/paperboat', import.meta.url).pathname;
const home = mkdtempSync(join(tmpdir(), 'pb-client-'));
after(() => rmSync(home, {recursive: true, force: true}));
// A list of indexes of the test's own, with none in it: the shipped indexes.toml names the live package index, whose
// state would be in what the CLI says (pb#798). GitHub's releases nowhere; apps.toml and the rest are the build's.
const data = join(home, 'data');
mkdirSync(data);
writeFileSync(join(data, 'indexes.toml'), '');
const t = cliTransport(bin, {
  ...process.env,
  PAPERBOAT_HOME: home,
  PAPERBOAT_RUNTIME_DIR: join(home, 'run'),
  PAPERBOAT_DATA_DIR: data,
  PAPERBOAT_GITHUB_API: 'file:///nowhere',
});
const skip = existsSync(bin) ? false : `no paperboat build at ${bin}`;

test('help, apps and sessions have the shapes the client reads', {skip}, async () => {
  const c = createClient(t);
  await c.refresh();
  const s = c.getState();
  assert.deepEqual(s.errors, {commands: undefined, apps: undefined, sessions: undefined});
  for (const k of ['id', 'name', 'args', 'desc', 'group', 'app', 'alias', 'tui']) assert.ok(k in s.commands[0], k);
  assert.ok(s.commands.some(x => x.id === 'app.install'));
  const m = s.apps.find(a => a.name === 'malachite');
  assert.ok(m);
  assert.equal(m.installed, null);
  assert.equal(m.sessions, 0);
  assert.deepEqual(m.runtimes, ['julia@1.11', 'python@3.12']);
  assert.deepEqual(s.sessions, []);
  assert.equal(existsSync(join(home, 'cache/indexes')), false, 'the CLI went to an index: the test must read none');
});

test('a failure carries the CLI message', {skip}, async () => {
  const c = createClient(t);
  await c.refresh();
  const job = await c.run('app open malachite');
  assert.equal(job.state, 'failed');
  assert.match(job.error!, /paperboat app install malachite/);
  assert.equal(job.extra?.msg, 'paperboat.msg.app-not-installed'); // its message, for Learn more
});

test('text mode: the CLI words, and its reason on failure', {skip}, async () => {
  const c = createClient(t);
  assert.match((await c.run('channel', {text: true})).result as string, /^release\n$/);
  const f = await c.run('app open malachite', {text: true});
  assert.match(f.error!, /^malachite is not installed/);
  assert.equal(f.extra?.msg, 'paperboat.msg.app-not-installed'); // the id's own line, taken out of the words
  assert.doesNotMatch(f.error!, /paperboat-msg/);
});

test("text mode: the refusal's id is read off its own line, never shown; the words as they were", async () => {
  const fake = join(home, 'fake-paperboat');
  writeFileSync(
    fake,
    `#!/bin/sh\n[ "$PAPERBOAT_SAY_ID" = 1 ] || { echo "paperboat: not asked" >&2; exit 2; }\necho "working" >&2\necho "paperboat: no session named x; paperboat session list shows them" >&2\necho "paperboat-msg: paperboat.msg.no-session" >&2\nexit 2\n`,
    {mode: 0o755},
  );
  const lines: string[] = [];
  await assert.rejects(
    cliTransport(fake).call(['session', 'logs', 'x'], l => lines.push(l), false),
    (e: Error & {extra?: Record<string, unknown>}) => {
      assert.equal(e.message, 'working\npaperboat: no session named x; paperboat session list shows them');
      assert.deepEqual(e.extra, {msg: 'paperboat.msg.no-session'});
      return true;
    },
  );
  assert.deepEqual(lines, ['working', 'paperboat: no session named x; paperboat session list shows them']);
});
