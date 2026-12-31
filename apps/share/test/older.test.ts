// The apps that don't know each person's right: when they are started again, what a start that fails or takes long does,
// and who waits for one.
import '../../../scripts/own-folders.mts';
import {test, type TestContext} from 'node:test';
import assert from 'node:assert/strict';
import {spawn} from 'node:child_process';
import {once} from 'node:events';
import http from 'node:http';
import type {AddressInfo} from 'node:net';
import {setImmediate as turn} from 'node:timers/promises';
import {olderApps} from '../src/older.ts';
import {answered} from '../src/restart.ts';

/** One app, with the right, whose starts fail `fails` times first; the clock is the test's. */
function one(t: TestContext, fails = 0) {
  t.mock.timers.enable({apis: ['setTimeout', 'Date']});
  const said: string[] = [];
  t.mock.method(console, 'error', (...all: unknown[]) => said.push(all.join(' ')));
  const at = {may: true, starts: [] as boolean[], back: 0, said};
  const restart = async (execute: boolean) => {
    at.starts.push(execute);
    if (fails-- > 0) throw Error('its server ended');
  };
  const older = olderApps([{name: 'malachite', execute: true, restart}], {
    shared: true,
    wanted: () => at.may,
    cut() {},
    back: () => void at.back++,
  });
  const pass = async (ms: number) => {
    t.mock.timers.tick(ms);
    older.settle();
    await turn();
  };
  return {...at, at, older, pass};
}

test('the right goes at once, and comes back once nobody without it has been there for ten minutes', async t => {
  const {at, older, pass} = one(t);
  at.may = false;
  await pass(0);
  assert.deepEqual(at.starts, [false]);
  // who joins and leaves again and again starts it no more
  for (let i = 0; i < 20; i++) {
    at.may = true;
    await pass(60_000);
    at.may = false;
    await pass(1000);
    assert.ok(older.open('malachite'));
  }
  assert.deepEqual(at.starts, [false]);
  at.may = true;
  await pass(0);
  await pass(10 * 60_000 - 1);
  assert.deepEqual(at.starts, [false]);
  await pass(1);
  assert.deepEqual(at.starts, [false, true]);
});

test('an app that does not start again is tried after 5 s and then every 30 s, and it is said once each way', async t => {
  const {at, older, pass} = one(t, 3);
  at.may = false;
  await pass(0);
  assert.deepEqual([at.starts.length, older.open('malachite')], [1, false]);
  const waited = older.ready('malachite', 20_000);
  for (const [ms, starts] of [
    [4999, 1],
    [1, 2],
    [29_999, 2],
    [1, 3],
  ]) {
    await pass(ms);
    assert.equal(at.starts.length, starts);
  }
  assert.equal(await waited, false);
  const next = older.ready('malachite', 40_000);
  await pass(30_000);
  assert.deepEqual([at.starts.length, at.back, older.open('malachite'), await next], [4, 1, true, true]);
  assert.equal(at.said.filter(line => line.includes('did not start again: its server ended')).length, 1);
  assert.equal(at.said.filter(line => line.includes('Malachite runs again.')).length, 1);
});

test('a hub that is no longer shared tries no more, and whoever waits is let go', async t => {
  const {at, older, pass} = one(t, 99);
  at.may = false;
  await pass(0);
  const waited = older.ready('malachite', 20_000);
  older.stop();
  assert.equal(await waited, false);
  await pass(120_000);
  assert.equal(at.starts.length, 1);
});

test('a server that starts slowly is waited for while its process lives, and one that ended is not', async t => {
  // it holds its port from the start, one let go would soon be another test's, and hangs up on whoever asks until it is up
  let up = () => false;
  const server = http.createServer((_req, res) => (up() ? void res.writeHead(403).end() : void res.destroy())).listen(0, '127.0.0.1');
  await once(server, 'listening');
  t.after(() => server.close());
  const {port} = server.address() as AddressInfo;
  const gone = spawn(process.execPath, ['-e', '']);
  await once(gone, 'exit');
  const before = Date.now();
  await assert.rejects(answered(port, gone), /its server ended/);
  assert.ok(Date.now() - before < 2000);
  const slow = spawn(process.execPath, ['-e', 'setTimeout(() => {}, 60000)']);
  t.after(() => void slow.kill());
  // the clock is the test's: each time it is asked, a second has gone by. It is up after twelve, longer than the ten there
  // used to be
  t.mock.timers.enable({apis: ['Date'], now: before});
  up = () => {
    if (Date.now() - before >= 12_000) return true;
    t.mock.timers.tick(1000);
    return false;
  };
  assert.equal(await answered(port, slow), false);
  assert.ok(Date.now() - before >= 12_000);
});
