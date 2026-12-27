// Each person's right: what the apps are told of it, what a change of it ends, and the apps that don't know it.
import {test, type TestContext} from 'node:test';
import assert from 'node:assert/strict';
import http, {type IncomingHttpHeaders} from 'node:http';
import type {Duplex} from 'node:stream';
import {setTimeout as delay} from 'node:timers/promises';
import type {Hub} from '../src/gateway.ts';
import type {Julix} from '../src/julix.ts';
import {mount} from '../src/mounted.ts';
import type {Older} from '../src/older.ts';
import {listen, shared, until} from './shared-hub.ts';

const host = '127.0.0.1';
const json = {'content-type': 'application/json'};

/** An app's server: it says what it was asked with, keeps event streams and sockets open, counts sign-outs and keeps what
 * it is told of rights. `answers` says how it takes the next of those: with a status, by dropping the connection, or not
 * at all; 204 once none is left. */
async function app(t: TestContext) {
  const sockets: IncomingHttpHeaders[] = [];
  const open = new Set<Duplex>();
  const rights: {proof: unknown; body: unknown}[] = [];
  const answers: (number | 'drop' | 'hold')[] = [];
  let revoked = 0;
  const server = http.createServer(async (req, res) => {
    if (req.url === '/_paperboat/revoke') return void res.end(String(++revoked));
    if (req.url === '/_paperboat/rights' && req.method === 'POST') {
      let text = '';
      for await (const part of req) text += part;
      rights.push({proof: req.headers['x-paperboat-gateway'], body: JSON.parse(text)});
      const how = answers.shift() ?? 204;
      if (how === 'drop') return void req.socket.destroy();
      if (how === 'hold') return;
      return void res.writeHead(how).end();
    }
    if (req.url === '/events') return void res.writeHead(200).write('hello');
    res.end(JSON.stringify(req.headers));
  });
  server.on('upgrade', (req, socket) => {
    sockets.push(req.headers);
    open.add(socket);
    socket.on('error', () => {}).once('close', () => open.delete(socket));
    socket.write('HTTP/1.1 101 Switching Protocols\r\nConnection: Upgrade\r\nUpgrade: websocket\r\nSec-WebSocket-Accept: x\r\n\r\n');
  });
  t.after(() => {
    for (const socket of open) socket.destroy();
  });
  return {port: await listen(t, server), sockets, rights, answers, revoked: () => revoked};
}

/** A Julix in this process: the gateway gives it who is asking through `bind`. */
function julixAt(port: number) {
  const bound: Parameters<Julix['bind']>[0][] = [];
  const julix: Julix = {port, token: 'x'.repeat(64), rights: true, scripts: () => [], bind: lookup => bound.push(lookup), close() {}};
  return {julix, bound};
}

/** The hub `a` with a Malachite and a Julix that keep sockets, the host and two guests in it. */
async function three(t: TestContext, runCode = true) {
  const malachite = await app(t),
    script = await app(t);
  const {julix, bound} = julixAt(script.port);
  const at = await shared(t, {runCode, a: hub => ({ports: {...hub.ports, malachite: malachite.port}, julix})});
  const mika = await at.hostOf(at.a);
  const ada = await at.comeIn((await at.invite(mika, {may: 'edit'})).code, 'Ada');
  const jonas = await at.comeIn((await at.invite(mika, {may: 'run'})).code, 'Jonas');
  const [mikaId, adaId, jonasId] = at.a.people.people().map(p => p.id);
  const heard = async (cookie: string, of = 'malachite', headers: http.OutgoingHttpHeaders = {}) => {
    const answer = await at.ask(`/h/a/${of}/`, {cookie, headers});
    assert.equal(answer.status, 200, answer.text);
    return answer.body as IncomingHttpHeaders;
  };
  /** A socket through the gateway; `ended` is true once it is cut. */
  const socket = (cookie: string, path: string) =>
    new Promise<{ended: boolean}>((resolve, reject) => {
      const req = http.request({
        host,
        port: at.port,
        path,
        headers: {
          host: new URL(at.origin).host,
          origin: at.origin,
          cookie,
          connection: 'Upgrade',
          upgrade: 'websocket',
          'sec-websocket-key': 'aaaaaaaaaaaaaaaaaaaaaa==',
          'sec-websocket-version': '13',
          'x-paperboat-person-may': 'run',
        },
      });
      req.on('upgrade', (_res, up) => {
        const state = {ended: false};
        up.on('error', () => {}).once('close', () => (state.ended = true));
        up.resume();
        t.after(() => void up.destroy());
        resolve(state);
      });
      req.on('response', res => reject(Error('answered ' + res.statusCode)));
      req.on('error', reject).end();
    });
  const note = (cookie: string) => socket(cookie, '/h/a/malachite/api/live/socket?window=window-one');
  const jl = (cookie: string) => socket(cookie, '/h/a/julix/socket?window=00000000-0000-0000-0000-000000000001');
  const change = (id: string, may: string) => at.ask('/h/a/auth/people/' + id, {method: 'PATCH', cookie: mika, json: {may}});
  return {...at, malachite, script, bound, mika, ada, jonas, mikaId, adaId, jonasId, heard, note, jl, change};
}

