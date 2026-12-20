import {test} from 'node:test';
import assert from 'node:assert/strict';
import http from 'node:http';
import type {AddressInfo} from 'node:net';
import {once} from 'node:events';
import {gateway} from '../src/gateway.ts';
import {grantFor, type Julix} from '../src/julix.ts';

async function start(t: import('node:test').TestContext, lifetime?: number, mount = false) {
  const host = '127.0.0.1';
  const revoked: string[] = [];
  const upgrades: http.IncomingMessage[] = [];
  async function backend() {
    const server = http
      .createServer((req, res) => {
        if (req.url === '/_paperboat/revoke') {
          revoked.push(String(req.headers['x-paperboat-gateway']));
          res.end();
          return;
        }
        if (req.url === '/events') {
          res.writeHead(200).write('hello');
          return;
        }
        res.end(JSON.stringify(req.headers));
      })
      .listen(0, host);
    server.on('upgrade', (req, socket) => {
      upgrades.push(req);
      socket.on('error', () => socket.destroy());
      socket.end('HTTP/1.1 403 Forbidden\r\nConnection: close\r\n\r\n');
    });
    await once(server, 'listening');
    t.after(() => {
      server.closeAllConnections();
      server.close();
    });
    return (server.address() as AddressInfo).port;
  }
  const code = 'j'.repeat(25);
  const make = async (id: string) => ({
    id,
    name: 'Research <Lab>',
    token: id.repeat(32),
    ports: {malachite: await backend(), simplicial: await backend()},
    readCode: () => code,
  });
  let lookup: Parameters<Julix['bind']>[0] = () => undefined;
  const julix: Julix | undefined = mount
    ? {
        files: ['one.jl'],
        port: await backend(),
        token: 'x'.repeat(64),
        bind: fn => {
          lookup = fn;
        },
        close() {},
      }
    : undefined;
  const a = {...(await make('a')), julix},
    b = await make('b');
  const probe = http.createServer().listen(0, host);
  await once(probe, 'listening');
  const port = (probe.address() as AddressInfo).port;
  probe.close();
  await once(probe, 'close');
  const origin = 'http://' + host + ':' + port;
  const server = gateway([a, b], origin, lifetime).listen(port, host);
  await once(server, 'listening');
  t.after(() => {
    server.closeAllConnections();
    server.close();
  });
  const base = origin + '/h/a';
  const post = (path: string, body: URLSearchParams, cookie = '') =>
    fetch(base + path, {method: 'POST', headers: {origin, cookie}, body, redirect: 'manual'});
  const login = async () => {
    const page = await fetch(base + '/simplicial/?open=Private.psf', {headers: {accept: 'text/html'}});
    assert.equal(page.status, 401);
    const html = await page.text();
    assert.match(html, /Research &lt;Lab&gt;/);
    assert.doesNotMatch(html, /Private.psf|<script/);
    const next = html.match(/name="next" value="([^"]+)"/)?.[1];
    assert.ok(next);
    const reply = await post('/auth/sign-in', new URLSearchParams({name: 'Ada', code, next}));
    assert.equal(reply.status, 303);
    assert.equal(reply.headers.get('location'), '/h/a/simplicial/?open=Private.psf');
    return reply.headers.get('set-cookie')!.split(';')[0];
  };
  return {origin, base, login, post, a, revoked, upgrades, lookup};
}
test('a private return link and a single authenticated identity in both apps', async t => {
  const {base, origin, login, post} = await start(t);
  const cookie = await login();
  const headers = {cookie, 'x-paperboat-person-id': 'forged', 'x-paperboat-gateway': 'wrong'};
  assert.equal((await fetch(base + '/julix/', {headers})).status, 404);
  const first = (await (await fetch(base + '/malachite/', {headers})).json()) as Record<string, string>;
  const second = (await (await fetch(base + '/simplicial/', {headers})).json()) as Record<string, string>;
  for (const key of ['person-id', 'person-color', 'session-id', 'person-name'])
    assert.equal(first['x-paperboat-' + key], second['x-paperboat-' + key]);
  assert.equal(first['x-paperboat-person-name'], 'Ada');
  assert.notEqual(first['x-paperboat-person-id'], 'forged');
  assert.equal(first.cookie, undefined);
  assert.equal((await fetch(origin + '/h/b/malachite/', {headers})).status, 401);
  assert.equal((await fetch(base + '/malachite/_paperboat/revoke', {headers})).status, 403);
  assert.equal((await fetch(base + '/auth/sign-out', {method: 'POST', headers: {cookie, origin: 'https://other.invalid'}})).status, 403);
  assert.equal((await post('/auth/sign-out', new URLSearchParams(), cookie)).status, 303);
  for (const app of ['malachite', 'simplicial']) assert.equal((await fetch(base + '/' + app + '/', {headers})).status, 401);
});
test('only an authenticated same-origin note socket reaches the designated hub', async t => {
  const {origin, base, login, post, a, upgrades} = await start(t);
  const cookie = await login();
  const path = '/malachite/api/live/socket?window=page1234';
  const tryUpgrade = (url: string, from = origin, session = cookie) =>
    new Promise<void>(resolve => {
      const req = http.get(url, {
        headers: {cookie: session, origin: from, connection: 'Upgrade', upgrade: 'websocket', 'x-paperboat-session-id': 'forged'},
      });
      req
        .once('error', () => resolve())
        .once('response', res => {
          res.resume();
          resolve();
        });
    });
  await tryUpgrade(base + path, 'https://other.invalid');
  await tryUpgrade(base + path, origin, '');
  await tryUpgrade(origin + '/h/b' + path);
  await tryUpgrade(base + path + '&other=1');
  await tryUpgrade(base + '/malachite/_paperboat/revoke');
  assert.equal(upgrades.length, 0);
  await tryUpgrade(base + path);
  assert.equal(upgrades.length, 1);
  const [{url, headers}] = upgrades;
  assert.equal(url, '/api/live/socket?window=page1234');
  assert.equal(headers.host, '127.0.0.1:' + a.ports.malachite);
  assert.equal(headers['x-paperboat-gateway'], a.token);
  assert.equal(headers['x-paperboat-hub-id'], a.id);
  assert.ok(headers['x-paperboat-session-id'] && headers['x-paperboat-session-id'] !== 'forged');
  assert.equal(headers.cookie, undefined);
  await post('/auth/sign-out', new URLSearchParams(), cookie);
  await tryUpgrade(base + path);
  assert.equal(upgrades.length, 1);
});
test('rotation closes active streams and notifies both backends', async t => {
  const {base, a, login, revoked} = await start(t);
  const cookie = await login();
  const stream = await fetch(base + '/malachite/events', {headers: {cookie}, signal: AbortSignal.timeout(5000)});
  a.readCode = () => 't'.repeat(25);
  assert.equal((await fetch(base + '/simplicial/', {headers: {cookie}})).status, 401);
  await assert.rejects(stream.text(), /terminated|closed/);
  for (let i = 0; i < 50 && revoked.length !== 2; i++) await new Promise(r => setTimeout(r, 10));
  assert.deepEqual(revoked, [a.token, a.token]);
});
test('expired sessions cannot access either app', async t => {
  const {base, login} = await start(t, 1);
  const cookie = await login();
  await new Promise(r => setTimeout(r, 10));
  for (const app of ['malachite', 'simplicial']) assert.equal((await fetch(base + '/' + app + '/', {headers: {cookie}})).status, 401);
});
test('a wrong code grants no session and never echoes the code', async t => {
  const {post} = await start(t);
  const r = await post('/auth/sign-in', new URLSearchParams({name: 'Ada', code: 'WRONGSECRET', next: '//outside.invalid'}));
  assert.equal(r.status, 401);
  assert.equal(r.headers.has('set-cookie'), false);
  assert.doesNotMatch(await r.text(), /WRONGSECRET|outside.invalid/);
});

