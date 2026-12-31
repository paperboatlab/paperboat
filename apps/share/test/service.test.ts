// `paperboat share --serve`: the service, with stand-ins for the installed apps and for Tailscale (tailnet.ts). It shares
// what shared/hubs.json names at the address Tailscale gives, answers the command on its socket, and ends when it is told
// to stop its last hub, or with a fault when an app ends. One that a terminal's `paperboat share` started (`--terminal`)
// leaves the list alone.
import {test, type TestContext} from 'node:test';
import assert from 'node:assert/strict';
import {spawn, spawnSync} from 'node:child_process';
import {once} from 'node:events';
import {existsSync, mkdirSync, readdirSync, readFileSync, renameSync, rmSync, statSync, writeFileSync} from 'node:fs';
import http from 'node:http';
import type {AddressInfo} from 'node:net';
import {hostname, type NetworkInterfaceInfo} from 'node:os';
import {join} from 'node:path';
import {setTimeout as delay} from 'node:timers/promises';
import {fileURLToPath} from 'node:url';

import {HubShare} from '../src/hub-share.ts';
import {PeopleStore} from '../src/people.ts';
import {fromNearby} from '../src/service.ts';
import {installed, pidTo, type More} from './installed.ts';
import {domain, tailnet} from './tailnet.ts';
import './own-ports.ts';

const code = 'j'.repeat(25);
/** The address of the first way of sharing, and of the second. */
const here = 'https://furuta.' + domain,
  also = here + ':8443';
// What gets an address from Tailscale skips on a Mac: address.ts starts none but on Linux, so far.
const noAddress = process.platform !== 'linux' && 'skipped on macOS: Paperboat gives a hub an address on Linux only, for now';
type Status = {
  version: number;
  service: string;
  hubs: {id: string; name: string; folder: string; open: string; address: string; running: boolean; error?: string}[];
};

/** A request on the command's socket, as `paperboat share` makes it. */
function ask(socket: string, method: string, path: string, body?: unknown, headers?: Record<string, string>) {
  return new Promise<{status: number; body: any}>((resolve, reject) => {
    const req = http.request(
      {socketPath: socket, method, path, agent: false, headers: headers ?? (body ? {'content-type': 'application/json'} : {})},
      res => {
        let text = '';
        res.on('data', d => (text += d));
        res.on('end', () => resolve({status: res.statusCode!, body: text ? JSON.parse(text) : undefined}));
      },
    );
    req.on('error', reject).end(body === undefined ? undefined : typeof body === 'string' ? body : JSON.stringify(body));
  });
}

/** A second hub beside the first, with an id of its own. */
function hubFolder(dir: string, id: string, name: string) {
  const root = join(dir, name);
  mkdirSync(root);
  writeFileSync(join(root, 'hub.json'), JSON.stringify({id, name}));
  return root;
}

const listed = (home: string) => JSON.parse(readFileSync(join(home, 'shared', 'hubs.json'), 'utf8'));
const alive = (pid: number) => {
  try {
    process.kill(pid, 0);
    return true;
  } catch {
    return false;
  }
};

function setup(t: TestContext, more: More = {}) {
  const apps = installed('new', more);
  const net = tailnet(apps.dir);
  const socket = join(apps.run, 'share.sock');
  const running = new Set<ReturnType<typeof spawn>>();
  t.after(async () => {
    for (const child of running) child.kill();
    await Promise.all([...running].map(child => (child.exitCode === null && child.signalCode === null ? once(child, 'exit') : null)));
    apps.remove();
  });
  /** A service of this home, once its socket answers and every hub of its list has had its first try. */
  async function serve(args: string[] = [], env: NodeJS.ProcessEnv = {}, under: string[] = []) {
    const clean = {...process.env};
    for (const name of [
      'PAPERBOAT_SHARE_JULIX',
      'PAPERBOAT_SHARE_CELLS',
      'PAPERBOAT_SHARE_UNIT',
      'PAPERBOAT_SHARE_IDLE_MS',
      'PAPERBOAT_BIN',
    ])
      delete clean[name];
    const [program, ...rest] = [...under, process.execPath, fileURLToPath(new URL('../src/main.ts', import.meta.url)), '--serve', ...args];
    const child = spawn(program, rest, {
      env: {...clean, PATH: net.path, PAPERBOAT_HOME: apps.home, PAPERBOAT_RUNTIME_DIR: apps.run, ...env},
    });
    running.add(child);
    let err = '',
      out = '';
    child.stderr.on('data', d => (err += d));
    child.stdout.on('data', d => (out += d));
    const ended = once(child, 'close').then(() => child.exitCode);
    for (let i = 0; ; i++) {
      const status = await ask(socket, 'GET', '/').catch(() => undefined);
      const hubs = (status?.body as Status | undefined)?.hubs;
      if (hubs && hubs.every(hub => hub.running || hub.error)) break;
      assert.ok(i < 200 && child.exitCode === null, 'the service did not start: ' + err);
      await delay(50);
    }
    return {
      child,
      ended,
      err: () => err,
      out: () => out,
      status: async () => (await ask(socket, 'GET', '/')).body as Status,
    };
  }

  /** A request of a browser at the address: its status, what it said and the cookie it was given. */
  async function send(address: string, path: string, how: {json?: unknown; cookie?: string} = {}) {
    const reply = await net.request(address, path, {
      headers: {origin: address, ...(how.json === undefined ? {} : {'content-type': 'application/json'}), cookie: how.cookie ?? ''},
      body: how.json === undefined ? undefined : JSON.stringify(how.json),
    });
    const said = reply.headers['content-type']?.startsWith('application/json') ? JSON.parse(reply.text) : undefined;
    const after = reply.headers['retry-after'] ?? null;
    return {status: reply.status, said, after, cookie: reply.headers['set-cookie']?.[0].split(';')[0] ?? ''};
  }

  /** A browser that comes in with a new host link: its cookie, or nothing where there is no link to give. */
  async function comeIn(address: string, hub: string) {
    const {status, body} = await ask(socket, 'POST', '/hubs/' + hub + '/host-link');
    if (status !== 200) return;
    return (await send(address, '/join', {json: {code: body.link.split('#')[1], name: 'Ada'}})).cookie;
  }

  /** The developer code's sign-in: the cookie, where it lets in. */
  async function signIn(address: string, hub: string) {
    const reply = await net.request(address, '/h/' + hub + '/auth/sign-in', {
      headers: {origin: address, 'content-type': 'application/x-www-form-urlencoded'},
      body: new URLSearchParams({name: 'Ada', code}).toString(),
    });
    return reply.status === 303 ? reply.headers['set-cookie']![0].split(';')[0] : undefined;
  }

  /** The command's question for an address, asked until the answer is `state`. */
  async function address(open: string, name: string, state: string) {
    for (let i = 0; ; i++) {
      const reply = await ask(socket, 'POST', '/address', {open, name});
      if (reply.status !== 200 || reply.body.state === state) return reply;
      assert.ok(i < 100, 'the address stays at ' + JSON.stringify(reply.body));
      await delay(100);
    }
  }
  return {...apps, net, socket, serve, send, comeIn, signIn, address};
}

test('a link of every hub is taken at the one address, and one of a hub no longer shared answers off', {skip: noAddress}, async t => {
  const s = setup(t);
  const other = hubFolder(s.dir, 'h_other', 'Other');
  // the hosts' links, made before anything shares the hubs
  const [first, second, spare] = ['h_test', 'h_other', 'h_other'].map(id => PeopleStore.open(s.home, id).hostLink().code);
  await s.serve();
  for (const folder of [s.root, other]) assert.equal((await ask(s.socket, 'POST', '/hubs', {folder, open: 'tailscale'})).status, 200);
  assert.equal((await s.send(here, '/join')).status, 200);
  const join = async (link: string) => {
    const {status, said} = await s.send(here, '/join', {json: {code: link, name: 'Mika'}});
    return [status, said];
  };
  assert.deepEqual(await join(first), [200, {url: '/h/h_test/'}]);
  assert.deepEqual(await join(second), [200, {url: '/h/h_other/'}]);
  assert.equal((await ask(s.socket, 'DELETE', '/hubs/h_other')).status, 204);
  assert.deepEqual(await join(spare), [409, {state: 'off'}]);
  assert.deepEqual((await s.send(here, '/join/look', {json: {code: spare}})).said, {state: 'off'});
});

