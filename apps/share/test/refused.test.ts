// What somebody hears whose sign-in ended while the share was down: the same on a request, a stream and a socket, and who
// took them out only to the browser that was.
import {test, type TestContext} from 'node:test';
import assert from 'node:assert/strict';
import {once} from 'node:events';
import http from 'node:http';
import type {AddressInfo} from 'node:net';
import {code, shared, socketEnd} from './shared-hub.ts';

type Share = Awaited<ReturnType<typeof shared>>;
const DAY = 86_400_000;
const type = {'content-type': 'application/json'};

/** The answer to a request and to an event stream's request, and how a socket ends. */
async function hears(s: Share, cookie: string, hub = 'a') {
  const at = `/h/${hub}/malachite`;
  const request = await s.ask(`/h/${hub}/auth/session`, {cookie});
  const stream = await s.ask(at + '/events', {cookie, headers: {accept: 'text/event-stream'}});
  const socket = await socketEnd(`http://127.0.0.1:${s.port}${at}/api/live/socket?window=page1234`, {origin: s.origin, cookie});
  return {request: [request.status, request.text], stream: [stream.status, stream.text], socket};
}
const all = (said: string) => ({request: [401, said], stream: [401, said], socket: [4401, said]});

/** The share stopped, and started again on what it wrote. */
async function restarted(t: TestContext, s: Share, more: Parameters<typeof shared>[1] = {}) {
  s.server.closeAllConnections();
  s.server.close();
  return shared(t, {...more, home: s.home});
}

/** Mika, who hosts, takes Ada out; Ada's and Mika's cookies. */
async function takenOut(s: Share, name = 'Mika') {
  const mika = await s.hostOf(s.a, name);
  const ada = await s.comeIn((await s.invite(mika)).code, 'Ada');
  const {id} = s.a.people.people().find(p => p.name === 'Ada')!;
  assert.equal((await s.ask('/h/a/auth/people/' + id, {method: 'DELETE', cookie: mika, headers: type})).status, 204);
  return {mika, ada};
}

test('who was taken out hears by whom, after a restart too, and nobody else hears a name', async t => {
  const first = await shared(t);
  const {ada} = await takenOut(first);
  const s = await restarted(t, first);
  assert.deepEqual(await hears(s, ada), all('{"gone":{"by":"Mika"}}'));
  const page = await s.ask('/h/a/', {cookie: ada, headers: {accept: 'text/html'}});
  assert.equal(page.status, 401);
  assert.match(page.text, /Mika has taken you out of this hub\./);
  // a sign-in that never was, no sign-in, Ada's at a hub she was not in, and an address where there is no hub
  for (const [cookie, hub] of [
    ['pb_a=made-up', 'a'],
    ['', 'a'],
    [ada.replace('pb_a', 'pb_b'), 'b'],
    [ada.replace('pb_a', 'pb_none'), 'none'],
  ])
    assert.deepEqual(await hears(s, cookie, hub), all('{}'), hub + ' ' + cookie);
});

test('a removal ends when the person is invited again and comes in', async t => {
  const first = await shared(t);
  const {mika, ada} = await takenOut(first);
  const s = await restarted(t, first);
  const {code: link} = await s.invite(mika);
  // looking at the link is not coming in
  assert.equal((await s.ask('/join/look', {cookie: ada, json: {code: link}})).body.state, 'open');
  assert.deepEqual(await hears(s, ada), all('{"gone":{"by":"Mika"}}'));
  assert.equal((await s.ask('/join', {cookie: ada, json: {code: link, name: 'Ada'}})).status, 200);
  assert.deepEqual(await hears(s, ada), all('{}'));
  assert.deepEqual(await hears(await restarted(t, s), ada), all('{}'));
});

test('who comes back with the developer code is told of no removal either', async t => {
  const s = await shared(t);
  const {ada} = await takenOut(s);
  const body = String(new URLSearchParams({name: 'Ada', code}));
  const headers = {'content-type': 'application/x-www-form-urlencoded'};
  assert.equal((await s.ask('/h/a/auth/sign-in', {cookie: ada, body, headers})).status, 303);
  assert.deepEqual(await hears(s, ada), all('{}'));
});

test('signed out by a new developer code, or run out, while the share was down: a no, without a name', async t => {
  const first = await shared(t);
  const byCode = await first.signIn('Ada');
  const mika = await first.hostOf(first.a);
  const old = await first.comeIn((await first.invite(mika)).code, 'Jonas');
  const changed = await restarted(t, first, {code: () => 'k'.repeat(25)});
  assert.deepEqual(await hears(changed, byCode), all('{}'));
  assert.equal((await changed.ask('/h/a/auth/session', {cookie: old})).status, 200);
  const later = await restarted(t, changed);
  later.later(401 * DAY);
  assert.deepEqual(await hears(later, old), all('{}'));
});

test("a socket's reason holds a name as far as a close frame has room", async t => {
  const s = await shared(t);
  const name = '🚣'.repeat(30);
  const {ada} = await takenOut(s, name);
  const {request, socket} = await hears(s, ada);
  assert.deepEqual(request, [401, JSON.stringify({gone: {by: name}})]);
  assert.equal(socket[0], 4401);
  const reason = socket[1] as string;
  assert.ok(Buffer.byteLength(reason) <= 123);
  const by: string = JSON.parse(reason).gone.by;
  assert.ok(by.length > 0 && name.startsWith(by) && !by.includes('�'));
});

test('a socket that asks for a protocol is refused in it', async t => {
  const s = await shared(t);
  const url = `http://127.0.0.1:${s.port}/h/a/simplicial/ws/station/1`;
  assert.deepEqual(await socketEnd(url, {origin: s.origin}, ['paperboat.one', 'paperboat.two']), [4401, '{}']);
});

// When the computer shuts down, the apps' servers end with the share, and the address answers for a moment longer.
test('a stream asked for when its app has just ended is to be tried again, not given up', async t => {
  const servers = [http.createServer(), http.createServer()];
  for (const server of servers) await once(server.listen(0, '127.0.0.1'), 'listening');
  const [malachite, simplicial] = servers.map(server => (server.address() as AddressInfo).port);
  for (const server of servers) server.close();
  const s = await shared(t, {b: {ports: {malachite, simplicial}}});
  const cookie = await s.hostOf(s.b);
  const asked = async (accept: string) => (await s.ask('/h/b/malachite/events', {cookie, headers: {accept}})).status;
  // the kit gives a stream up on any answer but 426
  assert.equal(await asked('text/event-stream'), 426);
  assert.equal(await asked('*/*'), 502);
});