test('only an exact launcher grant enables Julix and execution is separate', () => {
  const grant = {root: '/hub', hub: 'a', files: ['one.jl']};
  const parse = (overrides: object) => grantFor(JSON.stringify({...grant, ...overrides}), '/hub', 'a');
  assert.equal(grantFor(undefined, '/hub', 'a'), undefined);
  assert.deepEqual(parse({}), {files: grant.files, execute: false});
  assert.deepEqual(parse({execute: 'full-workspace'}), {files: grant.files, execute: true});
  for (const change of [{root: '/other'}, {hub: 'b'}, {files: []}, {files: [42]}, {execute: true}, {execute: 'yes'}, {role: 'owner'}])
    assert.throws(() => parse(change));
});

test('Julix sessions and upgrades belong to their hub and are revoked together', async t => {
  const {base, origin, login, post, a, upgrades, lookup} = await start(t, undefined, true);
  const cookie = await login();
  const headers = {cookie, 'x-paperboat-session-id': 'forged', 'x-paperboat-gateway': 'forged'};
  const actual = (await (await fetch(base + '/julix/access', {headers})).json()) as Record<string, string>;
  assert.equal(actual.cookie, undefined);
  assert.equal(actual['x-paperboat-gateway'], a.julix?.token);
  assert.equal(actual.origin, 'http://127.0.0.1:' + a.julix?.port);
  const id = actual['x-paperboat-session-id'];
  assert.equal(lookup('forged'), undefined);
  assert.equal(lookup(id)?.name, 'Ada');
  const path = '/julix/socket?window=' + crypto.randomUUID();
  const upgrade = (url: string, from = origin) =>
    new Promise<void>(resolve => {
      http
        .get(url, {headers: {...headers, origin: from, connection: 'Upgrade', upgrade: 'websocket'}})
        .once('error', () => resolve())
        .once('response', res => {
          res.resume();
          resolve();
        });
    });
  await upgrade(base + path, 'https://other.invalid');
  await upgrade(origin + '/h/b' + path);
  await upgrade(base + path + '&extra=1');
  assert.equal(upgrades.length, 0);
  await upgrade(base + path);
  assert.equal(upgrades.length, 1);
  assert.equal(upgrades[0].headers['x-paperboat-session-id'], id);
  assert.equal(upgrades[0].headers['x-paperboat-gateway'], a.julix?.token);
  assert.equal(upgrades[0].headers.origin, actual.origin);
  const stream = await fetch(base + '/julix/events', {headers, signal: AbortSignal.timeout(5000)});
  await post('/auth/sign-out', new URLSearchParams(), cookie);
  await assert.rejects(stream.text(), /terminated|closed/);
  assert.equal(lookup(id), undefined);
  await upgrade(base + path);
  assert.equal(upgrades.length, 1);
  assert.equal((await fetch(base + '/julix/access', {headers})).status, 401);
});

