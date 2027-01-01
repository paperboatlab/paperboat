import {test} from 'node:test';
import assert from 'node:assert/strict';
import http from 'node:http';
import net from 'node:net';
import type {AddressInfo} from 'node:net';
import {once} from 'node:events';
import {createHash, randomBytes} from 'node:crypto';
import {setTimeout as delay} from 'node:timers/promises';
import {
  chmodSync,
  existsSync,
  mkdirSync,
  mkdtempSync,
  readFileSync,
  realpathSync,
  rmSync,
  unlinkSync,
  writeFileSync,
  symlinkSync,
} from 'node:fs';
import {tmpdir} from 'node:os';
import {join} from 'node:path';
import {provision, runningStations, takeBindings, type PackageStation} from '../src/station.ts';
import {StationLifecycle} from '../src/station-lifecycle.ts';
import {findShare, openDoor} from '@paperboatlab/collab/share';
import {gateway} from '../src/gateway.ts';
import {PeopleStore} from '../src/people.ts';
import type {Julix} from '../src/julix.ts';
import './own-ports.ts';
import {socketEnd} from './shared-hub.ts';

/** As Simplicial's servers: one answer on a connection, and no word of closing it, so what comes on it next is lost. */
function answersOnce() {
  const used = new WeakSet<object>();
  return (socket: import('node:stream').Duplex) => {
    const again = used.has(socket);
    used.add(socket);
    if (again) socket.destroy();
    return again;
  };
}

