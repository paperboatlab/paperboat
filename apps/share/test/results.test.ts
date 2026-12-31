// A guest's results files in a shared hub, end to end: the gateway, an app server behind it with the kit's relay, and
// the built pbr service (PAPERBOAT_PBR_BIN, else build/paperboat-pbr). What a page on another computer does with a run
// (docs/pbr/api.md 1.1: opens, plots, edits, downloads, uploads, saves a kept one), and what it can't reach (6).
import '../../../scripts/own-folders.mts';
import {test, type TestContext} from 'node:test';
import assert from 'node:assert/strict';
import {spawn} from 'node:child_process';
import {once} from 'node:events';
import {copyFileSync, existsSync, mkdirSync, mkdtempSync, readdirSync, readFileSync, readlinkSync, realpathSync, rmSync} from 'node:fs';
import http from 'node:http';
import net, {type AddressInfo} from 'node:net';
import {hostname, tmpdir} from 'node:os';
import {join} from 'node:path';
import {setTimeout as delay} from 'node:timers/promises';
import {eventUpgrade, PBR_ROUTE, pbrRelay} from '@paperboatlab/ui/app-server';
import {gateway} from '../src/gateway.ts';
import {PeopleStore} from '../src/people.ts';

const service = process.env.PAPERBOAT_PBR_BIN || new URL('../../../build/paperboat-pbr', import.meta.url).pathname;
const skip = !existsSync(service) && !process.env.CI; // CI builds it, so there it is never left out
const host = '127.0.0.1';
const code = 'j'.repeat(25);

// what the tests read of the service's answers
type Answer = {
  path: string;
  id: string;
  title: string;
  tables: {id: string; rows: number}[];
  signals: {id: string; name?: string; unit: string}[];
  edits: {by: string; in_force: boolean}[];
  files: {path: string}[];
};

/** The service, as paperboatd starts it, in a home of its own. */
async function started(t: TestContext) {
  const tmp = realpathSync(mkdtempSync(join(tmpdir(), 'pb-share-pbr-')));
  const socket = join(tmp, 'pbr.sock');
  const env = {...process.env, HOME: tmp, PAPERBOAT_HOME: join(tmp, 'data'), PAPERBOAT_RUNTIME_DIR: tmp};
  const child = spawn(service, ['--socket', socket], {env, stdio: 'ignore'});
  t.after(async () => {
    if (child.exitCode === null && child.kill()) await once(child, 'exit');
    rmSync(tmp, {recursive: true, force: true});
  });
  const answers = () =>
    new Promise<boolean>(done => {
      const s = net.connect(socket, () => done(!!s.destroy())).on('error', () => done(false));
    });
  for (let i = 0; !(await answers()); i++) {
    assert.ok(i < 200 && child.exitCode === null, 'the service starts');
    await delay(50);
  }
  return {tmp, socket, pid: child.pid!};
}