test('a code of a hub that is listed and not served is not a wrong one: it is to be tried again', {skip: noAddress}, async t => {
  const s = setup(t);
  // the drive of one hub isn't there; its people are in Paperboat's home all the same
  const gone = PeopleStore.open(s.home, 'h_gone').hostLink().code;
  const hubs = [
    {id: 'h_gone', folder: join(s.dir, 'Gone'), open: 'tailscale', address: ''},
    {id: 'h_test', folder: s.root, open: 'tailscale', address: ''},
  ];
  writeFileSync(join(s.home, 'shared', 'hubs.json'), JSON.stringify({version: 1, hubs}));
  await s.serve();
  const tried = async (path: string, link: string) => {
    const {status, said, after} = await s.send(here, path, {
      json: path === '/join' ? {code: link, name: 'Mika'} : {code: link},
    });
    return [status, said, after];
  };
  // more often than a wrong code may be tried
  for (let i = 0; i < 6; i++) for (const path of ['/join/look', '/join']) assert.deepEqual(await tried(path, gone), [503, undefined, '10']);
  // a code that no hub knows is wrong as ever: the tenth is the last one that is looked at
  for (let i = 0; i < 10; i++) assert.deepEqual(await tried('/join/look', 'AAAA-AAAA-AAAA'), [200, {state: 'off'}, null]);
  assert.equal((await tried('/join/look', 'AAAA-AAAA-AAAA'))[0], 429);
  await delay(1100);
  // the address of a hub not served yet is to be asked again: a refusal would tell an open page its sign-in is gone. An
  // address of no hub here is refused
  const at = async (hub: string) => (await s.send(here, '/h/' + hub + '/auth/session')).status;
  assert.equal(await at('h_gone'), 503);
  assert.equal(await at('h_nobody'), 401);
  // no longer shared: off
  assert.equal((await ask(s.socket, 'DELETE', '/hubs/h_gone')).status, 204);
  assert.deepEqual(await tried('/join/look', gone), [200, {state: 'off'}, null]);
  assert.equal(await at('h_gone'), 401);
});

test('an app that can’t be started is said once, and once when it starts again', {skip: noAddress}, async t => {
  const s = setup(t);
  const service = await s.serve();
  const engine = join(s.home, 'apps', 'simplicial', 'bin', 'simplicial-engine');
  const share = async () => (await ask(s.socket, 'POST', '/hubs', {folder: s.root, open: 'tailscale'})).status;
  renameSync(engine, engine + '.away');
  for (let i = 0; i < 3; i++) assert.equal(await share(), 409);
  renameSync(engine + '.away', engine);
  assert.equal(await share(), 200);
  assert.deepEqual(
    service
      .err()
      .split('\n')
      .filter(line => /Could not start|Started again/.test(line)),
    ['Could not start ' + engine, 'Started again: ' + engine],
  );
});

test('on a hub the service shares, people come in by links, and People says who may run code', {skip: noAddress}, async t => {
  for (const example of [false, true]) {
    const s = setup(t, {example});
    await s.serve();
    const none = await ask(s.socket, 'POST', '/hubs/h_test/host-link');
    assert.deepEqual([none.status, none.body], [404, {error: 'That hub is not shared.'}]);
    assert.equal((await ask(s.socket, 'POST', '/hubs', {folder: s.root, open: 'tailscale'})).status, 200);
    const {body} = await ask(s.socket, 'POST', '/hubs/h_test/host-link');
    assert.match(body.link, new RegExp('^' + here + '/join#[A-HJ-NP-Z2-9]{4}(-[A-HJ-NP-Z2-9]{4}){2}$'));
    assert.ok(Date.parse(body.until) - Date.now() > 23 * 3_600_000);
    assert.equal(body.people, 0);
    const {cookie} = await s.send(here, '/join', {json: {code: body.link.split('#')[1], name: 'Mika'}});
    const invitation = await s.send(here, '/h/h_test/auth/invitations', {cookie, json: {many: false, may: 'run', days: 7}});
    const {may} = (await s.send(here, '/h/h_test/auth/session', {cookie})).said;
    // in a read-only example nobody, the host neither
    assert.deepEqual([may, invitation.said.may], example ? ['edit', 'edit'] : ['run', 'run']);
    assert.equal((await ask(s.socket, 'POST', '/hubs/h_test/host-link')).body.people, 1);
    // and there is no developer code
    assert.equal(await s.signIn(here, 'h_test'), undefined);
  }
});

// root in a user namespace is user 0 to the service; not every system lets one be made
// (by its path: the stand-ins have an `unshare` of their own before it)
const asRoot = ['/usr/bin/unshare', '--user', '--map-root-user'];
const noRoot = spawnSync(asRoot[0], [...asRoot.slice(1), 'true']).status !== 0 && 'no user namespaces here';

test('a service that runs as root says so once a start, and not for each hub', {skip: noAddress || noRoot}, async t => {
  const s = setup(t);
  const said = (err: string) => err.split('running as root').length - 1;
  const service = await s.serve([], {}, asRoot);
  for (const folder of [s.root, hubFolder(s.dir, 'h_other', 'Other')])
    assert.equal((await ask(s.socket, 'POST', '/hubs', {folder, open: 'tailscale'})).status, 200);
  assert.equal(said(service.err()), 1);
  service.child.kill();
  await service.ended;
  assert.equal(said((await s.serve([], {}, asRoot)).err()), 1);
});

// the computer's own root is user 0 where user ids are the system's own: a namespace stands in for it, with such a map
test('the computer’s own root gets no Tailscale address and nothing is started for one, and is warned as any root is', {
  skip: noAddress || noRoot,
}, async t => {
  const s = setup(t);
  const map = join(s.dir, 'uid_map');
  writeFileSync(map, '         0          0 4294967295\n');
  const under = [...asRoot, '--mount', '/bin/sh', '-c', '/usr/bin/mount --bind "$1" /proc/$$/uid_map && shift && exec "$@"', 'sh', map];
  const service = await s.serve([], {}, under);
  const reply = await ask(s.socket, 'POST', '/hubs', {folder: s.root, open: 'tailscale'});
  assert.equal(reply.status, 409);
  assert.equal(reply.body.error, 'As root, Paperboat can’t give a hub an address yet. Start it as an ordinary user.');
  assert.match(service.err(), /guest who may run code/);
});

test('a service of a terminal, and one that is not root, say nothing of it', async t => {
  const s = setup(t);
  const service = await s.serve();
  assert.doesNotMatch(service.err(), /as root/);
  service.child.kill();
  await service.ended;
  if (!noRoot) assert.doesNotMatch((await s.serve(['--terminal'], {}, asRoot)).err(), /as root/);
});

test('it listens for the command on a socket that only this user can reach, and shares nothing yet', async t => {
  const s = setup(t);
  const service = await s.serve();
  assert.deepEqual(await service.status(), {version: 1, paperboat: '', service: 'terminal', hubs: []});
  assert.equal(statSync(s.socket).mode & 0o777, 0o600);
  assert.equal(statSync(s.run).mode & 0o777, 0o700);
  service.child.kill();
  assert.equal(await service.ended, 0);
  assert.equal(existsSync(s.socket), false);
});