test('every request, socket and bind says who it is and what they may, and a browser’s own words never count', async t => {
  const at = await three(t);
  const claims = {'x-paperboat-person-role': 'host', 'x-paperboat-person-may': 'run', 'x-paperboat-person-id': at.mikaId};
  for (const [cookie, id, role, may] of [
    [at.mika, at.mikaId, 'host', 'run'],
    [at.ada, at.adaId, 'guest', 'edit'],
    [at.jonas, at.jonasId, 'guest', 'run'],
  ]) {
    for (const name of ['malachite', 'simplicial', 'julix']) {
      const headers = await at.heard(cookie, name, claims);
      assert.deepEqual(
        [headers['x-paperboat-person-id'], headers['x-paperboat-person-role'], headers['x-paperboat-person-may']],
        [id, role, may],
      );
    }
    await at.note(cookie);
    await at.jl(cookie);
    for (const sockets of [at.malachite.sockets, at.script.sockets]) {
      const headers = sockets.at(-1)!;
      assert.deepEqual(
        [headers['x-paperboat-person-id'], headers['x-paperboat-person-role'], headers['x-paperboat-person-may']],
        [id, role, may],
      );
    }
    const session = (await at.heard(cookie))['x-paperboat-session-id'] as string;
    const bound = at.bound[0](session)!;
    assert.deepEqual([bound.session, bound.actor, bound.role, bound.may], [session, id, role, may]);
    const told = (await at.ask('/h/a/auth/session', {cookie})).body;
    assert.deepEqual([told.actor, told.role, told.may], [id, role, may]);
  }
});

test('a share that gives no right to run tells nobody they have it, whatever People says', async t => {
  const at = await three(t, false);
  for (const cookie of [at.mika, at.jonas]) assert.equal((await at.heard(cookie))['x-paperboat-person-may'], 'edit');
  assert.deepEqual(
    (await at.people(at.mika)).people.map((p: any) => p.may),
    ['edit', 'edit', 'edit'],
  );
  assert.equal((await at.change(at.adaId, 'run')).body.may, 'edit');
  assert.equal((await at.heard(at.ada))['x-paperboat-person-may'], 'edit');
  assert.deepEqual(at.malachite.rights, []); // nothing changed for them, so nothing is said
  const made = await at.invite(at.mika, {may: 'run'});
  assert.equal(made.may, 'edit');
  assert.deepEqual(
    (await at.people(at.mika)).invitations.map((i: any) => i.may),
    ['edit'],
  );
  for (const code of [made.code, at.a.people.hostLink().code]) assert.equal((await at.ask('/join/look', {json: {code}})).body.may, 'edit');
});