/** Two hubs shared at one address, each with an app server that relays its pages' results on that hub's folder. */
async function shared(t: TestContext) {
  const {tmp, socket, pid} = await started(t);
  const relayed: string[] = [];
  const listen = async (server: http.Server) => {
    server.listen(0, host);
    await once(server, 'listening');
    t.after(() => {
      server.closeAllConnections();
      server.close();
    });
    return (server.address() as AddressInfo).port;
  };
  const hub = async (id: string) => {
    const root = join(tmp, id),
      token = id.repeat(32);
    mkdirSync(join(root, '.paperboat'), {recursive: true});
    const relay = pbrRelay(null, {
      folder: root,
      socket,
      spool: 'malachite-' + id,
      person: req => decodeURIComponent(String(req.headers['x-paperboat-person-name'])),
    });
    const handle = (req: http.IncomingMessage, res: http.ServerResponse) => {
      if (req.url?.startsWith(PBR_ROUTE)) relayed.push(req.method + ' ' + req.url);
      if (req.url === '/_paperboat/revoke') return void res.end();
      if (req.headers['x-paperboat-gateway'] !== token) return void res.writeHead(401).end();
      if (!relay(req, res)) res.writeHead(404).end();
    };
    // the results' events are read over a socket, which an app server hands to the same handler
    const app = http.createServer(handle).on('upgrade', (req, socket, head) => eventUpgrade(req, socket, head, handle));
    const other = http.createServer((_, res) => res.writeHead(404).end());
    return {
      root,
      id,
      name: 'Lab ' + id,
      token,
      ports: {malachite: await listen(app), simplicial: await listen(other)},
      readCode: () => code,
      people: PeopleStore.open(join(tmp, 'data'), id),
    };
  };
  const a = await hub('a'),
    b = await hub('b');
  // the gateway is told its address before it listens: this holds the port, and the gateway takes it over
  const held = http.createServer().listen(0, host);
  await once(held, 'listening');
  const origin = `http://${host}:${(held.address() as AddressInfo).port}`;
  const server = gateway([a, b], origin).listen(held);
  await once(server, 'listening');
  t.after(() => {
    server.closeAllConnections();
    server.close();
  });
  const signIn = async (id: string, name: string) => {
    const body = new URLSearchParams({name, code});
    const reply = await fetch(`${origin}/h/${id}/auth/sign-in`, {method: 'POST', headers: {origin}, body, redirect: 'manual'});
    assert.equal(reply.status, 303);
    return reply.headers.get('set-cookie')!.split(';')[0];
  };
  /** A page of hub `id` asks for a results route, as the kit's client does. */
  const ask = (id: string, cookie: string, route: string, body?: string | object, headers: Record<string, string> = {}) => {
    const [method, path] = route.split(' ');
    return fetch(`${origin}/h/${id}/malachite${PBR_ROUTE}${path}`, {
      method,
      redirect: 'manual',
      headers: {
        origin,
        cookie,
        'content-type': typeof body === 'string' ? 'text/csv' : 'application/json',
        'paperboat-pbr': '0',
        ...headers,
      },
      ...(body !== undefined && {body: typeof body === 'string' ? body : JSON.stringify(body)}),
    });
  };
  const ok = async (...asked: Parameters<typeof ask>) => {
    const answer = await ask(...asked);
    assert.ok(answer.ok, `${asked[2]}: ${answer.status} ${answer.ok ? '' : await answer.clone().text()}`);
    return answer;
  };
  const json = async (...asked: Parameters<typeof ask>) => (await ok(...asked)).json() as Promise<Answer>;
  /** A run that the app of hub `id` keeps for its pages (its spool, not a file of the hub): its path there. */
  const keep = async (id: string, cookie: string) => {
    const spool = 'root=spool:malachite-' + id,
      manifest = {title: 'Motor', origin: {app: 'malachite'}},
      table = {table: {id: 'main', unit: 's'}, signals: [{id: 'u', unit: 'V', type: 'f64', table: 'main'}]};
    const run = 'POST write/' + (await json(id, cookie, 'POST write?' + spool, {kind: 'results', name: 'motor', keep: 5, manifest})).id;
    await ok(id, cookie, `${run}/results/table?${spool}`, table);
    await ok(id, cookie, `${run}/results/rows?${spool}&table=main`, '0,1\n1,2\n');
    return (await json(id, cookie, `${run}/finish?${spool}`, {})).path;
  };
  /** A page of hub `id` reads a folder's events, as the kit's client does: over a socket. `open` once it is told that
   *  the stream is there, or false when it is refused; `closed` with the code it ends with. */
  const events = (id: string, cookie: string, dir = '') => {
    const at = `${origin.replace('http', 'ws')}/h/${id}/malachite${PBR_ROUTE}events?dir=${encodeURIComponent(dir)}`;
    const socket = new WebSocket(at, {headers: {origin, cookie}});
    t.after(() => socket.close());
    // a refused handshake is an error with no close in this Node
    const closed = new Promise<number>(done => {
      socket.addEventListener('close', e => done(e.code));
      socket.addEventListener('error', () => done(1006));
    });
    const open = new Promise<boolean>(done => {
      socket.addEventListener('message', () => done(true));
      void closed.then(() => done(false));
    });
    return {open, closed};
  };
  return {
    events,
    a,
    b,
    pid,
    origin,
    relayed,
    signIn,
    ask,
    ok,
    json,
    keep,
  };
}

