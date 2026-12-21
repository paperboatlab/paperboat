import {test} from 'node:test';
import assert from 'node:assert/strict';
import http from 'node:http';
import type {AddressInfo} from 'node:net';
import {once} from 'node:events';
import {createHash, randomBytes} from 'node:crypto';
import {mkdtempSync, rmSync, writeFileSync, symlinkSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join} from 'node:path';
import {provision, runningStations, takeBindings, type PackageStation} from '../src/station.ts';
import {gateway} from '../src/gateway.ts';
import {grantFor, type Julix} from '../src/julix.ts';

async function start(t: import('node:test').TestContext, lifetime?: number, mount = false, packages: PackageStation[] = []) {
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
        if (req.url?.startsWith('/__paperboat/hub/files')) {
          res.setHeader('X-Paperboat-Server', 'test');
          res.end(
            JSON.stringify([
              {kind: 'file', path: 'one.pst'},
              {kind: 'file', path: 'two.pst'},
              {kind: 'file', path: 'unapproved.pst'},
            ]),
          );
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
  const a = {...(await make('a')), julix, packages, station: await backend()},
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
  const {base, origin, login, post, a} = await start(t);
  const cookie = await login();
  assert.deepEqual(await (await fetch(base + '/simplicial/__paperboat/stations', {headers: {cookie}})).json(), [
    {engine: 'scratchpad', port: a.station},
  ]);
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

async function stationEndpoint(t: import('node:test').TestContext, token: string) {
  const received: string[] = [];
  const sockets = new Set<import('node:stream').Duplex>();
  const server = http.createServer();
  server.on('upgrade', (req, socket) => {
    received.push(String(req.headers['x-paperboat-station-token'] ?? ''));
    if (req.headers['x-paperboat-station-token'] !== token) {
      socket.end('HTTP/1.1 403 Forbidden\r\nConnection: close\r\n\r\n');
      return;
    }
    const accept = createHash('sha1')
      .update(req.headers['sec-websocket-key']! + '258EAFA5-E914-47DA-95CA-C5AB0DC85B11')
      .digest('base64');
    sockets.add(socket);
    socket.once('close', () => sockets.delete(socket)).on('error', () => socket.destroy());
    socket.write(
      'HTTP/1.1 101 Switching Protocols\r\nConnection: Upgrade\r\nUpgrade: websocket\r\nSec-WebSocket-Accept: ' + accept + '\r\n\r\n',
    );
  });
  server.listen(0, '127.0.0.1');
  await once(server, 'listening');
  t.after(() => {
    for (const socket of sockets) socket.destroy();
    server.closeAllConnections();
    server.close();
  });
  return {port: (server.address() as AddressInfo).port, received};
}

test('operator bindings are consumed before child processes inherit the environment', () => {
  const env = {PAPERBOAT_SHARE_STATIONS: 'private configuration'} as NodeJS.ProcessEnv;
  assert.equal(takeBindings(env), 'private configuration');
  assert.equal(env.PAPERBOAT_SHARE_STATIONS, undefined);
  const legacy = {PAPERBOAT_SHARE_STATION: 'old configuration'} as NodeJS.ProcessEnv;
  assert.throws(() => takeBindings(legacy), /replaced/);
  assert.equal(legacy.PAPERBOAT_SHARE_STATION, undefined);
});

test('two approved stations stay isolated from the default scratchpad', async t => {
  const root = mkdtempSync(join(tmpdir(), 'shared-station-'));
  t.after(() => rmSync(root, {recursive: true, force: true}));
  const oneBytes = 'synthetic package one';
  const twoBytes = 'synthetic package two';
  writeFileSync(join(root, 'one.pst'), oneBytes);
  writeFileSync(join(root, 'two.pst'), twoBytes);
  writeFileSync(join(root, 'copy.pst'), oneBytes);
  symlinkSync('one.pst', join(root, 'link.pst'));
  const oneToken = randomBytes(32).toString('hex');
  const twoToken = randomBytes(32).toString('hex');
  const oneEndpoint = await stationEndpoint(t, oneToken);
  const twoEndpoint = await stationEndpoint(t, twoToken);
  const oneMetadata = {name: 'synthetic-one', version: '1.0', sha256: createHash('sha256').update(oneBytes).digest('hex')};
  const twoMetadata = {name: 'synthetic-two', version: '2.0', sha256: createHash('sha256').update(twoBytes).digest('hex')};
  const oneGrant = {root, hub: 'a', path: 'one.pst', port: oneEndpoint.port, token: oneToken, ...oneMetadata};
  const twoGrant = {root, hub: 'a', path: 'two.pst', port: twoEndpoint.port, token: twoToken, ...twoMetadata};
  for (const change of [{root: ''}, {hub: 'b'}, {path: '../one.pst'}, {path: 'link.pst'}, {sha256: ''}, {port: 0}, {token: ''}])
    await assert.rejects(provision(JSON.stringify([{...oneGrant, ...change}]), root, 'a'));
  await assert.rejects(provision(JSON.stringify([oneGrant, {...twoGrant, path: oneGrant.path, port: 65001}]), root, 'a'), /Duplicate/);
  await assert.rejects(provision(JSON.stringify([oneGrant, {...twoGrant, port: oneGrant.port}]), root, 'a'), /Duplicate/);
  await assert.rejects(provision(JSON.stringify([oneGrant, {...oneGrant, path: 'copy.pst', port: 65001}]), root, 'a'), /Duplicate/);
  await assert.rejects(provision(JSON.stringify([{...oneGrant, sha256: '0'.repeat(64)}]), root, 'a'), /changed/);
  const packages = await provision(JSON.stringify([oneGrant, twoGrant]), root, 'a');
  const {base, origin, login, post, a, upgrades} = await start(t, undefined, false, packages);
  assert.deepEqual(runningStations(a.station, packages), [
    {engine: 'scratchpad', port: a.station},
    {engine: oneMetadata.name, port: oneEndpoint.port, path: 'one.pst', version: oneMetadata.version, sha256: oneMetadata.sha256},
    {engine: twoMetadata.name, port: twoEndpoint.port, path: 'two.pst', version: twoMetadata.version, sha256: twoMetadata.sha256},
  ]);
  const cookie = await login();
  const app = base + '/simplicial';
  const list = app + '/__paperboat/hub/files?hub=a';
  assert.equal((await fetch(list)).status, 401);
  const listing = await fetch(list, {headers: {cookie}});
  assert.equal(listing.headers.get('x-paperboat-server'), 'test');
  assert.deepEqual(await listing.json(), [
    {kind: 'file', path: 'one.pst', station: oneMetadata},
    {kind: 'file', path: 'two.pst', station: twoMetadata},
    {kind: 'file', path: 'unapproved.pst'},
  ]);
  assert.equal((await fetch(app + '/__paperboat/stations')).status, 401);
  assert.deepEqual(await (await fetch(app + '/__paperboat/stations', {headers: {cookie}})).json(), [
    {engine: 'scratchpad', port: a.station},
    {engine: oneMetadata.name, port: oneEndpoint.port, path: 'one.pst', version: oneMetadata.version, sha256: oneMetadata.sha256},
    {engine: twoMetadata.name, port: twoEndpoint.port, path: 'two.pst', version: twoMetadata.version, sha256: twoMetadata.sha256},
  ]);
  assert.equal((await fetch(app + '/__paperboat/stations', {method: 'POST', headers: {cookie, origin}})).status, 405);
  const select = (query: string) =>
    fetch(app + '/__paperboat/station/start?' + query, {method: 'POST', headers: {cookie, origin, 'x-paperboat-page': '1'}});
  for (const q of ['hub=b&path=one.pst', 'hub=a&path=unapproved.pst', 'hub=a&path=one.pst&port=1', 'hub=a&name=synthetic-one'])
    assert.equal((await select(q)).status, 403);
  assert.deepEqual(await (await select('hub=a&path=one.pst')).json(), {port: oneEndpoint.port});
  assert.deepEqual(await (await select('hub=a&path=two.pst')).json(), {port: twoEndpoint.port});
  const wsOne = '/h/a/simplicial/ws/station/' + oneEndpoint.port;
  const wsTwo = '/h/a/simplicial/ws/station/' + twoEndpoint.port;
  const wsScratchpad = '/h/a/simplicial/ws/station/' + a.station;
  for (const [url, expected] of [
    [wsOne, oneEndpoint.port],
    [wsTwo, twoEndpoint.port],
    [wsScratchpad, a.station],
  ] as const) {
    const page = await fetch(app + '/?station=' + encodeURIComponent(url), {headers: {cookie}});
    assert.equal(((await page.json()) as Record<string, string>)['x-paperboat-station'], String(expected));
  }
  const connect = (url = wsOne, from = origin, session = cookie) =>
    new Promise<import('node:stream').Duplex | null>(resolve => {
      http
        .get(origin + url, {
          headers: {
            cookie: session,
            origin: from,
            upgrade: 'websocket',
            connection: 'upgrade',
            'sec-websocket-key': randomBytes(16).toString('base64'),
            'sec-websocket-version': '13',
          },
        })
        .on('upgrade', (_, socket) => resolve(socket))
        .on('response', response => {
          response.resume();
          resolve(null);
        })
        .on('error', () => resolve(null));
    });
  const connectStation = (path: string, from = origin, session = cookie) => connect(path, from, session);
  assert.equal(await connectStation(wsOne, 'https://other.invalid'), null);
  assert.equal(await connectStation(wsOne, origin, ''), null);
  assert.equal(await connectStation(wsOne + '?extra=1'), null);
  assert.equal(await connectStation('/h/a/simplicial/ws/station/1'), null);
  assert.equal(await connectStation('/h/b/simplicial/ws/station/' + oneEndpoint.port), null);
  assert.equal((await fetch(app + '/?station=' + encodeURIComponent('ws://127.0.0.1:1'), {headers: {cookie}})).status, 403);
  assert.equal(await connectStation(wsScratchpad), null);
  assert.equal(upgrades.at(-1)?.headers['x-paperboat-station-token'], a.token);
  const oneSocket = await connectStation(wsOne);
  const twoSocket = await connectStation(wsTwo);
  assert.ok(oneSocket && twoSocket);
  oneSocket.resume();
  twoSocket.resume();
  assert.deepEqual(oneEndpoint.received, [oneToken]);
  assert.deepEqual(twoEndpoint.received, [twoToken]);
  const oneClosed = once(oneSocket, 'close');
  writeFileSync(join(root, 'one.pst'), 'changed package');
  await oneClosed;
  assert.deepEqual(runningStations(a.station, packages), [
    {engine: 'scratchpad', port: a.station},
    {engine: twoMetadata.name, port: twoEndpoint.port, path: 'two.pst', version: twoMetadata.version, sha256: twoMetadata.sha256},
  ]);
  assert.deepEqual(await (await fetch(app + '/__paperboat/stations', {headers: {cookie}})).json(), [
    {engine: 'scratchpad', port: a.station},
    {engine: twoMetadata.name, port: twoEndpoint.port, path: 'two.pst', version: twoMetadata.version, sha256: twoMetadata.sha256},
  ]);
  assert.equal((await select('hub=a&path=one.pst')).status, 403);
  assert.equal((await fetch(app + '/?station=' + encodeURIComponent(wsOne), {headers: {cookie}})).status, 403);
  assert.equal(await connectStation(wsOne), null);
  const stillIsolated = await connectStation(wsTwo);
  assert.ok(stillIsolated);
  stillIsolated.resume();
  assert.deepEqual(twoEndpoint.received, [twoToken, twoToken]);
  const twoClosed = once(stillIsolated, 'close');
  a.readCode = () => 'rotated-code';
  assert.equal((await fetch(app + '/', {headers: {cookie}})).status, 401);
  await twoClosed;
  await post('/auth/sign-out', new URLSearchParams(), cookie);
});