test('where People says who runs code, the developer code gives nobody the right', async t => {
  const at = await shared(t, {a: () => ({runCode: true, codeRuns: false})});
  const mika = await at.hostOf(at.a);
  const ada = await at.comeIn((await at.invite(mika, {may: 'run'})).code, 'Ada');
  const jonas = await at.signIn('Jonas');
  const may = async (cookie: string) => (await at.ask('/h/a/auth/session', {cookie})).body.may;
  assert.deepEqual(await Promise.all([mika, ada, jonas].map(may)), ['run', 'run', 'edit']);
});

test('a changed right ends what that person has open in every app and nothing of anybody else’s', async t => {
  const at = await three(t);
  const theirs = [await at.stream(at.ada), await at.note(at.ada), await at.jl(at.ada)];
  const others = [await at.stream(at.jonas), await at.note(at.jonas), await at.jl(at.mika)];
  const session = (await at.heard(at.ada))['x-paperboat-session-id'];
  assert.equal((await at.change(at.adaId, 'edit')).status, 200); // the right they have already
  await at.heard(at.ada);
  assert.deepEqual(
    theirs.map(open => open.ended),
    [false, false, false],
  );
  assert.equal((await at.change(at.adaId, 'run')).body.may, 'run');
  await until(() => theirs.every(open => open.ended));
  assert.deepEqual(
    others.map(open => open.ended),
    [false, false, false],
  );
  const after = await at.heard(at.ada);
  assert.deepEqual([after['x-paperboat-person-may'], after['x-paperboat-session-id']], ['run', session]);
  assert.equal(at.malachite.revoked(), 0); // what runs already may finish
  // taken out, they lose them again, and the apps are told that the session is over
  const again = [await at.note(at.ada), await at.jl(at.ada)];
  assert.equal((await at.ask('/h/a/auth/people/' + at.adaId, {method: 'DELETE', cookie: at.mika, headers: json})).status, 204);
  await until(() => again.every(open => open.ended) && at.malachite.revoked() === 1);
  assert.equal(others[2].ended, false);
});

/** Asks the gateway as that person until `done`: every request makes it look again. */
async function asking(at: Awaited<ReturnType<typeof three>>, cookie: string, done: () => boolean) {
  for (let i = 0; i < 500 && !done(); i++) {
    await at.heard(cookie);
    await delay(10);
  }
  assert.ok(done());
}

test('an app that can’t be reached, or doesn’t answer, is told again until it answers', async t => {
  const at = await three(t);
  await at.heard(at.ada);
  at.malachite.answers.push('drop', 'hold', 403); // any answer will do: an app without the path gives its own
  await at.change(at.adaId, 'run');
  await asking(at, at.jonas, () => at.malachite.rights.length === 3);
  for (let i = 0; i < 5; i++) await at.heard(at.jonas);
  await delay(50);
  assert.equal(at.malachite.rights.length, 3);
  assert.equal(new Set(at.malachite.rights.map(told => JSON.stringify(told))).size, 1);
});

test('who has not been told a right hears the newest one, and nothing once signed out', async t => {
  const at = await three(t);
  const session = (await at.heard(at.ada))['x-paperboat-session-id'];
  const last = () => (at.malachite.rights.at(-1)?.body as {may: string} | undefined)?.may;
  at.malachite.answers.push(...Array<'drop'>(1000).fill('drop'));
  await at.change(at.adaId, 'run');
  await at.change(at.adaId, 'edit');
  await asking(at, at.jonas, () => last() === 'edit');
  at.malachite.answers.length = 0; // reached again
  const before = at.malachite.rights.length;
  await asking(at, at.jonas, () => at.malachite.rights.length > before);
  await delay(50);
  const told = at.malachite.rights.length;
  for (let i = 0; i < 5; i++) await at.heard(at.jonas);
  await delay(50);
  assert.equal(at.malachite.rights.length, told);
  assert.deepEqual(at.malachite.rights.at(-1), {proof: at.a.token, body: {sessionId: session, may: 'edit'}});

  at.malachite.answers.push(...Array<'drop'>(1000).fill('drop'));
  await at.change(at.adaId, 'run');
  await asking(at, at.jonas, () => last() === 'run');
  await at.ask('/h/a/auth/people/' + at.adaId, {method: 'DELETE', cookie: at.mika, headers: json});
  await delay(50); // what was on its way has arrived
  const atRemoval = at.malachite.rights.length;
  for (let i = 0; i < 5; i++) await at.heard(at.jonas);
  await delay(50);
  assert.equal(at.malachite.rights.length, atRemoval);
});