test('a hub it is asked to share is served, kept in hubs.json, and served again after a restart', {skip: noAddress}, async t => {
  const s = setup(t);
  const first = await s.serve();
  const shared = await ask(s.socket, 'POST', '/hubs', {folder: s.root, open: 'tailscale'});
  assert.deepEqual(shared, {status: 200, body: {id: 'h_test', name: 'Test', address: here}});
  const cookie = (await s.comeIn(here, 'h_test'))!;
  const session = async (address: string) => (await s.send(address, '/h/h_test/auth/session', {cookie})).status;
  assert.equal(await session(here), 200);
  assert.equal((await s.send(here, '/h/h_other/auth/session', {cookie})).status, 401);
  // an app that doesn't know each person's right runs code only while all in People may: a guest who may only edit comes
  const {said} = await s.send(here, '/h/h_test/auth/invitations', {cookie, json: {many: false, may: 'edit', days: 7}});
  assert.equal((await s.send(here, '/join', {json: {code: said.link.split('#')[1], name: 'Mika'}})).status, 200);
  const without = () => !JSON.parse(s.said('grant')!).execute && s.said('cells') === 'none' && s.said('engine') === 'none';
  for (let i = 0; i < 200 && !without(); i++) await delay(50);
  assert.ok(without());
  const entry = {id: 'h_test', folder: s.root, open: 'tailscale', address: here};
  assert.deepEqual(listed(s.home), {version: 1, hubs: [entry]});
  assert.equal(statSync(join(s.home, 'shared')).mode & 0o777, 0o700);
  assert.equal(statSync(join(s.home, 'shared', 'hubs.json')).mode & 0o777, 0o600);
  assert.deepEqual((await first.status()).hubs, [{...entry, name: 'Test', running: true}]);
  assert.equal(first.out(), '');
  assert.match(first.err(), /^(paperboat share: (Malachite|Simplicial|Julix) doesn't know who may run code.*\n)*$/);

  // shared again: nothing starts twice
  const malachite = s.said('malachite.pid');
  assert.equal((await ask(s.socket, 'POST', '/hubs', {folder: s.root, open: 'tailscale'})).status, 200);
  assert.equal(s.said('malachite.pid'), malachite);
  // open to others than before: served anew, at the address it had
  assert.equal((await ask(s.socket, 'POST', '/hubs', {folder: s.root, open: 'anywhere'})).status, 200);
  assert.notEqual(s.said('malachite.pid'), malachite);
  assert.deepEqual(listed(s.home).hubs, [{...entry, open: 'anywhere'}]);
  assert.equal(await session(here), 200);
  assert.equal(await session(also), 0);

  first.child.kill();
  assert.equal(await first.ended, 0);
  assert.equal(alive(Number(s.said('malachite.pid'))), false);
  const second = await s.serve();
  assert.deepEqual((await second.status()).hubs, [{...entry, open: 'anywhere', name: 'Test', running: true}]);
  assert.equal(await session(here), 200);
});

test('what is asked of a hub while the service starts again waits for it, and is not refused', {skip: noAddress}, async t => {
  const s = setup(t);
  const first = await s.serve();
  assert.equal((await ask(s.socket, 'POST', '/hubs', {folder: s.root, open: 'tailscale'})).status, 200);
  const cookie = (await s.comeIn(here, 'h_test'))!;
  first.child.kill();
  assert.equal(await first.ended, 0);

  // the next one is held while it starts an app: the address is there, the hub not yet
  const before = s.said('malachite.pid');
  writeFileSync(join(s.dir, 'seen', 'hold'), '');
  const second = s.serve();
  for (let i = 0; s.said('malachite.pid') === before; i++) {
    assert.ok(i < 200, 'the app is not started again');
    await delay(50);
  }
  let status: number | undefined, closed: boolean | undefined;
  const session = s.send(here, '/h/h_test/auth/session', {cookie}).then(reply => (status = reply.status));
  const socket = s.net.serve().Web![new URL(here).hostname + ':443'].Handlers['/'].Proxy.slice('unix:'.length);
  const upgrade = http.request({
    socketPath: socket,
    path: '/h/h_test/julix/live',
    headers: {connection: 'Upgrade', upgrade: 'websocket', origin: here, 'x-forwarded-host': new URL(here).host},
  });
  const ended = new Promise<void>(done => {
    upgrade.on('error', () => done()).on('close', () => done());
  }).then(() => (closed = true));
  upgrade.end();
  await delay(500);
  assert.deepEqual([status, closed], [undefined, undefined]);
  rmSync(join(s.dir, 'seen', 'hold'));
  await session;
  assert.equal(status, 200);
  // handed to the hub, which knows no such person
  await ended;
  await second;
});

test('two hubs share one address, and stopping one leaves the other', {skip: noAddress}, async t => {
  const s = setup(t);
  const service = await s.serve();
  const other = hubFolder(s.dir, 'h_other', 'Other');
  for (const folder of [s.root, other]) assert.equal((await ask(s.socket, 'POST', '/hubs', {folder, open: 'tailscale'})).status, 200);
  assert.ok(await s.comeIn(here, 'h_test'));
  assert.ok(await s.comeIn(here, 'h_other'));
  assert.equal((await ask(s.socket, 'DELETE', '/hubs/h_none')).status, 404);
  assert.equal((await ask(s.socket, 'DELETE', '/hubs/h_test')).status, 204);
  assert.equal(await s.comeIn(here, 'h_test'), undefined);
  assert.ok(await s.comeIn(here, 'h_other'));
  assert.deepEqual(
    listed(s.home).hubs.map((hub: {id: string}) => hub.id),
    ['h_other'],
  );
  assert.equal(service.child.exitCode, null);

  // the last one: nothing is left to serve
  const malachite = Number(s.said('malachite.pid'));
  assert.equal((await ask(s.socket, 'DELETE', '/hubs/h_other')).status, 204);
  assert.equal(await service.ended, 0);
  assert.deepEqual(listed(s.home), {version: 1, hubs: []});
  assert.equal(existsSync(s.socket), false);
  assert.equal(alive(malachite), false);
  assert.deepEqual(readdirSync(join(s.home, 'cache', 'shares')), []);
});

// A no tells a page that its sign-in is over: it offers to sign in again, and tries no more.
test('what a signed-in page asks of a hub that is being stopped hears not now, never a no', {skip: noAddress}, async t => {
  // Malachite takes 6 s to end, so the stop takes as long
  const s = setup(t, {writes: true});
  await s.serve();
  const other = hubFolder(s.dir, 'h_other', 'Other');
  for (const folder of [s.root, other]) assert.equal((await ask(s.socket, 'POST', '/hubs', {folder, open: 'tailscale'})).status, 200);
  const cookie = (await s.comeIn(here, 'h_test'))!;
  const socketPath = s.net.serve().Web![new URL(here).hostname + ':443'].Handlers['/'].Proxy.slice('unix:'.length);
  const from = {origin: here, 'x-forwarded-host': new URL(here).host};

  /** What a request, a stream's request, a page that is loaded and a socket hear; 0: the socket ends unanswered. */
  async function hears(cookie: string) {
    const get = async (path: string, accept: string) =>
      (await s.net.request(here, '/h/h_test' + path, {headers: {origin: here, cookie, accept}})).status;
    const socket = new Promise<number>(done => {
      const headers = {...from, cookie, connection: 'Upgrade', upgrade: 'websocket', 'sec-websocket-key': 'x'.repeat(22) + '=='};
      http
        .request({socketPath, path: '/h/h_test/malachite/api/live/socket?window=page1234', headers, agent: false})
        .on('upgrade', (_, socket) => {
          socket.destroy();
          done(101);
        })
        .on('error', () => done(0))
        .end();
    });
    return [
      await get('/auth/session', '*/*'),
      await get('/malachite/events', 'text/event-stream'),
      await get('/malachite/', 'text/html'),
      await socket,
    ];
  }

  // one that the hub has taken and waits for the rest of when the share stops
  const slow = http.request({
    socketPath,
    path: '/h/h_test/auth/workspace',
    method: 'POST',
    agent: false,
    headers: {...from, cookie, 'content-type': 'application/x-www-form-urlencoded'},
  });
  const late = new Promise<number>((done, fail) => slow.on('error', fail).on('response', res => done(res.resume().statusCode!)));
  slow.write('app=malachite');
  await delay(500);
  const stopped = ask(s.socket, 'DELETE', '/hubs/h_test');
  for (let i = 0; (await ask(s.socket, 'GET', '/')).body.hubs.length > 1; i++) {
    assert.ok(i < 200, 'the hub is not stopped');
    await delay(20);
  }
  const notNow = [503, 426, 503, 0];
  assert.deepEqual(await hears(cookie), notNow);
  slow.end('&window=' + 'a'.repeat(36));
  assert.equal(await late, 503);
  // all of that while the apps of the hub were still ending
  assert.equal(s.said('written'), undefined);

  assert.equal((await stopped).status, 204);
  assert.deepEqual(await hears(cookie), notNow);
  // who is not signed in hears what they did: no, and a socket that says so
  for (const none of ['', 'pb_h_test=made-up']) assert.deepEqual(await hears(none), [401, 401, 403, 101]);
  // shared again, the page goes on with the sign-in it has
  assert.equal((await ask(s.socket, 'POST', '/hubs', {folder: s.root, open: 'tailscale'})).status, 200);
  assert.equal((await s.send(here, '/h/h_test/auth/session', {cookie})).status, 200);
});

test("an app's server that ends is a fault: the service ends with it and says which", {skip: noAddress}, async t => {
  const s = setup(t);
  const service = await s.serve();
  await ask(s.socket, 'POST', '/hubs', {folder: s.root, open: 'tailscale'});
  const link: string = (await ask(s.socket, 'POST', '/hubs/h_test/host-link')).body.link;
  const pids = ['malachite', 'engine', 'scratchpad'].map(name => Number(s.said(name + '.pid')));
  process.kill(pids[1], 'SIGKILL');
  assert.equal(await service.ended, 1);
  assert.match(service.err(), /^paperboat share: an app of Test ended: .*simplicial-engine\n$/);
  assert.ok(!service.err().includes(link.split('#')[1]));
  for (let i = 0; i < 100 && pids.some(alive); i++) await delay(100);
  assert.deepEqual(pids.map(alive), [false, false, false]);
  // and it stays listed, for the service that starts in its place
  assert.deepEqual(
    listed(s.home).hubs.map((hub: {id: string}) => hub.id),
    ['h_test'],
  );
});

test("a hub that can't be shared says why, once, and keeps the others waiting for nothing", {skip: noAddress}, async t => {
  const s = setup(t);
  mkdirSync(join(s.home, 'shared'), {recursive: true});
  const gone = join(s.dir, 'Gone');
  writeFileSync(
    join(s.home, 'shared', 'hubs.json'),
    JSON.stringify({
      version: 1,
      hubs: [
        {id: 'h_gone', folder: gone, open: 'tailscale', address: ''},
        {id: 'h_test', folder: s.root, open: 'tailscale', address: ''},
      ],
    }),
  );
  const service = await s.serve();
  const [first, second] = (await service.status()).hubs;
  assert.deepEqual([first.name, first.running, first.error], ['Gone', false, 'Choose a registered hub folder.']);
  assert.equal(second.running, true);
  assert.equal(service.err(), "paperboat share: Gone isn't shared: Choose a registered hub folder.\n");
  const early = await ask(s.socket, 'POST', '/hubs/h_gone/host-link');
  assert.deepEqual([early.status, early.body], [409, {error: "Gone isn't served yet."}]);
  // it stays listed: its folder may come back
  assert.deepEqual(
    listed(s.home).hubs.map((hub: {id: string}) => hub.id),
    ['h_gone', 'h_test'],
  );
});

test('a hub asked for that cannot be shared leaves nothing behind', async t => {
  const s = setup(t);
  const service = await s.serve();
  const reply = await ask(s.socket, 'POST', '/hubs', {folder: join(s.dir, 'none'), open: 'tailscale'});
  assert.equal(reply.status, 409);
  assert.match(reply.body.error, /ENOENT/);
  assert.deepEqual((await service.status()).hubs, []);
  assert.equal(existsSync(join(s.home, 'shared', 'hubs.json')), false);
});

test('a second folder of a shared hub is refused', {skip: noAddress}, async t => {
  const s = setup(t);
  await s.serve();
  await ask(s.socket, 'POST', '/hubs', {folder: s.root, open: 'tailscale'});
  const copy = hubFolder(s.dir, 'h_test', 'Copy');
  const reply = await ask(s.socket, 'POST', '/hubs', {folder: copy, open: 'tailscale'});
  assert.equal(reply.status, 409);
  assert.equal(reply.body.error, 'Test is shared from ' + s.root + ' already. End that share first: paperboat share --stop ' + s.root);
});

test('a hub whose folder was moved takes its place', {skip: noAddress}, async t => {
  const s = setup(t);
  const service = await s.serve();
  await ask(s.socket, 'POST', '/hubs', {folder: s.root, open: 'tailscale'});
  const before = Number(s.said('malachite.pid'));
  const moved = join(s.dir, 'Moved hub');
  renameSync(s.root, moved);
  assert.equal((await ask(s.socket, 'POST', '/hubs', {folder: moved, open: 'anywhere'})).status, 200);
  assert.equal(alive(before), false);
  assert.deepEqual(
    listed(s.home).hubs.map((hub: {folder: string; open: string}) => [hub.folder, hub.open]),
    [[moved, 'anywhere']],
  );
  assert.deepEqual(
    (await service.status()).hubs.map(hub => [hub.folder, hub.running]),
    [[moved, true]],
  );
  assert.ok(await s.comeIn(here, 'h_test'));
});

for (const [from, to] of [
  ['tailscale', 'anywhere'],
  ['anywhere', 'tailscale'],
] as const)
  for (const moved of [false, true])
    test(`a share that fails leaves the hub open as it was: ${from} then ${to}${moved ? ', from a moved folder' : ''}`, {
      skip: noAddress,
    }, async t => {
      const s = setup(t);
      const service = await s.serve();
      assert.equal((await ask(s.socket, 'POST', '/hubs', {folder: s.root, open: from})).status, 200);
      let folder = s.root;
      if (moved) renameSync(s.root, (folder = join(s.dir, 'Moved hub')));
      const engine = join(s.home, 'apps', 'simplicial', 'bin', 'simplicial-engine');
      renameSync(engine, engine + '.away');
      assert.equal((await ask(s.socket, 'POST', '/hubs', {folder, open: to})).status, 409);
      const rows = (hubs: {folder: string; open: string}[]) => hubs.map(hub => [hub.folder, hub.open]);
      assert.deepEqual(rows(listed(s.home).hubs), [[folder, from]]);
      assert.deepEqual(rows((await service.status()).hubs), [[folder, from]]);
      // and nothing is handed on for the way that was asked for
      assert.deepEqual(Object.keys(s.net.serve().Web!), ['furuta.' + domain + ':443']);
      assert.deepEqual(s.net.serve().AllowFunnel, from === 'anywhere' ? {['furuta.' + domain + ':443']: true} : {});
      service.child.kill();
      await service.ended;
      renameSync(engine + '.away', engine);
      const next = await s.serve();
      assert.deepEqual(rows((await next.status()).hubs), [[folder, from]]);
      assert.deepEqual(s.net.serve().AllowFunnel, from === 'anywhere' ? {['furuta.' + domain + ':443']: true} : {});
    });

for (const [from, to, waits] of [
  ['tailscale', 'anywhere', 'funnel-off'],
  ['anywhere', 'tailscale', 'https-off'],
] as const)
  for (const moved of [false, true])
    test(`a served hub stays so where others can't be let at it: ${from} then ${to}${moved ? ', from a moved folder' : ''}`, {
      skip: noAddress,
    }, async t => {
      const s = setup(t);
      const service = await s.serve();
      assert.equal((await ask(s.socket, 'POST', '/hubs', {folder: s.root, open: from})).status, 200);
      const cookie = await s.comeIn(here, 'h_test');
      const engine = s.said('engine.pid');
      let folder = s.root;
      if (moved) renameSync(s.root, (folder = join(s.dir, 'Moved hub')));
      s.net.not(waits);
      assert.equal((await ask(s.socket, 'POST', '/hubs', {folder, open: to})).status, 409);
      // by the time the command hears it failed, who was in is still in
      assert.equal((await s.send(here, '/h/h_test/auth/people', {cookie})).status, 200);
      const hubs = (await service.status()).hubs.map(hub => [hub.folder, hub.open, hub.address, hub.running]);
      assert.deepEqual(hubs, [[folder, from, here, true]]);
      assert.deepEqual(Object.keys(s.net.serve().Web!), ['furuta.' + domain + ':443']);
      assert.deepEqual(s.net.serve().AllowFunnel, from === 'anywhere' ? {['furuta.' + domain + ':443']: true} : {});
      // and its apps were never ended, where its folder is where it was
      if (!moved) assert.equal(s.said('engine.pid'), engine);
    });

test("a terminal's service serves what it is asked to, and leaves the list alone", {skip: noAddress}, async t => {
  const s = setup(t);
  mkdirSync(join(s.home, 'shared'), {recursive: true});
  const list = JSON.stringify({version: 1, hubs: [{id: 'h_test', folder: s.root, open: 'anywhere', address: ''}]});
  writeFileSync(join(s.home, 'shared', 'hubs.json'), list);
  const service = await s.serve(['--terminal']);
  assert.deepEqual((await service.status()).hubs, []);
  const other = hubFolder(s.dir, 'h_other', 'Other');
  assert.equal((await ask(s.socket, 'POST', '/hubs', {folder: other, open: 'tailscale'})).status, 200);
  assert.equal(readFileSync(join(s.home, 'shared', 'hubs.json'), 'utf8'), list);
  service.child.kill();
  assert.equal(await service.ended, 0);
  assert.equal(readFileSync(join(s.home, 'shared', 'hubs.json'), 'utf8'), list);
});

test("the unit's service says that it is the computer's", async t => {
  const s = setup(t);
  const service = await s.serve([], {PAPERBOAT_SHARE_UNIT: '1'});
  assert.equal((await service.status()).service, 'systemd');
});

test("the apps look for programs where the last share's caller does", {skip: noAddress}, async t => {
  const s = setup(t);
  await s.serve();
  const found = (name: string) => join(s.dir, name) + ':' + process.env.PATH;
  assert.equal((await ask(s.socket, 'POST', '/hubs', {folder: s.root, open: 'tailscale', path: found('one')})).status, 200);
  assert.equal(s.said('path'), found('one'));
  const running = s.said('malachite.pid');
  const other = hubFolder(s.dir, 'h_other', 'Other');
  assert.equal((await ask(s.socket, 'POST', '/hubs', {folder: other, open: 'tailscale', path: found('two')})).status, 200);
  assert.equal(s.said('path'), found('two'));
  assert.ok(alive(Number(running)), 'the hub that ran was not started again');
});

test('an entry that cannot be used is left out, named once, and stays in the file', {skip: noAddress}, async t => {
  const s = setup(t);
  const long = 'h'.repeat(65);
  const bad = {id: long, folder: join(s.dir, 'Long'), open: 'tailscale', address: ''};
  mkdirSync(join(s.home, 'shared'), {recursive: true});
  writeFileSync(
    join(s.home, 'shared', 'hubs.json'),
    JSON.stringify({version: 1, hubs: [bad, 7, {id: 'h_test', folder: s.root, open: 'tailscale', address: ''}]}),
  );
  const service = await s.serve();
  assert.deepEqual(
    (await service.status()).hubs.map(hub => [hub.id, hub.running]),
    [['h_test', true]],
  );
  assert.equal(
    service.err(),
    "paperboat share: shared/hubs.json has an entry that can't be used, left out: " +
      bad.folder +
      "\npaperboat share: shared/hubs.json has an entry that can't be used, left out: one without a folder or an id\n",
  );
  // and it is refused where it is asked for
  const reply = await ask(s.socket, 'POST', '/hubs', {folder: hubFolder(s.dir, long, 'Long'), open: 'tailscale'});
  assert.equal(reply.status, 409);
  assert.match(reply.body.error, /^Long can't be shared: its id isn't one the list of shared hubs holds/);
  assert.equal((await ask(s.socket, 'DELETE', '/hubs/h_test')).status, 204);
  assert.equal(await service.ended, 0);
  assert.deepEqual(listed(s.home).hubs, [bad, 7]);
});

test('a share that could not be opened, once closed, leaves the process nothing', async t => {
  const s = setup(t);
  // an app too old for sharing: it answers where it has to refuse
  writeFileSync(
    join(s.home, 'apps/simplicial/bin/paperboat-scratchpad'),
    '#!/usr/bin/env node\n' +
      pidTo(join(s.dir, 'seen', 'scratchpad.pid')) +
      "require('node:http').createServer((q, r) => r.writeHead(200).end()).listen(Number(process.argv[process.argv.indexOf('--port') + 1]), '127.0.0.1');\n",
  );
  const before = {home: process.env.PAPERBOAT_HOME, run: process.env.PAPERBOAT_RUNTIME_DIR};
  process.env.PAPERBOAT_HOME = s.home;
  process.env.PAPERBOAT_RUNTIME_DIR = s.run;
  t.after(() => {
    for (const [name, value] of [
      ['PAPERBOAT_HOME', before.home],
      ['PAPERBOAT_RUNTIME_DIR', before.run],
    ] as const)
      if (value === undefined) delete process.env[name];
      else process.env[name] = value;
  });
  const listeners = process.listenerCount('exit');
  for (let i = 0; i < 2; i++) {
    const share = new HubShare(s.root, {runCode: true, codeRuns: false, developerCode: false, julix: true, port: 0, fault: () => {}});
    await assert.rejects(share.open(), /Both installed apps must support shared hub sign-in/);
    await share.close();
    assert.equal(process.listenerCount('exit'), listeners);
  }
});

test('the socket takes its own requests and nothing else', async t => {
  const s = setup(t);
  await s.serve();
  const share = {folder: s.root, open: 'tailscale'};
  for (const [body, headers] of [
    [{...share, more: true}],
    [{folder: s.root, open: 'everyone'}],
    [{open: 'tailscale'}],
    ['not json'],
    [JSON.stringify(share), {'content-type': 'text/plain'}],
    [{folder: 'a'.repeat(70_000), open: 'tailscale'}],
    [{...share, path: 7}],
    [{...share, path: ''}],
    [{...share, path: 'a\0b'}],
  ] as [unknown, Record<string, string>?][])
    assert.equal((await ask(s.socket, 'POST', '/hubs', body, headers ?? {'content-type': 'application/json'})).status, 400);
  for (const body of [
    {open: 'tailscale'},
    {open: 'public', name: 'Test'},
    {open: 'tailscale', name: ''},
    {open: 'tailscale', name: 'Test', more: 1},
  ])
    assert.equal((await ask(s.socket, 'POST', '/address', body)).status, 400);
  assert.equal(s.net.said('tailscaled.pid'), undefined);
  assert.equal((await ask(s.socket, 'GET', '/hubs')).status, 404);
  assert.equal((await ask(s.socket, 'DELETE', '/hubs/../x')).status, 404);
});

test('a hub for this network alone is served by the computer itself, over http, and Tailscale is left alone', async t => {
  const s = setup(t);
  const free = http.createServer().listen(0, '0.0.0.0');
  await once(free, 'listening');
  const {port} = free.address() as AddressInfo;
  free.close();
  const service = await s.serve([], {PAPERBOAT_SHARE_PORT: String(port)});
  const address = `http://${hostname().split('.')[0].toLowerCase()}.local:${port}`;
  // the command asks for the address first, as for the others: this one is there at once
  assert.deepEqual((await ask(s.socket, 'POST', '/address', {open: 'network', name: 'Test'})).body, {state: 'ready', address});
  const share = await ask(s.socket, 'POST', '/hubs', {folder: s.root, open: 'network'});
  assert.deepEqual([share.status, share.body.address], [200, address]);
  assert.equal(s.net.said('tailscaled.pid'), undefined);

  /** A browser on the network, which asks for the name the link carries. */
  const browse = (path: string, how: {host?: string; method?: string; headers?: Record<string, string>; body?: string} = {}) =>
    new Promise<{status: number; text: string; cookie: string}>((resolve, reject) => {
      const headers = {host: how.host ?? new URL(address).host, ...how.headers};
      http
        .request({host: '127.0.0.1', port, path, method: how.method, headers, agent: false}, res => {
          let text = '';
          res.on('data', part => (text += part));
          res.on('end', () => resolve({status: res.statusCode!, text, cookie: res.headers['set-cookie']?.[0] ?? ''}));
        })
        .on('error', reject)
        .end(how.body);
    });

  const link = await ask(s.socket, 'POST', '/hubs/' + share.body.id + '/host-link');
  assert.equal(link.body.link.split('#')[0], address + '/join');
  const joined = await browse('/join', {
    method: 'POST',
    headers: {origin: address, 'content-type': 'application/json'},
    body: JSON.stringify({code: link.body.link.split('#')[1], name: 'Ada'}),
  });
  assert.equal(joined.status, 200, joined.text);
  // a cookie that a browser keeps over http
  assert.doesNotMatch(joined.cookie, /Secure/);
  const session = await browse(`/h/${share.body.id}/auth/session`, {headers: {cookie: joined.cookie.split(';')[0]}});
  assert.equal(JSON.parse(session.text).role, 'host');
  // its own name and no other, not even a number
  assert.equal((await browse('/join', {host: '127.0.0.1:' + port})).status, 403);

  assert.equal((await ask(s.socket, 'DELETE', '/hubs/' + share.body.id)).status, 204);
  await assert.rejects(browse('/join'), {code: 'ECONNREFUSED'});
  assert.equal(service.child.exitCode, null);
});

test('a hub for this network takes private addresses and those of a subnet this computer is in, and no others', () => {
  const at = (cidr: string, family = 'IPv4') => ({cidr, family}) as NetworkInterfaceInfo;
  // a university's public addresses on one interface, a VPN's single one on another, and a mask of nothing
  const here = {lo: [at('::1/128', 'IPv6')], eth0: [at('198.51.100.5/24')], tun0: [at('203.0.113.9/32'), at('192.0.2.1/0')]};
  for (const address of ['127.0.0.1', '10.1.2.3', '192.168.1.20', '198.51.100.200']) assert.equal(fromNearby(address, here), true, address);
  for (const address of ['198.51.101.1', '203.0.113.10', '8.8.8.8', '']) assert.equal(fromNearby(address, here), false, address || 'none');
});

test('the address for this network carries the name avahi publishes, not the host name', async t => {
  const s = setup(t);
  const free = http.createServer().listen(0, '0.0.0.0');
  await once(free, 'listening');
  const {port} = free.address() as AddressInfo;
  free.close();
  // as where another computer has the name already
  s.net.publishes('Furuta-2.local');
  await s.serve([], {PAPERBOAT_SHARE_PORT: String(port)});
  const share = await ask(s.socket, 'POST', '/hubs', {folder: s.root, open: 'network'});
  assert.deepEqual([share.status, share.body.address], [200, `http://furuta-2.local:${port}`]);
});

test('a port for the network that another program has is said', async t => {
  const s = setup(t);
  const taken = http.createServer().listen(0, '0.0.0.0');
  await once(taken, 'listening');
  t.after(() => void taken.close());
  const {port} = taken.address() as AddressInfo;
  await s.serve([], {PAPERBOAT_SHARE_PORT: String(port)});
  const share = await ask(s.socket, 'POST', '/hubs', {folder: s.root, open: 'network'});
  assert.deepEqual([share.status, share.body], [409, {error: `Port ${port} is in use on this computer.`}]);
});

test('a service with nothing to serve ends by itself, and takes its Tailscale with it', {skip: noAddress}, async t => {
  const s = setup(t);
  const empty = await s.serve([], {PAPERBOAT_SHARE_IDLE_MS: '1000'});
  assert.equal((await s.address('tailscale', 'Test', 'ready')).status, 200);
  const tailscaled = Number(s.net.said('tailscaled.pid'));
  assert.ok(alive(tailscaled));
  assert.equal(await empty.ended, 0);
  assert.equal(empty.err(), '');
  assert.equal(existsSync(s.socket), false);
  assert.equal(alive(tailscaled), false);

  // the same after a share that came to nothing, however it was given up
  const failed = await s.serve([], {PAPERBOAT_SHARE_IDLE_MS: '1000'});
  assert.equal((await ask(s.socket, 'POST', '/hubs', {folder: join(s.dir, 'none'), open: 'tailscale'})).status, 409);
  assert.equal(await failed.ended, 0);
});

test('a share that comes before the wait is over is taken, and a request starts the wait again', {skip: noAddress}, async t => {
  const s = setup(t);
  const service = await s.serve([], {PAPERBOAT_SHARE_IDLE_MS: '1500'});
  for (let i = 0; i < 4; i++) {
    await delay(500);
    assert.deepEqual((await service.status()).hubs, []);
  }
  assert.equal((await ask(s.socket, 'POST', '/hubs', {folder: s.root, open: 'tailscale'})).status, 200);
  await delay(2000);
  assert.equal(service.child.exitCode, null);
});

test('a second service says that one runs, and leaves it alone', async t => {
  const s = setup(t);
  const first = await s.serve();
  const clean = {...process.env};
  delete clean.PAPERBOAT_BIN;
  const second = spawn(process.execPath, [fileURLToPath(new URL('../src/main.ts', import.meta.url)), '--serve'], {
    env: {...clean, PATH: s.net.path, PAPERBOAT_HOME: s.home, PAPERBOAT_RUNTIME_DIR: s.run},
  });
  let err = '';
  second.stderr.on('data', d => (err += d));
  const [status] = await once(second, 'close');
  assert.equal(status, 1);
  assert.equal(err, 'paperboat share: Paperboat’s share service runs already.\n');
  assert.deepEqual((await first.status()).hubs, []);
});

test('what a killed service left is taken over, and its Tailscale does not outlive it', {skip: noAddress}, async t => {
  const s = setup(t);
  const first = await s.serve();
  assert.equal((await ask(s.socket, 'POST', '/hubs', {folder: s.root, open: 'tailscale'})).status, 200);
  const tailscaled = Number(s.net.said('tailscaled.pid'));
  first.child.kill('SIGKILL');
  await first.ended;
  assert.equal(existsSync(s.socket), true);
  for (let i = 0; i < 80 && alive(tailscaled); i++) await delay(100);
  assert.equal(alive(tailscaled), false);
  const second = await s.serve(['--terminal']);
  assert.deepEqual((await second.status()).hubs, []);
  assert.equal((await ask(s.socket, 'POST', '/hubs', {folder: s.root, open: 'tailscale'})).status, 200);
});

test('the address is set up a step at a time, as Tailscale asks, and each step is asked for once', {skip: noAddress}, async t => {
  const s = setup(t);
  s.net.not('signed-out');
  s.net.not('funnel-off');
  await s.serve();
  const signin = (await s.address('anywhere', 'Furuta Lab', 'signin')).body;
  assert.deepEqual(signin, {state: 'signin', url: 'https://login.tailscale.com/a/1234abcd'});
  assert.deepEqual((await s.address('anywhere', 'Furuta Lab', 'signin')).body, signin);
  s.net.done('signed-out');
  const allow = (await s.address('anywhere', 'Furuta Lab', 'allow')).body;
  assert.deepEqual(allow, {state: 'allow', url: 'https://login.tailscale.com/f/funnel?node=n1', account: 'ada@example.com'});
  s.net.done('funnel-off');
  const ready = (await s.address('anywhere', 'Furuta Lab', 'ready')).body;
  assert.deepEqual(ready, {state: 'ready', address: 'https://furuta-lab.' + domain, account: 'ada@example.com'});
  assert.deepEqual(s.net.ran(), [
    'serve reset',
    'up --hostname=furuta-lab --accept-dns=false',
    'funnel --bg --https=443 unix:' + join(s.run, 'serve-anywhere.sock'),
  ]);
  // the name stays whatever hub is asked for later
  s.net.not('signed-out');
  assert.equal((await s.address('anywhere', 'Another', 'signin')).status, 200);
  assert.equal(s.net.ran().at(-1), 'up --hostname=furuta-lab --accept-dns=false');
});

test('a listed hub says what to run while Tailscale waits for a sign-in, and is served as soon as it is done', {
  skip: noAddress,
}, async t => {
  const s = setup(t);
  s.net.not('signed-out');
  mkdirSync(join(s.home, 'shared'), {recursive: true});
  writeFileSync(
    join(s.home, 'shared', 'hubs.json'),
    JSON.stringify({version: 1, hubs: [{id: 'h_test', folder: s.root, open: 'tailscale', address: ''}]}),
  );
  const service = await s.serve();
  const [hub] = (await service.status()).hubs;
  assert.deepEqual([hub.running, hub.error], [false, 'Tailscale waits for you: run `paperboat share` to see what it asks.']);
  assert.equal((await s.address('tailscale', 'Test', 'signin')).status, 200);
  s.net.done('signed-out');
  await s.address('tailscale', 'Test', 'ready');
  // at once, not at the next try in half a minute
  for (let i = 0; i < 100 && !(await service.status()).hubs[0].running; i++) await delay(100);
  assert.ok((await service.status()).hubs[0].running);
});

for (const [from, to] of [
  ['tailscale', 'anywhere'],
  ['anywhere', 'tailscale'],
] as const)
  test(`the only shared hub keeps its address when it goes from ${from} to ${to}`, {skip: noAddress}, async t => {
    const s = setup(t);
    const service = await s.serve();
    const share = (open: string) => ask(s.socket, 'POST', '/hubs', {folder: s.root, open});
    const funnel = (open: string) => (open === 'anywhere' ? {['furuta.' + domain + ':443']: true} : {});
    assert.equal((await share(from)).body.address, here);
    const cookie = (await s.comeIn(here, 'h_test'))!;
    for (const open of [to, from, to]) {
      // as the command does: the address is asked for first
      await s.address(open, 'Test', 'ready');
      assert.equal((await share(open)).body.address, here);
      assert.deepEqual(Object.keys(s.net.serve().Web!), ['furuta.' + domain + ':443']);
      assert.deepEqual(s.net.serve().AllowFunnel, funnel(open));
      assert.equal((await s.send(here, '/h/h_test/auth/session', {cookie})).status, 200);
    }
    service.child.kill();
    await service.ended;
    const next = await s.serve();
    assert.deepEqual(
      (await next.status()).hubs.map(hub => [hub.open, hub.address, hub.running]),
      [[to, here, true]],
    );
    assert.deepEqual(s.net.serve().AllowFunnel, funnel(to));
  });

test('with other hubs shared, a hub that is open to others than before goes to the other address', {skip: noAddress}, async t => {
  const s = setup(t);
  const service = await s.serve();
  const other = hubFolder(s.dir, 'h_other', 'Other');
  for (const folder of [s.root, other]) assert.equal((await ask(s.socket, 'POST', '/hubs', {folder, open: 'anywhere'})).status, 200);
  assert.equal((await ask(s.socket, 'POST', '/hubs', {folder: s.root, open: 'tailscale'})).body.address, also);
  assert.deepEqual((await service.status()).hubs.map(hub => [hub.id, hub.open, hub.address]).sort(), [
    ['h_other', 'anywhere', here],
    ['h_test', 'tailscale', also],
  ]);
  assert.deepEqual(s.net.serve().AllowFunnel, {['furuta.' + domain + ':443']: true});
  // and once it is alone it keeps the address it has then
  assert.equal((await ask(s.socket, 'DELETE', '/hubs/h_other')).status, 204);
  assert.equal((await ask(s.socket, 'POST', '/hubs', {folder: s.root, open: 'anywhere'})).body.address, also);
  assert.deepEqual(Object.keys(s.net.serve().Web!), ['furuta.' + domain + ':8443']);
  assert.deepEqual(s.net.serve().AllowFunnel, {['furuta.' + domain + ':8443']: true});
});

test('a hub open to the Tailscale network alone is not reached from the internet', {skip: noAddress}, async t => {
  const s = setup(t);
  await s.serve();
  const other = hubFolder(s.dir, 'h_other', 'Other');
  assert.equal((await ask(s.socket, 'POST', '/hubs', {folder: s.root, open: 'tailscale'})).status, 200);
  assert.equal((await ask(s.socket, 'POST', '/hubs', {folder: other, open: 'anywhere'})).status, 200);
  assert.deepEqual(s.net.serve().AllowFunnel, {['furuta.' + domain + ':8443']: true});
  const cookie = (await s.comeIn(here, 'h_test'))!;
  assert.equal((await s.send(here, '/h/h_test/auth/session', {cookie})).status, 200);
  assert.equal((await s.send(also, '/h/h_test/auth/session', {cookie})).status, 401);
  const link: string = (await ask(s.socket, 'POST', '/hubs/h_test/host-link')).body.link;
  assert.deepEqual((await s.send(also, '/join/look', {json: {code: link.split('#')[1]}})).said, {state: 'off'});
  // and the last hub of a way of sharing takes its address away
  assert.equal((await ask(s.socket, 'DELETE', '/hubs/h_other')).status, 204);
  assert.deepEqual(s.net.serve().AllowFunnel, {});
  assert.equal(s.net.ran().at(-1), 'funnel --https=8443 off');
});

test('tailscaled runs in a network that pasta keeps apart, and is not run where that is not shown', {skip: noAddress}, async t => {
  const s = setup(t);
  await s.serve();
  assert.equal((await s.address('tailscale', 'Test', 'ready')).status, 200);
  const told = s.net.said('pasta.args')!.split('\n');
  const before = told.slice(0, told.indexOf('--')).join(' ');
  assert.equal(before, '--config-net --quiet --foreground -t none -u none -T none -U none --no-map-gw --dns-forward 169.254.1.53');
  assert.equal(s.net.said('mounted'), '--bind ' + join(s.run, 'resolv.conf') + ' /etc/resolv.conf\n');
  assert.equal(
    s.net.said('tailscaled.args'),
    [
      '--tun=userspace-networking',
      '--statedir=' + join(s.home, 'shared', 'tailscale'),
      '--socket=' + join(s.run, 'tailscaled.sock'),
      '--port=0',
    ].join('\n'),
  );
  for (const [name, of] of [
    ['forwards', /./],
    ['unknown', /unrecognized option/],
  ] as const) {
    const other = setup(t);
    other.net.not(name);
    const service = await other.serve();
    const reply = await ask(other.socket, 'POST', '/address', {open: 'tailscale', name: 'Test'});
    assert.deepEqual(reply, {
      status: 409,
      body: {
        error:
          'pasta, which keeps Paperboat’s Tailscale apart from the rest of this computer, isn’t installed or can’t do that here. Install the package passt, or update it.',
      },
    });
    assert.equal(other.net.said('tailscaled.pid'), undefined);
    assert.match(service.err(), name === 'unknown' ? of : /^$/);
    // nothing of it is shared either
    assert.equal((await ask(other.socket, 'POST', '/hubs', {folder: other.root, open: 'tailscale'})).status, 409);
  }
});

test('a Tailscale that ends is a fault: the service ends with it and says so', {skip: noAddress}, async t => {
  const s = setup(t);
  const service = await s.serve();
  assert.equal((await ask(s.socket, 'POST', '/hubs', {folder: s.root, open: 'tailscale'})).status, 200);
  process.kill(Number(s.net.said('tailscaled.pid')), 'SIGKILL');
  assert.equal(await service.ended, 1);
  assert.match(service.err(), /paperboat share: Tailscale ended\n$/);
  assert.equal(alive(Number(s.said('malachite.pid'))), false);
});

test('a node that goes by another name serves its hubs there, with links of the new name', {skip: noAddress}, async t => {
  const s = setup(t);
  const service = await s.serve();
  const other = hubFolder(s.dir, 'h_other', 'Other');
  for (const folder of [s.root, other]) assert.equal((await ask(s.socket, 'POST', '/hubs', {folder, open: 'tailscale'})).status, 200);
  const before = Number(s.said('malachite.pid'));
  s.net.rename('lab');
  const there = 'https://lab.' + domain;
  assert.equal((await s.address('tailscale', 'Test', 'ready')).body.address, there);
  const served = async () => (await service.status()).hubs.filter(hub => hub.running && hub.address === there).length;
  for (let i = 0; i < 100 && (await served()) < 2; i++) await delay(100);
  assert.equal(await served(), 2);
  for (const hub of ['h_test', 'h_other']) assert.ok(await s.comeIn(there, hub));
  assert.deepEqual(
    listed(s.home).hubs.map((hub: {address: string}) => hub.address),
    [there, there],
  );
  assert.equal(alive(before), false);
});

/** A service with a hub for the Tailscale network, which lets an address that was asked for go after `asked`. */
async function withAHub(t: TestContext, asked = '600') {
  const s = setup(t);
  const service = await s.serve([], {PAPERBOAT_SHARE_ASKED_MS: asked});
  const other = hubFolder(s.dir, 'h_other', 'Other');
  assert.equal((await ask(s.socket, 'POST', '/hubs', {folder: other, open: 'tailscale'})).status, 200);
  const funnels = () => s.net.ran().filter(line => line.startsWith('funnel --bg')).length;
  return {...s, service, funnels};
}

test('Funnel that waits for a yes is not switched on once nothing asks for it', {skip: noAddress}, async t => {
  const s = await withAHub(t);
  s.net.not('funnel-off');
  await s.address('anywhere', 'Test', 'allow');
  // while the command asks, it stays asked for
  for (let i = 0; i < 8; i++) {
    await delay(150);
    assert.equal((await ask(s.socket, 'POST', '/address', {open: 'anywhere', name: 'Test'})).body.state, 'allow');
  }
  assert.equal(s.funnels(), 1);
  await delay(1500); // the command was stopped
  s.net.done('funnel-off'); // and the yes comes later
  await delay(500);
  assert.deepEqual(Object.keys(s.net.serve().Web!), ['furuta.' + domain + ':443']);
  assert.deepEqual(s.net.serve().AllowFunnel, {});
});

test('Funnel that was switched on for a share that never came goes off', {skip: noAddress}, async t => {
  const s = await withAHub(t);
  await s.address('anywhere', 'Test', 'ready');
  assert.deepEqual(s.net.serve().AllowFunnel, {['furuta.' + domain + ':8443']: true});
  // what is looked at, not the command that is noted before it has taken anything away
  for (let i = 0; i < 100 && Object.keys(s.net.serve().AllowFunnel ?? {}).length; i++) await delay(100);
  assert.deepEqual(s.net.serve().AllowFunnel, {});
  assert.deepEqual(Object.keys(s.net.serve().Web!), ['furuta.' + domain + ':443']);
});

test('a share that fails takes its Funnel with it at once, and one that waits for a yes too', {skip: noAddress}, async t => {
  const s = await withAHub(t, '60000');
  const engine = join(s.home, 'apps', 'simplicial', 'bin', 'simplicial-engine');
  const share = () => ask(s.socket, 'POST', '/hubs', {folder: s.root, open: 'anywhere'});
  renameSync(engine, engine + '.away');
  await s.address('anywhere', 'Test', 'ready');
  assert.equal((await share()).status, 409);
  assert.deepEqual(s.net.serve().AllowFunnel, {});
  // where Funnel isn't switched on for the network there is nothing to take back, and `funnel off` is not run
  s.net.not('funnel-off');
  const ran = s.net.ran().length;
  assert.equal((await share()).status, 409);
  assert.equal(
    s.net
      .ran()
      .slice(ran)
      .filter(line => line.endsWith(' off')).length,
    0,
  );
  s.net.done('funnel-off');
  await delay(500);
  assert.deepEqual(s.net.serve().AllowFunnel, {});
});

test('tailscaled’s log is this user’s alone and keeps its last part', {skip: noAddress}, async t => {
  const s = setup(t);
  s.net.not('chatty');
  await s.serve();
  await s.address('tailscale', 'Test', 'ready');
  const log = join(s.home, 'shared', 'tailscale', 'tailscaled.log');
  // it is cut while tailscaled runs, a moment after it has grown: emptied, then given its last part
  const cut = () => statSync(log).size <= 1024 * 1024 && readFileSync(log, 'utf8').endsWith('the last line\n');
  for (let i = 0; i < 100 && !cut(); i++) await delay(100);
  assert.ok(statSync(log).size <= 1024 * 1024);
  assert.ok(readFileSync(log, 'utf8').endsWith('the last line\n'));
  assert.equal(statSync(log).mode & 0o777, 0o600);
});

test('a Tailscale that does not start says why, and where its log is', {skip: noAddress}, async t => {
  const s = setup(t);
  s.net.not('broken');
  await s.serve();
  const reply = await ask(s.socket, 'POST', '/address', {open: 'tailscale', name: 'Test'});
  const log = join(s.home, 'shared', 'tailscale', 'tailscaled.log');
  assert.deepEqual(reply, {
    status: 409,
    body: {error: 'Paperboat’s Tailscale didn’t start: getLocalBackend error: …: permission denied. Its log is ' + log + '.'},
  });
  assert.match(readFileSync(log, 'utf8'), /logger closing down\n$/);
});

test('a Tailscale too old to serve a socket says which one is needed, and the newer one is taken once it is there', {
  skip: noAddress,
}, async t => {
  const s = setup(t);
  s.net.not('old');
  await s.serve();
  const reply = await ask(s.socket, 'POST', '/address', {open: 'tailscale', name: 'Test'});
  assert.deepEqual(reply, {
    status: 409,
    body: {error: 'Tailscale on this computer is too old: Paperboat needs 1.94 or newer. Update the package tailscale.'},
  });
  assert.deepEqual(s.net.ran(), ['serve reset']);
  const before = Number(s.net.said('tailscaled.pid'));
  assert.equal(alive(before), false);
  s.net.done('old');
  await s.address('tailscale', 'Test', 'ready');
  assert.notEqual(Number(s.net.said('tailscaled.pid')), before);
});

// `paperboat hub new` and `hub remove`, which the service runs for New hub…: what they were asked is written down.
function paperboat(s: ReturnType<typeof setup>) {
  const file = join(s.dir, 'paperboat'),
    log = join(s.dir, 'seen', 'paperboat'),
    hold = join(s.dir, 'seen', 'hold-new');
  writeFileSync(
    file,
    `#!/usr/bin/env node
const fs = require('node:fs');
const args = process.argv.slice(2);
fs.appendFileSync(${JSON.stringify(log)}, args.join(' ') + '\\n');
if (args[1] === 'new') {
  // held while the test says so, and not for ever
  for (const end = Date.now() + 20_000; fs.existsSync(${JSON.stringify(hold)}) && Date.now() < end; )
    Atomics.wait(new Int32Array(new SharedArrayBuffer(4)), 0, 0, 20);
  const folder = args[args.indexOf('--in') + 1];
  fs.mkdirSync(folder + '/.paperboat');
  fs.writeFileSync(folder + '/.paperboat/hub.json', JSON.stringify({id: 'h_' + Buffer.from(args[2]).toString('hex'), name: args[2]}));
} else if (args[1] !== 'remove') process.exit(1);
`,
    {mode: 0o755},
  );
  return {env: {PAPERBOAT_BIN: file, HOME: s.dir}, ran: () => (s.said('paperboat') ?? '').split('\n').filter(Boolean)};
}

/** The service with `hub` shared, and its host signed in as Ada. */
async function hostOfOne(t: TestContext) {
  const s = setup(t);
  const stand = paperboat(s);
  const service = await s.serve([], stand.env);
  assert.equal((await ask(s.socket, 'POST', '/hubs', {folder: s.root, open: 'tailscale'})).status, 200);
  const cookie = await s.comeIn(here, 'h_test');
  const make = (name: string) => s.send(here, '/h/h_test/auth/hubs', {json: {name}, cookie});
  return {...s, stand, service, cookie, make};
}

test('the host makes a hub: in ~/Hubs, shared as the one it was asked through, and theirs by a code that works once', {
  skip: noAddress,
}, async t => {
  const s = await hostOfOne(t);
  const folder = join(s.dir, 'Hubs', 'Pump Study');
  const made = await s.make('Pump Study');
  assert.equal(made.status, 200, JSON.stringify(made.said));
  const {id, name, url, code: joins} = made.said;
  assert.deepEqual([name, url], ['Pump Study', `${here}/h/${id}/`]);
  assert.deepEqual(s.stand.ran(), [`hub new Pump Study --in ${folder} --json`]);
  assert.deepEqual(
    (await s.service.status()).hubs.map(hub => [hub.name, hub.folder, hub.open, hub.running]),
    [
      ['Test', s.root, 'tailscale', true],
      ['Pump Study', folder, 'tailscale', true],
    ],
  );
  assert.deepEqual(
    listed(s.home).hubs.map((hub: {folder: string}) => hub.folder),
    [s.root, folder],
  );
  // whatever name their computer gives with it, they are the host that was made: one person
  const join_ = () => s.send(here, '/join', {json: {code: joins, name: 'Somebody Else'}});
  const first = await join_();
  assert.equal(first.status, 200);
  const {said} = await s.send(here, `/h/${id}/auth/people`, {cookie: first.cookie});
  assert.deepEqual(
    said.people.map((p: {name: string; role: string}) => [p.name, p.role]),
    [['Ada', 'host']],
  );
  assert.equal((await join_()).status, 409);
  // and the code is in no log
  assert.ok(!(s.service.err() + s.service.out()).includes(joins));
});

test('what is there already is refused, hub or not, and two made at once with one name give one hub', {skip: noAddress}, async t => {
  const s = await hostOfOne(t);
  mkdirSync(join(s.dir, 'Hubs', 'Mine'), {recursive: true});
  writeFileSync(join(s.dir, 'Hubs', 'Mine', 'notes.md'), 'kept');
  const there = await s.make('Mine');
  assert.deepEqual(
    [there.status, there.said],
    [409, {error: 'There is already something at ~/Hubs/Mine on the server. Pick another name.'}],
  );
  assert.equal(readFileSync(join(s.dir, 'Hubs', 'Mine', 'notes.md'), 'utf8'), 'kept');
  assert.deepEqual(s.stand.ran(), []);
  const both = await Promise.all([s.make('Twice'), s.make('Twice')]);
  assert.deepEqual(both.map(one => one.status).sort(), [200, 409]);
  assert.deepEqual(
    (await s.service.status()).hubs.map(hub => hub.name),
    ['Test', 'Twice'],
  );
});

test('a hub that can’t be shared leaves no folder and no place in the lists, and the hubs there go on', {skip: noAddress}, async t => {
  const s = await hostOfOne(t);
  writeFileSync(join(s.dir, 'seen', 'break-engine'), '');
  const made = await s.make('Pump Study');
  assert.deepEqual([made.status, made.said], [500, {error: 'The server couldn’t make the hub. Its log says why.'}]);
  const folder = join(s.dir, 'Hubs', 'Pump Study');
  assert.deepEqual(s.stand.ran(), [`hub new Pump Study --in ${folder} --json`, `hub remove ${folder} --json`]);
  // ~/Hubs was made for it, and goes with it
  assert.ok(!existsSync(join(s.dir, 'Hubs')));
  assert.deepEqual(
    (await s.service.status()).hubs.map(hub => [hub.name, hub.running]),
    [['Test', true]],
  );
  assert.equal(listed(s.home).hubs.length, 1);
  assert.equal((await s.send(here, '/h/h_test/auth/session', {cookie: s.cookie})).status, 200);
});

// an update restarts the service: the system asks it to end, whatever it is doing
for (const breaks of [false, true])
  test(`a share that ends while a hub is being made ${breaks ? 'takes back one that can’t be shared' : 'makes it first'}`, {
    skip: noAddress,
  }, async t => {
    const s = await hostOfOne(t);
    const hold = join(s.dir, 'seen', 'hold-new'),
      folder = join(s.dir, 'Hubs', 'Pump Study');
    writeFileSync(hold, '');
    if (breaks) writeFileSync(join(s.dir, 'seen', 'break-engine'), '');
    const making = s.make('Pump Study');
    for (let i = 0; i < 100 && !s.stand.ran().length; i++) await delay(50);
    assert.equal(s.stand.ran().length, 1);
    s.service.child.kill('SIGTERM');
    await delay(500);
    assert.equal(s.service.child.exitCode, null);
    // one asked for now is not begun
    const late = s.make('Second');
    await delay(300);
    rmSync(hold);
    assert.equal((await making).status, breaks ? 500 : 200);
    assert.deepEqual((await late).said, {error: 'The share on the server is ending just now. Try again in a moment.'});
    assert.equal(await s.service.ended, 0);
    assert.equal(existsSync(folder), !breaks);
    assert.deepEqual(
      listed(s.home).hubs.map((hub: {folder: string}) => hub.folder),
      breaks ? [s.root] : [s.root, folder],
    );
    rmSync(join(s.dir, 'seen', 'break-engine'), {force: true});
    const next = await s.serve([], s.stand.env);
    assert.deepEqual(
      (await next.status()).hubs.map(hub => [hub.name, hub.running]),
      breaks
        ? [['Test', true]]
        : [
            ['Test', true],
            ['Pump Study', true],
          ],
    );
  });