test('hub switches and presence use one identity, the mounted apps and the same grants', async t => {
  const {base, origin, login} = await start(t, undefined, true);
  const a = await login(),
    b = await login();
  const post = async (cookie: string, app: string, path: string, window = crypto.randomUUID()) =>
    fetch(base + '/auth/workspace', {
      method: 'POST',
      headers: {cookie, origin},
      body: new URLSearchParams({app, path, window}),
    });
  assert.equal((await post('', 'julix', 'one.jl')).status, 401);
  assert.equal((await post(a, 'unknown', 'one.jl')).status, 400);
  const window = crypto.randomUUID();
  await post(a, 'malachite', 'note.md', window);
  type Result = {apps: {name: string}[]; scripts: string[]; people: {document?: string; actor: string; state: string}[]};
  const one = (await (await post(b, 'julix', 'one.jl')).json()) as Result;
  assert.deepEqual(one.apps.map(a => a.name).sort(), ['julix', 'malachite', 'simplicial']);
  assert.deepEqual(one.scripts, ['one.jl']);
  assert.equal(one.people[0].document, 'note.md');
  await post(a, 'julix', 'one.jl', window);
  await post(a, 'julix', 'one.jl');
  const two = (await (await post(b, 'julix', 'one.jl')).json()) as Result;
  assert.equal(two.people.length, 1);
  assert.equal(two.people[0].actor, one.people[0].actor);
  assert.equal(two.people[0].state, 'here');
  await post(a, 'julix', 'other.jl', window);
  assert.ok(!(await (await post(b, 'simplicial', 'a.psf')).text()).includes('other.jl'));
  await fetch(base + '/auth/sign-out', {method: 'POST', headers: {origin, cookie: a}, redirect: 'manual'});
  assert.deepEqual(((await (await post(b, 'julix', 'one.jl')).json()) as Result).people, []);
});