test('a changed right is told to the apps at once, with no request of that person’s', async t => {
  const at = await three(t);
  const session = (await at.heard(at.ada))['x-paperboat-session-id'];
  await at.heard(at.jonas);
  assert.equal((await at.change(at.adaId, 'edit')).status, 200); // the right they have already
  assert.equal((await at.change(at.adaId, 'run')).status, 200);
  await until(() => at.malachite.rights.length === 1);
  assert.equal((await at.change(at.adaId, 'edit')).status, 200);
  await until(() => at.malachite.rights.length === 2);
  await delay(50);
  assert.deepEqual(at.malachite.rights, [
    {proof: at.a.token, body: {sessionId: session, may: 'run'}},
    {proof: at.a.token, body: {sessionId: session, may: 'edit'}},
  ]);
  assert.equal(at.malachite.revoked(), 0);
});

/** Restarts that the test ends: each call is kept, and waits for `done` or `failed`. */
function restarts() {
  const calls: {execute: boolean; done: () => void; failed: (error: Error) => void}[] = [];
  const restart = (execute: boolean) =>
    new Promise<void>((done, failed) => {
      calls.push({execute, done, failed});
    });
  return {calls, restart};
}

test('an app that does not know the right runs code only while everybody may, and nothing reaches it while it restarts', async t => {
  const said: string[] = [];
  t.mock.method(console, 'error', (...all: unknown[]) => said.push(all.join(' ')));
  const malachite = restarts();
  const older: Older[] = [{name: 'malachite', execute: true, restart: malachite.restart}];
  // a page asked for while the app starts is waited for only a moment here
  const at = await shared(t, {runCode: true, starting: 50, a: () => ({older})});
  const mika = await at.hostOf(at.a);
  const jonas = await at.comeIn((await at.invite(mika, {may: 'run'})).code, 'Jonas');
  const reach = async (cookie: string, of = 'malachite') => (await at.ask(`/h/a/${of}/`, {cookie})).status;
  assert.equal(await reach(jonas), 200);
  assert.equal(malachite.calls.length, 0);
  const open = await at.stream(mika);
  const ada = await at.comeIn((await at.invite(mika, {may: 'edit'})).code, 'Ada');
  // at once: before the app is started again, and before anybody asks for it
  await until(() => open.ended && malachite.calls.length === 1);
  assert.equal(malachite.calls[0].execute, false);
  for (const cookie of [ada, jonas, mika]) assert.equal(await reach(cookie), 503);
  assert.equal((await at.ask('/h/a/malachite/', {cookie: mika})).headers['retry-after'], '10');
  assert.equal(await reach(ada, 'simplicial'), 200); // the other knows the right
  assert.match(said.join('\n'), /Malachite doesn't know who may run code.*Update Malachite\./);
  assert.equal(said.length, 1);
  malachite.calls[0].done();
  assert.equal(await reach(ada), 200);
  // everybody may again: started once more, with the right, ten minutes later
  const adaId = at.a.people.people().find(p => p.name === 'Ada')!.id;
  const change = (may: string) => at.ask('/h/a/auth/people/' + adaId, {method: 'PATCH', cookie: mika, json: {may}});
  const real = Date.now.bind(Date);
  let ahead = 0;
  t.mock.method(Date, 'now', () => real() + ahead);
  await change('run');
  assert.deepEqual([malachite.calls.length, await reach(mika)], [1, 200]);
  ahead = 10 * 60_000;
  assert.equal(await reach(jonas, 'simplicial'), 200); // any request looks again
  assert.deepEqual(
    malachite.calls.map(call => call.execute),
    [false, true],
  );
  assert.equal(await reach(mika), 503);
  // and if they may not before it is up, it is not reached with what it was started with
  await change('edit');
  malachite.calls[1].done();
  await until(() => malachite.calls.length === 3);
  assert.equal(await reach(ada), 503);
  malachite.calls[2].failed(Error('no such file'));
  await until(() => said.some(line => line.includes('did not start again: no such file')));
  assert.equal(await reach(ada), 503);
  assert.equal(await reach(mika), 503);
});

test('a page asked for while its app starts waits for it, and is not answered for who has gone meanwhile', async t => {
  t.mock.method(console, 'error', () => {});
  const malachite = restarts();
  const older: Older[] = [{name: 'malachite', execute: true, restart: malachite.restart}];
  const at = await shared(t, {runCode: true, a: () => ({older})});
  const mika = await at.hostOf(at.a);
  const link = (await at.invite(mika, {may: 'edit', many: true})).code;
  const ada = await at.comeIn(link, 'Ada');
  const jonas = await at.comeIn(link, 'Jonas');
  await until(() => malachite.calls.length === 1);
  const answers: Record<string, number> = {};
  const page = async (who: string, cookie: string) => (answers[who] = (await at.ask('/h/a/malachite/', {cookie})).status);
  const asked = [page('mika', mika), page('ada', ada), page('jonas', jonas)];
  await delay(100);
  assert.deepEqual(answers, {});
  const jonasId = at.a.people.people().find(p => p.name === 'Jonas')!.id;
  await at.ask('/h/a/auth/people/' + jonasId, {method: 'DELETE', cookie: mika, headers: json});
  malachite.calls[0].done();
  await Promise.all(asked);
  assert.deepEqual(answers, {mika: 200, ada: 200, jonas: 401});
});

test('a share that gives no right to run starts no app again and says nothing', async t => {
  const said: string[] = [];
  t.mock.method(console, 'error', (...all: unknown[]) => said.push(all.join(' ')));
  const malachite = restarts();
  const at = await shared(t, {a: () => ({older: [{name: 'malachite', execute: false, restart: malachite.restart}]})});
  const mika = await at.hostOf(at.a);
  const ada = await at.comeIn((await at.invite(mika, {may: 'edit'})).code, 'Ada');
  assert.equal((await at.ask('/h/a/malachite/', {cookie: ada})).status, 200);
  assert.deepEqual([malachite.calls.length, said], [0, []]);
});

test('an app in this process that is started again is bound again, and answers nothing in between', async t => {
  t.mock.method(console, 'error', () => {});
  const script = await app(t);
  const {julix, bound} = julixAt(script.port);
  julix.rights = false;
  const starts = restarts();
  const older: Older[] = [{name: 'julix', execute: true, restart: starts.restart}];
  const hub = (): Partial<Hub> => ({julix, older});
  const at = await shared(t, {runCode: true, starting: 50, a: hub});
  const mika = await at.hostOf(at.a);
  const session = (await at.ask('/h/a/julix/', {cookie: mika})).body['x-paperboat-session-id'];
  assert.equal(bound.length, 1);
  assert.equal(bound[0](session)!.may, 'run');
  await at.comeIn((await at.invite(mika, {may: 'edit'})).code, 'Ada');
  assert.equal(bound[0](session), undefined);
  assert.equal((await at.ask('/h/a/julix/', {cookie: mika})).status, 503);
  starts.calls[0].done();
  await until(() => bound.length === 2);
  assert.equal(bound[1](session)!.may, 'run');
  assert.equal((await at.ask('/h/a/julix/', {cookie: mika})).status, 200);
});

test('an app in this process says by its first answer whether it knows the right', async t => {
  for (const rights of [true, false]) {
    const mountShared = async () => {
      const server = http.createServer((_req, res) => void res.writeHead(401, rights ? {'X-Paperboat-Rights': '1'} : {}).end());
      const port = await listen(t, server);
      return {port, close: () => server.close()};
    };
    const {mounted} = await mount('Julix', mountShared, '.', 'a', {execute: false, home: '.'});
    assert.equal(mounted.rights, rights);
  }
});