/** Every route the API has, `<method> <path>`, as docs/pbr/api.md lists them. */
function routes() {
  const api = readFileSync(new URL('../../../docs/pbr/api.md', import.meta.url), 'utf8');
  const listed = [...api.matchAll(/`(GET|POST|PUT|PATCH|DELETE) ([a-z][a-z/{}]*)/g)].map(m => `${m[1]} ${m[2].replace('{id}', 'w1')}`);
  return [...new Set(listed)];
}

test('no results route is answered before a guest has signed in to that hub', {skip}, async t => {
  const {relayed, signIn, ask} = await shared(t);
  const all = routes();
  for (const known of ['GET hello', 'POST roots', 'GET results/thin', 'PUT write/w1/part', 'PATCH file', 'POST import', 'GET events'])
    assert.ok(all.includes(known), known);
  const other = await signIn('b', 'Grace');
  for (const cookie of ['', 'pb_a=' + '0'.repeat(64), other])
    for (const route of all) {
      const answer = await ask('a', cookie, route + '?path=runs/step.pbr', /^GET/.test(route) ? undefined : {});
      assert.equal(answer.status, 401, `${route} with ${cookie ? 'another cookie' : 'no cookie'}`);
      assert.equal(await answer.text(), '{}');
    }
  assert.deepEqual(relayed, [], 'nothing reached an app server');
});

test('a guest uploads a file, plots it, edits it as themselves, downloads it, and saves a kept run', {skip}, async t => {
  const {a, relayed, signIn, ask, ok, json, keep} = await shared(t);
  const cookie = await signIn('a', 'Ada Lovelace');

  // from the computer the browser is on: the body, not a path
  const made = await json('a', cookie, 'POST import?as=csv&name=step', 't (s),w (rad/s)\n0,0\n1,60\n2,90\n');
  const {path} = made;
  assert.match(path, /^runs\/step.*\.pbr$/);
  assert.ok(existsSync(join(a.root, path)));
  const file = 'path=' + encodeURIComponent(path);

  const {tables, signals} = await json('a', cookie, 'GET results/signals?' + file);
  assert.deepEqual([tables[0].rows, signals[0].name ?? signals[0].id, signals[0].unit], [3, 'w', 'rad/s']);
  const plotted = await ok('a', cookie, `GET results/rows?${file}&table=${tables[0].id}&as=csv`);
  assert.deepEqual((await plotted.text()).trim().split('\n').slice(-3), ['0,0', '1,60', '2,90']);
  const thin = await ok('a', cookie, `GET results/thin?${file}&table=${tables[0].id}&buckets=10`);
  assert.ok((await thin.arrayBuffer()).byteLength > 0);

  // the mark has the guest's name at this computer, whoever the page says it is
  const etag = (await ok('a', cookie, 'GET manifest?' + file)).headers.get('etag')!;
  const edit = {app: 'malachite', ops: [{op: 'set_signal', signal: signals[0].id, unit: 'rpm'}]};
  assert.equal((await ask('a', cookie, 'POST edit?' + file, edit, {'if-match': '"sha256:0"'})).status, 412);
  await ok('a', cookie, 'POST edit?' + file, edit, {'if-match': etag, 'x-paperboat-person-name': 'Somebody'});
  const {edits} = await json('a', cookie, 'GET edits?' + file);
  assert.deepEqual([edits.length, edits[0].by, edits[0].in_force], [1, 'Ada Lovelace@' + hostname(), true]);

  const download = await ok('a', cookie, `GET export?${file}&as=csv`);
  assert.match(download.headers.get('content-disposition') ?? '', /^attachment; filename=".*\.csv"/);
  assert.match(await download.text(), /w \(rpm\)[\s\S]*1,60\n2,90\n$/);

  // a run that the app kept for its pages, saved into the hub
  const kept = await keep('a', cookie);
  const {files} = await json('a', cookie, 'GET find?deep=true');
  assert.deepEqual(
    files.map(f => f.path),
    [path],
    'a kept run is not in the hub',
  );
  const save = {app: 'malachite', source: {spool: 'malachite-a', run: kept}, to: {path: 'runs/motor.pbr'}};
  await ok('a', cookie, 'POST subset', save);
  assert.equal((await json('a', cookie, 'GET head?path=runs/motor.pbr')).title, 'Motor');
  assert.ok(existsSync(join(a.root, 'runs/motor.pbr')));
  assert.ok(relayed.length > 10);
});

test('a guest reaches the hub that is shared and nothing else, and nothing once signed out', {skip}, async t => {
  const {a, b, origin, relayed, signIn, ask, ok, json, keep, events} = await shared(t);
  const cookie = await signIn('a', 'Ada'),
    theirs = await signIn('b', 'Grace');
  const {path} = await json('a', cookie, 'POST import?as=csv&name=step', 't,w\n0,0\n');
  mkdirSync(join(b.root, 'runs'));
  copyFileSync(join(a.root, path), join(b.root, 'runs/theirs.pbr'));
  copyFileSync(join(a.root, path), join(a.root, '.paperboat/own.pbr'));
  await ok('b', theirs, 'GET head?path=runs/theirs.pbr'); // so the service has a root there

  const status = async (route: string, body?: object) => (await ask('a', cookie, route, body)).status;
  for (const root of ['', '&root=r1', '&root=r2', '&root=' + encodeURIComponent(b.root)])
    assert.equal(await status('GET head?path=runs/theirs.pbr' + root), 404, 'in this hub there is no such file' + root);
  for (const out of ['../b/runs/theirs.pbr', join(b.root, 'runs/theirs.pbr'), '.paperboat/own.pbr'])
    assert.equal(await status('GET head?path=' + encodeURIComponent(out)), 400, out);
  for (const route of ['GET roots', 'POST roots', 'DELETE roots/r1'])
    assert.equal(await status(route, /^GET/.test(route) ? undefined : {dir: '/'}), 403, route);

  // the runs another app or hub keeps: such a root is as none, and in a body it is refused
  const kept = await keep('b', theirs),
    run = 'path=' + encodeURIComponent(kept),
    there = '&root=spool:malachite-b';
  const {files} = await json('a', cookie, 'GET find?deep=true' + there);
  assert.deepEqual(
    files.map(f => f.path),
    [path],
  );
  assert.equal(await status(`GET head?${run}${there}`), 404);
  assert.ok(!(await ask('a', cookie, `DELETE runs?${run}${there}`)).ok);
  const taken = {app: 'malachite', source: {spool: 'malachite-b', run: kept}, to: {path: 'x.pbr'}};
  assert.equal(await status('POST subset', taken), 403);
  assert.equal((await json('b', theirs, `GET head?${run}${there}`)).title, 'Motor', 'it is still there');
  assert.deepEqual(readdirSync(b.root).sort(), ['.paperboat', 'runs']);

  // a folder's events are this hub's alone
  assert.equal(await events('a', cookie, '..').closed, 4400);
  assert.equal(await events('b', cookie).open, false);

  // signing out ends what is open, and closes the way in
  const stream = events('a', cookie);
  assert.equal(await stream.open, true);
  await fetch(origin + '/h/a/auth/sign-out', {method: 'POST', headers: {origin, cookie}, redirect: 'manual'});
  await stream.closed;
  const before = relayed.length;
  assert.equal(await status('GET head?path=' + encodeURIComponent(path)), 401);
  assert.equal(await events('a', cookie).open, false);
  assert.equal(relayed.length, before);
});

test('the results service has no network socket', {skip: skip || (process.platform !== 'linux' && 'Linux lists them')}, async t => {
  const {pid, signIn, json} = await shared(t);
  await json('a', await signIn('a', 'Ada'), 'GET hello'); // after it has answered a page
  const sockets = readdirSync(`/proc/${pid}/fd`)
    .map(fd => {
      try {
        return /^socket:\[(\d+)\]$/.exec(readlinkSync(`/proc/${pid}/fd/${fd}`))?.[1];
      } catch {
        return undefined; // closed since
      }
    })
    .filter(inode => inode !== undefined);
  assert.ok(sockets.length, 'it has its own socket');
  for (const kind of ['tcp', 'tcp6', 'udp', 'udp6', 'raw', 'raw6']) {
    const table = `/proc/${pid}/net/${kind}`;
    if (!existsSync(table)) continue; // no IPv6 here
    const inodes = readFileSync(table, 'utf8')
      .split('\n')
      .slice(1)
      .map(line => line.trim().split(/\s+/)[9]);
    assert.deepEqual(
      sockets.filter(s => inodes.includes(s)),
      [],
      kind,
    );
  }
});