async function start(
  t: import('node:test').TestContext,
  lifetime?: number,
  mount: boolean | 'both' = false, // Julix's server, or Articula's too
  packages: PackageStation[] = [],
  stations?: StationLifecycle,
  hubFiles: () => {kind: string; path: string; station?: {name: string; version: string}}[] = () => [
    {kind: 'file', path: 'one.pst'},
    {kind: 'file', path: 'two.pst'},
    {kind: 'file', path: 'unapproved.pst'},
  ],
) {
  const host = '127.0.0.1';
  const revoked: string[] = [];
  const told: Told[] = [];
  const upgrades: http.IncomingMessage[] = [];
  async function backend() {
    const lost = answersOnce();
    const server = http
      .createServer((req, res) => {
        if (lost(req.socket)) return;
        if (req.url === '/_paperboat/revoke') {
          if (req.headers['x-paperboat-station-token']) return hear(told, req, res);
          revoked.push(String(req.headers['x-paperboat-gateway']));
          res.end();
          return;
        }
        if (req.url === '/stream' || req.url === '/cut') {
          // as the pbr service answers a HEAD of a data route: it says the trailer, and chunks that don't come
          if (req.method === 'HEAD') {
            req.socket.end('HTTP/1.1 200 OK\r\nETag: "sha256:1"\r\nTrailer: Paperboat-Hash\r\nTransfer-Encoding: chunked\r\n\r\n');
            return;
          }
          // as a pbr data route: a tag up front, the hash of what was sent after it
          res.writeHead(200, {etag: '"sha256:1"', trailer: 'Paperboat-Hash'});
          res.write('rows', () => {
            if (req.url === '/cut') return void res.destroy();
            res.addTrailers({'Paperboat-Hash': 'sha256:2'});
            res.end();
          });
          return;
        }
        if (req.url === '/events') {
          res.writeHead(200).write('hello');
          return;
        }
        if (req.url?.startsWith('/__paperboat/hub/files')) {
          res.setHeader('X-Paperboat-Server', 'test');
          res.end(JSON.stringify(hubFiles()));
          return;
        }
        res.end(JSON.stringify(req.headers));
      })
      .listen(0, host);
    server.on('upgrade', (req, socket) => {
      if (lost(socket)) return;
      upgrades.push(req);
      socket.on('error', () => socket.destroy());
      // an event stream's socket is taken, as is Simplicial's window socket, and says one text frame; the others are refused
      if (!/\/(api\/|live\/|__paperboat\/pbr\/)?events(\?|$)|^\/__paperboat\/window$/.test(req.url!))
        return void socket.end('HTTP/1.1 403 Forbidden\r\nConnection: close\r\n\r\n');
      const accept = createHash('sha1')
        .update(req.headers['sec-websocket-key'] + '258EAFA5-E914-47DA-95CA-C5AB0DC85B11')
        .digest('base64');
      socket.write(
        'HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: ' + accept + '\r\n\r\n',
      );
      socket.write(Buffer.from([0x81, 2, 0x68, 0x69]));
      socket.on('end', () => socket.end());
    });
    await once(server, 'listening');
    t.after(() => {
      server.closeAllConnections();
      server.close();
    });
    return (server.address() as AddressInfo).port;
  }
  const code = 'j'.repeat(25);
  const home = mkdtempSync(join(tmpdir(), 'share-home-'));
  t.after(() => rmSync(home, {recursive: true, force: true}));
  const make = async (id: string) => ({
    id,
    name: 'Research <Lab>',
    author: 'Mara Lind',
    token: id.repeat(32),
    ports: {malachite: await backend(), simplicial: await backend()},
    readCode: () => code,
    people: PeopleStore.open(home, id),
  });
  let lookup: Parameters<Julix['bind']>[0] = () => undefined;
  const julix: Julix | undefined = mount
    ? {
        scripts: () => ['one.jl'],
        port: await backend(),
        token: 'x'.repeat(64),
        rights: true,
        bind: fn => {
          lookup = fn;
        },
        close() {},
      }
    : undefined;
  const articula: Julix | undefined = mount === 'both' ? {...julix!, port: await backend()} : undefined;
  const a = {...(await make('a')), julix, articula, packages, stations, station: await backend()},
    b = await make('b');
  // the gateway is told its address before it listens: this holds the port, and the gateway takes it over
  const held = http.createServer().listen(0, host);
  await once(held, 'listening');
  const {port} = held.address() as AddressInfo;
  const origin = 'http://' + host + ':' + port;
  const server = gateway([a, b], origin, {lifetime}).listen(held);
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
  return {origin, base, login, post, a, revoked, told, upgrades, lookup, door: server.door('a'), here: () => server.present('a')};
}
type Told = {token: string; length: string | undefined; body: unknown};
/** A station's end of a sign-out: what it was told, and with which token. */
function hear(told: Told[], req: http.IncomingMessage, res: http.ServerResponse) {
  let body = '';
  req
    .on('data', part => {
      body += part;
    })
    .on('end', () => {
      const token = String(req.headers['x-paperboat-station-token']);
      told.push({token, length: req.headers['content-length'], body: JSON.parse(body)});
      res.end();
    });
}
const until = async (done: () => boolean) => {
  for (let i = 0; i < 100 && !done(); i++) await delay(10);
};
test('a private return link and a single authenticated identity in both apps', async t => {
  const {base, origin, login, post, a} = await start(t);
  const cookie = await login();
  assert.deepEqual(await (await fetch(base + '/simplicial/__paperboat/stations', {headers: {cookie}})).json(), [
    {engine: 'scratchpad', port: a.station},
  ]);
  const headers = {cookie, 'x-paperboat-person-id': 'forged', 'x-paperboat-person-name': 'forged', 'x-paperboat-gateway': 'wrong'};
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
test('the windows of the user who shares are one more person, who comes in by a socket of the share', async t => {
  const {base, origin, login, a, upgrades, lookup, door, here} = await start(t, undefined, 'both');
  const dir = realpathSync(mkdtempSync(join(tmpdir(), 'door-')));
  t.after(() => rmSync(dir, {recursive: true, force: true}));
  const {socket, open, close} = await openDoor({runtimeDir: dir, hub: 'a', root: dir});
  open({live: {malachite: ['md']}, ...door});
  t.after(close);
  assert.equal((await findShare(dir, dir))?.hub, 'a');
  type Answer = {status?: number; text: string};
  const ask = (path: string, method = 'POST', headers: http.OutgoingHttpHeaders = {}, body = '') =>
    new Promise<Answer>((resolve, reject) => {
      http
        .request({socketPath: socket, path, method, headers, agent: false}, res => {
          let text = '';
          res.on('data', part => (text += part)).on('end', () => resolve({status: res.statusCode, text}));
        })
        .on('error', reject)
        .end(body);
    });
  // each app hears the hub's author, whatever the request says
  const forged = {'x-paperboat-person-id': 'forged', 'x-paperboat-gateway': 'wrong', cookie: 'pb_a=1'};
  const heard = [];
  const theirs = ['/malachite/api/live/join', '/simplicial/__paperboat/hub/live?hub=a&path=one.psf', '/julix/steps'];
  for (const path of [...theirs, '/articula/live/join', '/articula/live/moved']) {
    const {status, text} = await ask(path, 'POST', forged);
    assert.equal(status, 200, path);
    heard.push(JSON.parse(text) as Record<string, string>);
  }
  for (const headers of heard) {
    assert.equal(headers['x-paperboat-person-id'], 'host');
    assert.equal(decodeURIComponent(headers['x-paperboat-person-name']), 'Mara Lind');
    assert.equal(headers['x-paperboat-session-id'], heard[0]['x-paperboat-session-id']);
    assert.equal(headers.cookie, undefined);
  }
  assert.equal(heard[0]['x-paperboat-gateway'], a.token);
  assert.equal(heard[0]['x-paperboat-base'], '/h/a/malachite');
  const session = heard[0]['x-paperboat-session-id'];
  assert.deepEqual(lookup(session), {session, actor: 'host', name: 'Mara Lind', color: 1, role: 'host', may: 'edit'});
  // the live editing and nothing else
  for (const [path, method] of [
    ['/malachite/', 'GET'],
    ['/malachite/api/note?path=one.md', 'GET'],
    ['/malachite/api/live/join', 'GET'],
    ['/malachite/api/live/../note', 'POST'],
    ['/malachite/_paperboat/revoke', 'POST'],
    ['/simplicial/__paperboat/station/start?hub=a&path=one.pst', 'POST'],
    ['/julix/', 'GET'],
    ['/articula/live/moved', 'GET'],
    ['/articula/live/access', 'GET'],
    ['/articula/live/moved/..', 'POST'],
    ['/julix/moved', 'POST'],
    ['/malachite/api/live/moved', 'POST'],
    ['/auth/session', 'GET'],
    ['/h/a/malachite/api/live/join', 'POST'],
    ['/toString/', 'POST'],
  ])
    assert.equal((await ask(path, method)).status, 404, path);
  const plug = (path: string) =>
    new Promise<void>(resolve => {
      http
        .get({socketPath: socket, path, headers: {connection: 'Upgrade', upgrade: 'websocket'}, agent: false})
        .on('error', () => resolve())
        .on('response', res => res.resume().on('end', resolve));
    });
  await plug('/simplicial/ws/station/' + a.station);
  await plug('/malachite/api/live/join');
  assert.equal(upgrades.length, 0);
  await plug('/malachite/api/live/socket?window=page1234');
  await plug('/julix/socket?window=' + crypto.randomUUID());
  assert.deepEqual(
    upgrades.map(u => [u.url?.split('?')[0], u.headers['x-paperboat-session-id']]),
    [
      ['/api/live/socket', session],
      ['/socket', session],
    ],
  );
  // and in the list of people, as they are in it
  const cookie = await login();
  type Listed = {people: {actor: string; name: string; document?: string; color: number}[]};
  const form = {'content-type': 'application/x-www-form-urlencoded'};
  const where = (path: string) => new URLSearchParams({app: 'malachite', path, window: crypto.randomUUID()});
  const guest = async () =>
    (await (await fetch(base + '/auth/workspace', {method: 'POST', headers: {cookie, origin}, body: where('guest.md')})).json()) as Listed;
  assert.equal(here(), 0);
  assert.deepEqual((await guest()).people, []);
  assert.equal(here(), 1); // the guest, and only others are counted
  const mine = JSON.parse((await ask('/auth/workspace', 'POST', form, String(where('mine.md')))).text) as Listed;
  assert.equal(here(), 1);
  assert.deepEqual(
    mine.people.map(p => [p.name, p.document]),
    [['Ada', 'guest.md']],
  );
  const [me, ...more] = (await guest()).people;
  assert.deepEqual([me.actor, me.name, me.document, me.color, more], ['host', 'Mara Lind', 'mine.md', 1, []]);
  assert.equal(mine.people[0].color, 2);
  // a new code signs the guests out, not them; and no guest is them
  const headers = {cookie, 'x-paperboat-person-id': 'host', 'x-paperboat-session-id': session};
  const seen = (await (await fetch(base + '/malachite/', {headers})).json()) as Record<string, string>;
  assert.notEqual(seen['x-paperboat-person-id'], 'host');
  a.readCode = () => 't'.repeat(25);
  assert.equal((await fetch(base + '/malachite/', {headers})).status, 401);
  assert.equal((await fetch(origin + '/h/a/malachite/api/live/join', {method: 'POST', headers: {origin}})).status, 401);
  assert.equal((await ask('/malachite/api/live/join')).status, 200);
});
test('rotation closes active streams and notifies both backends', async t => {
  const {base, a, login, revoked, told} = await start(t);
  const cookie = await login();
  const stream = await fetch(base + '/malachite/events', {headers: {cookie}, signal: AbortSignal.timeout(5000)});
  a.readCode = () => 't'.repeat(25);
  assert.equal((await fetch(base + '/simplicial/', {headers: {cookie}})).status, 401);
  await assert.rejects(stream.text(), /terminated|closed/);
  for (let i = 0; i < 50 && revoked.length !== 2; i++) await new Promise(r => setTimeout(r, 10));
  assert.deepEqual(revoked, [a.token, a.token]);
  await until(() => told.length > 0);
  assert.deepEqual(
    told.map(x => x.token),
    [a.token],
  );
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

test('each event stream of an app goes over a socket, with what its request carries, and ends with the sign-in', async t => {
  const {base, origin, login, post, a, upgrades, door} = await start(t, undefined, 'both');
  const cookie = await login();
  const window = crypto.randomUUID();
  type Plug = {socket?: import('node:stream').Duplex; said?: Buffer};
  const upgrade = (url: string, headers: http.OutgoingHttpHeaders = {cookie, origin}) =>
    new Promise<Plug>(resolve => {
      http
        .get(url, {
          headers: {
            ...headers,
            connection: 'Upgrade',
            upgrade: 'websocket',
            'sec-websocket-key': 'dGhlIHNhbXBsZSBub25jZQ==',
            'sec-websocket-version': '13',
          },
          agent: false,
        })
        .once('error', () => resolve({}))
        .once('response', res => {
          res.resume();
          resolve({});
        })
        .once('upgrade', (_res, socket, head) => {
          socket.on('error', () => socket.destroy());
          if (head.length) resolve({socket, said: head});
          else socket.once('data', said => resolve({socket, said}));
        });
    });
  const carried = (headers: Record<string, unknown>) =>
    Object.fromEntries(Object.entries(headers).filter(([name]) => name === 'origin' || name.startsWith('x-paperboat-')));
  const open: import('node:stream').Duplex[] = [];
  for (const [app, path, port] of [
    ['malachite', '/events?window=' + window, a.ports.malachite],
    ['malachite', '/__paperboat/pbr/events?dir=runs&last-event-id=7', a.ports.malachite],
    ['simplicial', '/__paperboat/pbr/events?path=a.pbr', a.ports.simplicial],
    ['julix', '/events?window=' + window + '&actor=someone', a.julix!.port],
    ['julix', '/api/events?actor=someone', a.julix!.port],
    ['julix', '/__paperboat/pbr/events?dir=runs', a.julix!.port],
    ['articula', '/live/events?window=' + window, a.articula!.port],
    ['articula', '/__paperboat/pbr/events?dir=runs', a.articula!.port],
  ] as const) {
    const {socket, said} = await upgrade(base + '/' + app + path);
    assert.deepEqual(said, Buffer.from([0x81, 2, 0x68, 0x69]), app + path);
    open.push(socket!);
    const got = upgrades.at(-1)!;
    assert.equal(got.url, path);
    assert.equal(got.headers.host, '127.0.0.1:' + port, app + path);
    assert.equal(got.headers.cookie, undefined);
    // as a request of the page's to the same app is told
    const asked = (await (await fetch(base + '/' + app + '/as-asked', {headers: {cookie}})).json()) as Record<string, string>;
    assert.deepEqual(carried(got.headers), carried(asked), app + path);
  }
  // nothing else, nobody else and from nowhere else
  const taken = upgrades.length;
  for (const path of [
    '/julix/api/other',
    '/julix/events/more',
    '/malachite/api/events',
    '/malachite/api/live/events',
    '/simplicial/events',
    // a guest's window is counted by no server: closing one ends nothing in a shared hub
    '/simplicial/__paperboat/window',
    '/articula/events',
    '/malachite/__paperboat/pbr/head',
    '/launcher/events',
  ])
    await upgrade(base + path);
  await upgrade(base + '/julix/events', {cookie, origin: 'https://other.invalid'});
  await upgrade(base + '/julix/events', {origin});
  await upgrade(origin + '/h/b/julix/events');
  assert.equal(upgrades.length, taken);
  // the windows of the user who shares have theirs by the share's own socket
  const dir = realpathSync(mkdtempSync(join(tmpdir(), 'door-')));
  t.after(() => rmSync(dir, {recursive: true, force: true}));
  const shared = await openDoor({runtimeDir: dir, hub: 'a', root: dir});
  shared.open({live: {malachite: ['md']}, ...door});
  t.after(shared.close);
  for (const path of ['/malachite/events?window=' + window, '/julix/events?window=' + window, '/articula/live/events?window=' + window]) {
    await new Promise<void>(resolve => {
      http
        .get({socketPath: shared.socket, path, headers: {connection: 'Upgrade', upgrade: 'websocket'}, agent: false})
        .once('error', () => resolve())
        .once('response', res => res.resume().on('end', resolve))
        .once('upgrade', (_res, socket) => {
          socket.on('error', () => socket.destroy()).destroy();
          resolve();
        });
    });
    assert.equal(upgrades.at(-1)!.headers['x-paperboat-person-id'], 'host', path);
  }
  assert.equal(upgrades.length, taken + 3);
  // signed out: the streams end
  const ended = open.map(socket => once(socket.resume(), 'close'));
  await post('/auth/sign-out', new URLSearchParams(), cookie);
  await Promise.all(ended);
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
  const heard: http.IncomingHttpHeaders[] = [];
  const told: Told[] = [];
  const sockets = new Set<import('node:stream').Duplex>();
  const lost = answersOnce();
  const server = http.createServer((req, res) => {
    if (lost(req.socket)) return;
    if (req.url === '/_paperboat/revoke') return hear(told, req, res);
    res.writeHead(404).end();
  });
  server.on('upgrade', (req, socket) => {
    if (lost(socket)) return;
    received.push(String(req.headers['x-paperboat-station-token'] ?? ''));
    heard.push(req.headers);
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
  return {port: (server.address() as AddressInfo).port, received, heard, told};
}

function closeWebSocket(socket: import('node:stream').Duplex) {
  const closed = once(socket, 'close');
  const mask = randomBytes(4);
  const frame = Buffer.alloc(8);
  frame[0] = 0x88;
  frame[1] = 0x82;
  mask.copy(frame, 2);
  frame[6] = 0x03 ^ mask[0]!;
  frame[7] = 0xe8 ^ mask[1]!;
  socket.write(frame);
  return closed;
}

const testCrcTable = (() => {
  const table = new Uint32Array(256);
  for (let i = 0; i < table.length; i++) {
    let crc = i;
    for (let bit = 0; bit < 8; bit++) crc = crc & 1 ? 0xedb88320 ^ (crc >>> 1) : crc >>> 1;
    table[i] = crc >>> 0;
  }
  return table;
})();

function testCrc(data: Buffer) {
  let crc = 0xffffffff;
  for (const byte of data) crc = (testCrcTable[(crc ^ byte) & 0xff] ?? 0) ^ (crc >>> 8);
  return (crc ^ 0xffffffff) >>> 0;
}

function zip(entries: Record<string, Buffer>) {
  const local: Buffer[] = [];
  const central: Buffer[] = [];
  let offset = 0;
  for (const [name, data] of Object.entries(entries)) {
    const fileName = Buffer.from(name);
    const crc = testCrc(data);
    const header = Buffer.alloc(30);
    header.writeUInt32LE(0x04034b50, 0);
    header.writeUInt16LE(20, 4);
    header.writeUInt16LE(0, 6);
    header.writeUInt16LE(0, 8);
    header.writeUInt32LE(crc, 14);
    header.writeUInt32LE(data.length, 18);
    header.writeUInt32LE(data.length, 22);
    header.writeUInt16LE(fileName.length, 26);
    local.push(header, fileName, data);
    const item = Buffer.alloc(46);
    item.writeUInt32LE(0x02014b50, 0);
    item.writeUInt16LE(0x0314, 4);
    item.writeUInt16LE(20, 6);
    item.writeUInt16LE(0, 8);
    item.writeUInt16LE(0, 10);
    item.writeUInt32LE(crc, 16);
    item.writeUInt32LE(data.length, 20);
    item.writeUInt32LE(data.length, 24);
    item.writeUInt16LE(fileName.length, 28);
    item.writeUInt32LE(0x81a40000, 38);
    item.writeUInt32LE(offset, 42);
    central.push(item, fileName);
    offset += header.length + fileName.length + data.length;
  }
  const directory = Buffer.concat(central);
  const end = Buffer.alloc(22);
  end.writeUInt32LE(0x06054b50, 0);
  end.writeUInt16LE(Object.keys(entries).length, 8);
  end.writeUInt16LE(Object.keys(entries).length, 10);
  end.writeUInt32LE(directory.length, 12);
  end.writeUInt32LE(offset, 16);
  return Buffer.concat([...local, directory, end]);
}

function makePst(root: string, file: string, name: string, version: string, failReader = false, withWasm = true, delayReaderMs = 0) {
  const module = Buffer.from([0, 97, 115, 109, 1, 0, 0, 0]);
  const metadata: Record<string, unknown> = {name, version, testFail: failReader, testHasWasm: withWasm, testDelayMs: delayReaderMs};
  if (withWasm) metadata.module = {path: 'station.wasm', sha256: createHash('sha256').update(module).digest('hex'), abi: 2};
  const packageJson = Buffer.from(JSON.stringify(metadata));
  const manifest = Buffer.from(
    `[station]\nname = ${JSON.stringify(name)}\nversion = ${JSON.stringify(version)}\ndescriptor = "descriptor.toml"\n`,
  );
  const archive = join(root, ...file.split('/'));
  mkdirSync(join(archive, '..'), {recursive: true});
  const entries: Record<string, Buffer> = {
    'PACKAGE.json': packageJson,
    'station.toml': manifest,
    'descriptor.toml': Buffer.from('[station]\n'),
  };
  if (withWasm) entries['station.wasm'] = module;
  writeFileSync(archive, zip(entries));
  return {archive, sha256: createHash('sha256').update(readFileSync(archive)).digest('hex')};
}

function fakeRuntime(home: string, log: string) {
  const app = join(home, 'apps', 'simplicial');
  const engine = join(app, 'bin', 'simplicial-engine');
  const station = join(home, 'bin', 'paperboat-station');
  const signalLog = log + '.signals';
  const readerLog = log + '.readers';
  const envLog = log + '.env';
  const shareHome = join(home, 'cache', 'shares', 'one');
  mkdirSync(join(app, 'bin'), {recursive: true});
  mkdirSync(join(home, 'bin'), {recursive: true});
  writeFileSync(
    engine,
    `#!/usr/bin/env node
const fs = require('node:fs');
if (process.env.PAPERBOAT_STATION_TOKEN) process.exit(3);
const args = process.argv.slice(2);
const archive = args[1];
const destination = args[args.indexOf('--dir') + 1];
const bytes = fs.readFileSync(archive);
const nameAt = bytes.indexOf(Buffer.from('PACKAGE.json'));
if (nameAt < 30) process.exit(2);
const extra = bytes.readUInt16LE(nameAt - 2);
const size = bytes.readUInt32LE(nameAt - 12);
const nameBytes = Buffer.from('PACKAGE.json');
const metadata = JSON.parse(bytes.subarray(nameAt + nameBytes.length + extra, nameAt + nameBytes.length + extra + size).toString('utf8'));
if (metadata.testFail) process.exit(1);
fs.appendFileSync(${JSON.stringify(readerLog)}, metadata.name + '\\n');
const unpack = () => {
  fs.mkdirSync(destination, {recursive: true});
  if (metadata.testHasWasm) fs.writeFileSync(destination + '/station.wasm', Buffer.from([0, 97, 115, 109, 1, 0, 0, 0]));
  fs.writeFileSync(destination + '/descriptor.toml', '[station]\\n');
  fs.writeFileSync(destination + '/station.toml', '[station]\\nname = ' + JSON.stringify(metadata.name) + '\\nversion = ' + JSON.stringify(metadata.version) + '\\ndescriptor = "descriptor.toml"\\n');
  process.stdout.write(JSON.stringify({event: 'result', ok: true, name: metadata.name, version: metadata.version}) + '\\n');
};
if (metadata.testDelayMs) setTimeout(unpack, metadata.testDelayMs);
else unpack();
`,
  );
  writeFileSync(
    station,
    `#!/usr/bin/env node\nconst http=require('node:http');const crypto=require('node:crypto');const fs=require('node:fs');const args=process.argv.slice(2);const port=Number(args[args.indexOf('--port')+1]);const token=process.env.PAPERBOAT_STATION_TOKEN;fs.appendFileSync(${JSON.stringify(envLog)},JSON.stringify(process.env)+'\\n');fs.appendFileSync(${JSON.stringify(log)},String(process.pid)+'\\n');process.on('SIGTERM',()=>{fs.appendFileSync(${JSON.stringify(signalLog)},String(process.pid)+'\\n');setTimeout(()=>process.exit(0),100);});const server=http.createServer((req,res)=>{if(!token||req.headers['x-paperboat-station-token']!==token){res.writeHead(403).end();return;}if(req.url?.startsWith('/crash')){res.end();process.exit(1);return;}res.writeHead(200,{'content-type':req.url==='/paperboat/station.js'?'text/javascript':'application/json'}).end(req.url==='/paperboat/station.js'?'export default {};':JSON.stringify(req.headers));});server.on('upgrade',(req,socket)=>{if(!token||req.headers['x-paperboat-station-token']!==token){socket.end('HTTP/1.1 403 Forbidden\\r\\nConnection: close\\r\\n\\r\\n');return;}const accept=crypto.createHash('sha1').update(req.headers['sec-websocket-key']+'258EAFA5-E914-47DA-95CA-C5AB0DC85B11').digest('base64');socket.on('error',()=>socket.destroy());socket.on('data',data=>{if((data[0]&15)===8)socket.end(Buffer.from([0x88,0x02,0x03,0xe8]));});socket.write('HTTP/1.1 101 Switching Protocols\\r\\nConnection: Upgrade\\r\\nUpgrade: websocket\\r\\nSec-WebSocket-Accept: '+accept+'\\r\\n\\r\\n');});server.listen(port,'127.0.0.1');\n`,
  );
  chmodSync(engine, 0o755);
  chmodSync(station, 0o755);
  return {app, engine, station, signalLog, readerLog, envLog, shareHome};
}

test('operator bindings are consumed before child processes inherit the environment', () => {
  const env = {PAPERBOAT_SHARE_STATIONS: 'private configuration'} as NodeJS.ProcessEnv;
  assert.equal(takeBindings(env), 'private configuration');
  assert.equal(env.PAPERBOAT_SHARE_STATIONS, undefined);
});

test('a station hears who opens its socket, and is told when they sign out, however the socket ended', async t => {
  const root = realpathSync(mkdtempSync(join(tmpdir(), 'shared-station-')));
  t.after(() => rmSync(root, {recursive: true, force: true}));
  writeFileSync(join(root, 'one.pst'), 'synthetic package');
  const token = randomBytes(32).toString('hex');
  const endpoint = await stationEndpoint(t, token);
  const metadata = {name: 'synthetic-one', version: '1.0', sha256: createHash('sha256').update('synthetic package').digest('hex')};
  const grant = {root, hub: 'a', path: 'one.pst', port: endpoint.port, token, ...metadata};
  const packages = await provision(JSON.stringify([grant]), root, 'a');
  const {base, origin, post, a, upgrades, told} = await start(t, undefined, false, packages);
  const name = 'Zoë 李';
  const signedIn = await post('/auth/sign-in', new URLSearchParams({name, code: a.readCode()!}));
  const cookie = signedIn.headers.get('set-cookie')!.split(';')[0];
  const forged = {'x-paperboat-session-id': 'forged', 'x-paperboat-person-name': 'forged', 'x-paperboat-station-token': 'forged'};
  const connect = (port: number) =>
    new Promise<void>(resolve => {
      const headers = {...forged, cookie, origin, upgrade: 'websocket', connection: 'upgrade'};
      const key = {'sec-websocket-key': randomBytes(16).toString('base64'), 'sec-websocket-version': '13'};
      http
        .get(base + '/simplicial/ws/station/' + port, {headers: {...headers, ...key}})
        .on('upgrade', (_, socket) => {
          socket.destroy(); // a lost network: the station isn't told anything by this
          resolve();
        })
        .on('response', response => {
          response.resume();
          resolve();
        })
        .on('error', () => resolve());
    });
  await connect(a.station);
  await connect(endpoint.port);
  const [scratchpad] = upgrades,
    [packaged] = endpoint.heard;
  const id = String(scratchpad.headers['x-paperboat-session-id']);
  assert.match(id, /^[a-f0-9]{64}$/);
  for (const headers of [scratchpad.headers, packaged]) {
    assert.equal(headers['x-paperboat-session-id'], id);
    assert.equal(decodeURIComponent(String(headers['x-paperboat-person-name'])), name);
    assert.equal(headers['x-paperboat-person-color'], '2');
    assert.equal(headers.cookie, undefined);
  }
  assert.equal(scratchpad.headers['x-paperboat-station-token'], a.token);
  assert.equal(packaged['x-paperboat-station-token'], token);
  assert.equal(told.length + endpoint.told.length, 0);
  await post('/auth/sign-out', new URLSearchParams(), cookie);
  await until(() => told.length > 0 && endpoint.told.length > 0);
  // the body's length is said: a station's server reads no chunked body
  const said = {length: String(JSON.stringify({sessionId: id}).length), body: {sessionId: id}};
  assert.deepEqual(told, [{token: a.token, ...said}]);
  assert.deepEqual(endpoint.told, [{token, ...said}]);
});

// Node keeps a connection for the next request unless told not to, and Simplicial's servers close each after one answer
test('each request, socket and sign-out has a connection of its own to the servers', async t => {
  const {base, origin, post, login, a, revoked, told, upgrades} = await start(t);
  const cookie = await login();
  for (let i = 0; i < 3; i++) assert.equal((await fetch(base + '/simplicial/', {headers: {cookie}})).status, 200);
  await post('/auth/sign-out', new URLSearchParams(), cookie);
  await until(() => revoked.length === 2 && told.length === 1);
  assert.deepEqual([revoked.length, told.length], [2, 1], 'both apps and the station hear of the sign-out');
  const again = await login();
  await new Promise<void>(resolve => {
    const headers = {cookie: again, origin, upgrade: 'websocket', connection: 'upgrade'};
    http
      .get(base + '/simplicial/ws/station/' + a.station, {headers})
      .on('response', response => resolve(void response.resume()))
      .on('upgrade', (_, socket) => resolve(void socket.destroy()))
      .on('error', () => resolve());
  });
  assert.equal(upgrades.length, 1, 'the station gets the socket');
});

test('two approved stations stay isolated from the default scratchpad', async t => {
  const root = realpathSync(mkdtempSync(join(tmpdir(), 'shared-station-')));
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
  assert.deepEqual(await socketEnd(origin + wsOne, {origin}), [4401, '{}']);
  assert.equal(await connectStation(wsOne + '?extra=1'), null);
  assert.equal(await connectStation('/h/a/simplicial/ws/station/1'), null);
  assert.deepEqual(await socketEnd(origin + '/h/b/simplicial/ws/station/' + oneEndpoint.port, {origin, cookie}), [4401, '{}']);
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

test('visible station packages start with protected hosts under aliased TMPDIR and retire on invalidation', async t => {
  const root = realpathSync(mkdtempSync(join(tmpdir(), 'shared-discovery-')));
  const home = mkdtempSync(join(tmpdir(), 'shared-station-home-'));
  const log = join(home, 'station-starts.txt');
  const runtime = fakeRuntime(home, log);
  makePst(root, 'one.pst', 'one', '1.0');
  makePst(root, 'two.pst', 'two', '1.0');
  makePst(root, 'native.pst', 'native', '1.0', false, false);
  const previousTmp = process.env.TMPDIR;
  const tempAlias = join(root, 'tmp-alias');
  symlinkSync(tmpdir(), tempAlias);
  process.env.TMPDIR = tempAlias;
  let hubRows: {kind: string; path: string; station?: {name: string; version: string}}[] = [
    {kind: 'file', path: 'one.pst', station: {name: 'one', version: '1.0'}},
    {kind: 'file', path: 'two.pst', station: {name: 'two', version: '1.0'}},
    {kind: 'file', path: 'native.pst', station: {name: 'native', version: '1.0'}},
    {kind: 'file', path: 'unapproved.pst'},
  ];
  for (let i = 0; i < 65; i++) {
    const name = `station-${i}`;
    makePst(root, `${name}.pst`, name, '1.0');
    hubRows.push({kind: 'file', path: `${name}.pst`, station: {name, version: '1.0'}});
  }
  const setStation = (path: string, name: string, version: string) => {
    hubRows = hubRows.map(row => (row.path === path ? {kind: 'file', path, station: {name, version}} : row));
  };
  const clearStation = (path: string) => {
    hubRows = hubRows.map(row => (row.path === path ? {kind: 'file', path} : row));
  };
  const stations = new StationLifecycle(root, runtime.engine, runtime.station, runtime.app, runtime.shareHome);
  t.after(async () => {
    await stations.close();
    if (previousTmp === undefined) delete process.env.TMPDIR;
    else process.env.TMPDIR = previousTmp;
    rmSync(root, {recursive: true, force: true});
    rmSync(home, {recursive: true, force: true});
  });
  const {origin, base, login, a} = await start(t, undefined, false, [], stations, () => hubRows);
  const app = base + '/simplicial';
  const firstUser = await login();
  const secondUser = await login();
  const files = async (cookie: string) =>
    (await fetch(app + '/__paperboat/hub/files', {headers: {cookie}})).json() as Promise<
      {kind: string; path: string; station?: {name: string; version: string; sha256: string}}[]
    >;
  const select = (cookie: string, path: string, sha256: string) =>
    fetch(app + '/__paperboat/station/start?' + new URLSearchParams({hub: 'a', path, sha256}), {
      method: 'POST',
      headers: {cookie, origin, 'x-paperboat-page': '1'},
    });
  const rows = await files(firstUser);
  const peerRows = await files(secondUser);
  const one = rows.find(row => row.path === 'one.pst')?.station;
  const two = rows.find(row => row.path === 'two.pst')?.station;
  assert.ok(one && two);
  assert.deepEqual(peerRows.find(row => row.path === 'one.pst')?.station, one);
  assert.equal(rows.find(row => row.path === 'unapproved.pst')?.station, undefined);
  assert.equal(rows.filter(row => row.path.startsWith('station-') && row.station).length, 65);
  assert.deepEqual(await (await fetch(app + '/__paperboat/stations', {headers: {cookie: firstUser}})).json(), [
    {engine: 'scratchpad', port: a.station},
  ]);
  assert.equal((await select(firstUser, 'unapproved.pst', '0'.repeat(64))).status, 403);
  assert.equal((await select(firstUser, '../one.pst', one.sha256)).status, 403);
  const native = rows.find(row => row.path === 'native.pst')?.station;
  assert.ok(native);
  assert.equal((await select(firstUser, 'native.pst', native.sha256)).status, 422);
  assert.equal(existsSync(log), false);

  const [oneFirst, onePeer] = await Promise.all([select(firstUser, 'one.pst', one.sha256), select(secondUser, 'one.pst', one.sha256)]);
  assert.equal(oneFirst.status, 200);
  assert.equal(onePeer.status, 200);
  const firstBinding = (await oneFirst.json()) as {port: number; token?: string};
  const onePort = firstBinding.port;
  assert.deepEqual(firstBinding, {port: onePort});
  assert.deepEqual(await onePeer.json(), {port: onePort});
  const twoStarted = await select(secondUser, 'two.pst', two.sha256);
  assert.equal(twoStarted.status, 200);
  const twoPort = ((await twoStarted.json()) as {port: number}).port;
  assert.notEqual(twoPort, onePort);
  assert.equal(readFileSync(log, 'utf8').trim().split('\n').length, 2);
  // a host keeps its runs in the share's folder, and gets nothing else of the gateway's environment
  for (const line of readFileSync(runtime.envLog, 'utf8').trim().split('\n')) {
    const env = JSON.parse(line) as NodeJS.ProcessEnv;
    assert.equal(env.PAPERBOAT_HOME, runtime.shareHome);
    assert.equal(env.PAPERBOAT_STATION_ROOT, root); // told the shared hub
    assert.equal(env.HOME, undefined);
    assert.equal(env.TMPDIR, undefined);
  }
  const active = (await (await fetch(app + '/__paperboat/stations', {headers: {cookie: secondUser}})).json()) as {
    path?: string;
    port: number;
    token?: string;
  }[];
  assert.deepEqual(
    active.map(station => station.port),
    [a.station, onePort, twoPort],
  );
  assert.ok(active.every(station => station.token === undefined));

  const stationUrl = (port: number) => '/h/a/simplicial/ws/station/' + port;
  const connect = (port: number, cookie: string) =>
    new Promise<import('node:stream').Duplex | null>(resolve => {
      http
        .get(origin + stationUrl(port), {
          headers: {
            cookie,
            origin,
            upgrade: 'websocket',
            connection: 'upgrade',
            'sec-websocket-key': randomBytes(16).toString('base64'),
            'sec-websocket-version': '13',
          },
        })
        .once('upgrade', (_, socket) => resolve(socket))
        .once('response', response => {
          response.resume();
          resolve(null);
        })
        .once('error', () => resolve(null));
    });
  const oneSocket = await connect(onePort, firstUser);
  const onePeerSocket = await connect(onePort, secondUser);
  assert.ok(oneSocket && onePeerSocket);
  oneSocket.resume();
  onePeerSocket.resume();
  const firstClosed = once(oneSocket, 'close');
  await fetch(base + '/auth/sign-out', {method: 'POST', headers: {cookie: firstUser, origin}, redirect: 'manual'});
  await firstClosed;
  assert.equal(onePeerSocket.destroyed, false);

  const replacement = makePst(root, 'one.pst', 'one', '2.0');
  setStation('one.pst', 'one', '2.0');
  const peerClosed = once(onePeerSocket, 'close');
  assert.equal((await select(secondUser, 'one.pst', one.sha256)).status, 409);
  const replacementRows = await files(secondUser);
  const replacementMeta = replacementRows.find(row => row.path === 'one.pst')?.station;
  assert.ok(replacementMeta);
  assert.equal(replacementMeta.sha256, replacement.sha256);
  await peerClosed;
  const newOne = await select(secondUser, 'one.pst', replacementMeta.sha256);
  assert.equal(newOne.status, 200);
  await newOne.json();
  assert.equal(readFileSync(log, 'utf8').trim().split('\n').length, 3);

  const invalid = makePst(root, 'one.pst', 'one', '3.0', true);
  setStation('one.pst', 'one', '3.0');
  const invalidRows = await files(secondUser);
  assert.equal(invalidRows.find(row => row.path === 'one.pst')?.station?.sha256, invalid.sha256);
  assert.equal((await select(secondUser, 'one.pst', invalid.sha256)).status, 422);
  assert.equal(
    ((await (await fetch(app + '/__paperboat/stations', {headers: {cookie: secondUser}})).json()) as {path?: string}[]).some(
      station => station.path === 'one.pst',
    ),
    false,
  );

  const availableEngine = readFileSync(runtime.engine, 'utf8');
  const unavailable = makePst(root, 'one.pst', 'one', '4.0');
  setStation('one.pst', 'one', '4.0');
  const unavailableRows = await files(secondUser);
  assert.equal(unavailableRows.find(row => row.path === 'one.pst')?.station?.sha256, unavailable.sha256);
  unlinkSync(runtime.engine);
  assert.equal((await select(secondUser, 'one.pst', unavailable.sha256)).status, 503);
  writeFileSync(runtime.engine, availableEngine);
  chmodSync(runtime.engine, 0o755);
  const available = await select(secondUser, 'one.pst', unavailable.sha256);
  assert.equal(available.status, 200);
  await available.json();
  assert.equal(readFileSync(log, 'utf8').trim().split('\n').length, 4);

  const crashedPid = Number(readFileSync(log, 'utf8').trim().split('\n').at(-1));
  process.kill(crashedPid, 'SIGKILL');
  for (let attempt = 0; attempt < 100 && stations.activeStations().some(station => station.path === 'one.pst'); attempt++) await delay(10);
  const restarted = await select(secondUser, 'one.pst', unavailable.sha256);
  assert.equal(restarted.status, 200);
  assert.equal(readFileSync(log, 'utf8').trim().split('\n').length, 5);

  const twoSocket = await connect(twoPort, secondUser);
  assert.ok(twoSocket);
  twoSocket.resume();
  const twoClosed = once(twoSocket, 'close');
  unlinkSync(join(root, 'two.pst'));
  const removedRows = await files(secondUser);
  assert.equal(removedRows.find(row => row.path === 'two.pst')?.station, undefined);
  await twoClosed;
  const afterRemoval = (await (await fetch(app + '/__paperboat/stations', {headers: {cookie: secondUser}})).json()) as {
    engine: string;
    path?: string;
    port: number;
  }[];
  assert.ok(afterRemoval.some(station => station.engine === 'scratchpad' && station.port === a.station));
  assert.equal(
    afterRemoval.some(station => station.path === 'two.pst'),
    false,
  );

  const oneAfterCrash = (await files(secondUser)).find(row => row.path === 'one.pst')?.station;
  assert.ok(oneAfterCrash);
  const oneActive = (await (await fetch(app + '/__paperboat/stations', {headers: {cookie: secondUser}})).json()) as {
    path?: string;
    port: number;
  }[];
  const livePort = oneActive.find(station => station.path === 'one.pst')?.port;
  assert.ok(livePort);
  const partialSocket = await connect(livePort, secondUser);
  assert.ok(partialSocket);
  partialSocket.resume();
  const partialClosed = once(partialSocket, 'close');
  writeFileSync(join(root, 'one.pst'), 'partial station export');
  clearStation('one.pst');
  const partialRows = await files(secondUser);
  assert.equal(partialRows.find(row => row.path === 'one.pst')?.station, undefined);
  await partialClosed;
  const afterPartial = (await (await fetch(app + '/__paperboat/stations', {headers: {cookie: secondUser}})).json()) as {
    path?: string;
  }[];
  assert.equal(
    afterPartial.some(station => station.path === 'one.pst'),
    false,
  );

  await stations.close();
  assert.deepEqual(await (await fetch(app + '/__paperboat/stations', {headers: {cookie: secondUser}})).json(), [
    {engine: 'scratchpad', port: a.station},
  ]);
});

test('two stations that start at once get a port each, also where a port let go is given out again at once', async t => {
  const root = realpathSync(mkdtempSync(join(tmpdir(), 'shared-ports-')));
  const home = mkdtempSync(join(tmpdir(), 'shared-ports-home-'));
  const runtime = fakeRuntime(home, join(home, 'station-starts.txt'));
  const stations = new StationLifecycle(root, runtime.engine, runtime.station, runtime.app, runtime.shareHome);
  t.after(async () => {
    await stations.close();
    rmSync(root, {recursive: true, force: true});
    rmSync(home, {recursive: true, force: true});
  });
  const rows = ['one', 'two'].map(name => {
    makePst(root, `${name}.pst`, name, '1.0');
    return {kind: 'file', path: `${name}.pst`, station: {name, version: '1.0'}};
  });
  // no station takes its port before both have looked for one
  const looked = join(home, 'looked');
  const wait = `while (!require('node:fs').existsSync(${JSON.stringify(looked)})) Atomics.wait(new Int32Array(new SharedArrayBuffer(4)), 0, 0, 10);`;
  writeFileSync(runtime.station, readFileSync(runtime.station, 'utf8').replace('\n', '\n' + wait + '\n'));
  // the system gives the second one who asks the port the first one let go
  const {listen} = net.Server.prototype as {listen: (...how: unknown[]) => net.Server};
  let asked = 0,
    port = 0,
    letGo: Promise<unknown>;
  t.mock.method(net.Server.prototype, 'listen', function (this: net.Server, ...how: unknown[]) {
    if (++asked === 1) {
      this.once('listening', () => (port = (this.address() as AddressInfo).port));
      letGo = once(this, 'close');
    } else if (asked === 2) {
      this.once('close', () => writeFileSync(looked, ''));
      void letGo.then(() => listen.call(this, port, '127.0.0.1'));
      return this;
    }
    return listen.apply(this, how);
  });
  const found = await stations.discover(rows);
  const [one, two] = await Promise.all([...found].map(([path, {sha256}]) => stations.start(path, sha256)));
  assert.notEqual(one.port, two.port);
});

test('a full hub protects connected stations and coalesces starts while reclaiming one idle host', async t => {
  const root = realpathSync(mkdtempSync(join(tmpdir(), 'shared-capacity-')));
  const home = mkdtempSync(join(tmpdir(), 'shared-capacity-home-'));
  const log = join(home, 'station-starts.txt');
  const runtime = fakeRuntime(home, log);
  const hubRows = Array.from({length: 10}, (_, i) => {
    const name = `station-${i}`;
    makePst(root, `${name}.pst`, name, '1.0', false, true, i < 2 ? 400 : 0);
    return {kind: 'file', path: `${name}.pst`, station: {name, version: '1.0'}};
  });
  const stations = new StationLifecycle(root, runtime.engine, runtime.station, runtime.app, runtime.shareHome);
  t.after(async () => {
    await stations.close();
    rmSync(root, {recursive: true, force: true});
    rmSync(home, {recursive: true, force: true});
  });
  const {origin, base, login, a} = await start(t, undefined, false, [], stations, () => hubRows);
  const app = base + '/simplicial';
  const firstUser = await login();
  const secondUser = await login();
  const files = async (cookie: string) =>
    (await fetch(app + '/__paperboat/hub/files', {headers: {cookie}})).json() as Promise<
      {kind: string; path: string; station?: {name: string; version: string; sha256: string}}[]
    >;
  const rows = await files(firstUser);
  await files(secondUser);
  assert.equal(rows.filter(row => row.station).length, 10);
  const metadata = (path: string) => {
    const station = rows.find(row => row.path === path)?.station;
    assert.ok(station);
    return station;
  };
  const select = (cookie: string, path: string) =>
    fetch(app + '/__paperboat/station/start?' + new URLSearchParams({hub: 'a', path, sha256: metadata(path).sha256}), {
      method: 'POST',
      headers: {cookie, origin, 'x-paperboat-page': '1'},
    });
  const stationUrl = (port: number) => '/h/a/simplicial/ws/station/' + port;
  const connect = (port: number, cookie: string) =>
    new Promise<import('node:stream').Duplex | null>(resolve => {
      http
        .get(origin + stationUrl(port), {
          headers: {
            cookie,
            origin,
            upgrade: 'websocket',
            connection: 'upgrade',
            'sec-websocket-key': randomBytes(16).toString('base64'),
            'sec-websocket-version': '13',
          },
        })
        .once('upgrade', (_, socket) => resolve(socket))
        .once('response', response => {
          response.resume();
          resolve(null);
        })
        .once('error', () => resolve(null));
    });
  const occupied: {path: string; port: number; socket: import('node:stream').Duplex}[] = [];
  const firstStarts = [select(firstUser, 'station-0.pst'), select(secondUser, 'station-1.pst')];
  for (let attempt = 0; attempt < 100; attempt++) {
    if (existsSync(runtime.readerLog) && readFileSync(runtime.readerLog, 'utf8').trim().split('\n').length >= 2) break;
    await delay(10);
  }
  assert.equal(readFileSync(runtime.readerLog, 'utf8').trim().split('\n').length, 2);
  assert.equal((await select(firstUser, 'station-2.pst')).status, 503);
  const firstResponses = await Promise.all(firstStarts);
  assert.ok(firstResponses.every(response => response.status === 200));
  const initialPorts = new Map<string, number>([
    ['station-0.pst', ((await firstResponses[0]!.json()) as {port: number}).port],
    ['station-1.pst', ((await firstResponses[1]!.json()) as {port: number}).port],
  ]);
  for (let i = 0; i < 8; i++) {
    const path = `station-${i}.pst`;
    const cookie = i % 2 ? secondUser : firstUser;
    let port = initialPorts.get(path);
    if (port === undefined) {
      const started = await select(cookie, path);
      assert.equal(started.status, 200);
      port = ((await started.json()) as {port: number}).port;
    }
    const socket = await connect(port, cookie);
    assert.ok(socket);
    socket.resume();
    occupied.push({path, port, socket});
  }
  assert.equal(readFileSync(log, 'utf8').trim().split('\n').length, 8);
  const full = await select(firstUser, 'station-8.pst');
  assert.equal(full.status, 503);
  assert.equal(readFileSync(log, 'utf8').trim().split('\n').length, 8);
  assert.ok(occupied.every(station => !station.socket.destroyed));
  const fullList = (await (await fetch(app + '/__paperboat/stations', {headers: {cookie: firstUser}})).json()) as {
    engine: string;
    path?: string;
    port: number;
  }[];
  assert.equal(fullList.filter(station => station.path).length, 8);
  assert.ok(fullList.some(station => station.engine === 'scratchpad' && station.port === a.station));

  const firstClose = closeWebSocket(occupied[0]!.socket);
  const secondClose = closeWebSocket(occupied[1]!.socket);
  await Promise.all([firstClose, secondClose]);
  let ninthOne: Response | undefined;
  let ninthTwo: Response | undefined;
  for (let attempt = 0; attempt < 50; attempt++) {
    [ninthOne, ninthTwo] = await Promise.all([select(firstUser, 'station-8.pst'), select(secondUser, 'station-8.pst')]);
    if (ninthOne.status === 200) break;
    assert.equal(ninthOne.status, 503);
    assert.equal(ninthTwo.status, 503);
    assert.equal(readFileSync(log, 'utf8').trim().split('\n').length, 8);
    await delay(25);
  }
  assert.ok(ninthOne && ninthTwo);
  assert.equal(ninthOne.status, 200);
  assert.equal(ninthTwo.status, 200);
  const ninthPort = ((await ninthOne.json()) as {port: number}).port;
  assert.deepEqual(await ninthTwo.json(), {port: ninthPort});
  assert.equal(readFileSync(log, 'utf8').trim().split('\n').length, 9);
  assert.equal(readFileSync(runtime.signalLog, 'utf8').trim().split('\n').length, 1);
  assert.ok(occupied.slice(2).every(station => !station.socket.destroyed));
  const afterNinth = (await (await fetch(app + '/__paperboat/stations', {headers: {cookie: secondUser}})).json()) as {
    path?: string;
  }[];
  assert.ok(afterNinth.some(station => station.path === 'station-1.pst'));

  const stationOneSocket = await connect(occupied[1]!.port, secondUser);
  assert.ok(stationOneSocket);
  stationOneSocket.resume();
  await files(secondUser);
  const noIdle = await select(secondUser, 'station-0.pst');
  assert.equal(noIdle.status, 503);
  assert.equal(readFileSync(log, 'utf8').trim().split('\n').length, 9);

  const [ninthOneSocket, ninthTwoSocket] = await Promise.all([connect(ninthPort, firstUser), connect(ninthPort, secondUser)]);
  assert.ok(ninthOneSocket && ninthTwoSocket);
  ninthOneSocket.resume();
  ninthTwoSocket.resume();
  const ninthSockets = [ninthOneSocket, ninthTwoSocket];
  await Promise.all(ninthSockets.map(socket => closeWebSocket(socket)));
  await delay(50);

  const refreshed = await files(secondUser);
  const firstMetadata = refreshed.find(row => row.path === 'station-0.pst')?.station;
  assert.ok(firstMetadata);
  const reopened = await select(secondUser, 'station-0.pst');
  assert.equal(reopened.status, 200);
  const reopenedPort = ((await reopened.json()) as {port: number}).port;
  assert.equal(readFileSync(log, 'utf8').trim().split('\n').length, 10);
  assert.equal(readFileSync(runtime.signalLog, 'utf8').trim().split('\n').length, 2);
  assert.ok(occupied.slice(2).every(station => !station.socket.destroyed));
  assert.equal(stationOneSocket.destroyed, false);
  const reopenedList = (await (await fetch(app + '/__paperboat/stations', {headers: {cookie: secondUser}})).json()) as {
    path?: string;
    port: number;
  }[];
  assert.ok(reopenedList.some(station => station.path === 'station-0.pst' && station.port === reopenedPort));
  assert.equal(
    reopenedList.some(station => station.path === 'station-8.pst'),
    false,
  );
  assert.ok(reopenedList.some(station => station.path === 'station-1.pst'));

  const reopenedSocket = await connect(reopenedPort, secondUser);
  assert.ok(reopenedSocket);
  reopenedSocket.resume();
  const stationOneClosed = closeWebSocket(stationOneSocket);
  await stationOneClosed;
  await delay(50);
  await files(firstUser);
  const signalsBefore = existsSync(runtime.signalLog) ? readFileSync(runtime.signalLog, 'utf8').trim().split('\n').length : 0;
  const waitingStart = select(firstUser, 'station-8.pst');
  for (let attempt = 0; attempt < 100; attempt++) {
    const signals = existsSync(runtime.signalLog) ? readFileSync(runtime.signalLog, 'utf8').trim().split('\n') : [];
    if (signals.length > signalsBefore) break;
    await delay(10);
  }
  const signals = existsSync(runtime.signalLog) ? readFileSync(runtime.signalLog, 'utf8').trim().split('\n') : [];
  assert.ok(signals.length > signalsBefore);
  const closes = [...occupied.slice(2).map(station => once(station.socket, 'close')), once(reopenedSocket, 'close')];
  await stations.close();
  assert.equal((await waitingStart).status, 503);
  assert.equal(readFileSync(log, 'utf8').trim().split('\n').length, 10);

  await fetch(base + '/auth/sign-out', {method: 'POST', headers: {cookie: firstUser, origin}, redirect: 'manual'});
  await fetch(base + '/auth/sign-out', {method: 'POST', headers: {cookie: secondUser, origin}, redirect: 'manual'});
  await Promise.all(closes);
  assert.equal(stations.activeStations().length, 0);
});

test('a pbr write and its answer pass the gateway: If-Match, Paperboat-Pbr, the ETag and the hash trailer', async t => {
  const {base, login} = await start(t);
  const cookie = await login();
  const asked = await fetch(base + '/malachite/', {headers: {cookie, 'if-match': '"sha256:1"', 'paperboat-pbr': '0'}});
  const heard = (await asked.json()) as Record<string, string>;
  assert.equal(heard['if-match'], '"sha256:1"');
  assert.equal(heard['paperboat-pbr'], '0');

  const get = (path: string) =>
    new Promise<{etag: string | undefined; body: string; hash: string | undefined; whole: boolean}>((resolve, reject) => {
      http
        .get(base + path, {headers: {cookie}}, res => {
          let body = '';
          res.setEncoding('utf8').on('data', part => {
            body += part;
          });
          const done = () => resolve({etag: res.headers.etag, body, hash: res.trailers['paperboat-hash'], whole: res.complete});
          res.on('end', done).on('error', done).on('close', done);
        })
        .on('error', reject);
    });
  assert.deepEqual(await get('/malachite/stream'), {etag: '"sha256:1"', body: 'rows', hash: 'sha256:2', whole: true});
  const cut = await get('/malachite/cut');
  assert.deepEqual([cut.hash, cut.whole], [undefined, false]);

  // no trailer can follow these, and saying one there threw where nothing catches it: the share ended for everybody
  for (const line of ['HEAD /malachite/stream HTTP/1.1', 'GET /malachite/stream HTTP/1.0']) {
    const socket = net.connect(Number(new URL(base).port), '127.0.0.1');
    let answer = '';
    socket.on('data', part => (answer += part));
    socket.write(
      `${line.replace(' /', ' ' + new URL(base).pathname + '/')}\r\nHost: ${new URL(base).host}\r\nCookie: ${cookie}\r\nConnection: close\r\n\r\n`,
    );
    await once(socket, 'close');
    assert.match(answer, /^HTTP\/1\.1 200 OK\r\n[\s\S]*etag: "sha256:1"/i);
    assert.doesNotMatch(answer, /trailer:/i);
  }
  assert.equal((await get('/malachite/stream')).whole, true);
});
