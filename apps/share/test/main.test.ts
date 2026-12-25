// What `paperboat share` gives the apps it starts, with and without --run-code and with the settings that are gone:
// the real entry, with stand-ins for the installed apps that say what they were given.
import {test, type TestContext} from 'node:test';
import assert from 'node:assert/strict';
import {spawn} from 'node:child_process';
import {once} from 'node:events';
import {chmodSync, existsSync, mkdirSync, mkdtempSync, readFileSync, realpathSync, rmSync, writeFileSync} from 'node:fs';
import http from 'node:http';
import net from 'node:net';
import {tmpdir} from 'node:os';
import {dirname, join} from 'node:path';
import type {Duplex} from 'node:stream';
import {fileURLToPath} from 'node:url';

import {findShare} from '@paperboatlab/collab/share';

// a stand-in's server says which process it is
const pidTo = (file: string) => `require('node:fs').writeFileSync(${JSON.stringify(file)}, String(process.pid));\n`;
const listen = (status: number) =>
  `const port = Number(process.argv[process.argv.indexOf('--port') + 1]);
require('node:http').createServer((q, r) => r.writeHead(${status}).end()).listen(port, '127.0.0.1');`;

// The module an installed Articula brings, in place of the real one: it answers with who it was told is asking and what
// reached it. `open` is its answer to a request from nobody.
const articulaModule = (seen: string, open: number) => `import fs from 'node:fs';
import http from 'node:http';
export const sharesTheHub = true;
export async function mountShared(root, grant, authenticate) {
  fs.writeFileSync(${JSON.stringify(join(seen, 'articula'))}, JSON.stringify({root, grant}));
  const server = http.createServer((q, r) => {
    const person = authenticate(q);
    if (!person) return r.writeHead(${open}).end();
    r.end(JSON.stringify({person, url: q.url, headers: q.headers}));
  });
  server.on('upgrade', (q, socket) => {
    socket.on('error', () => socket.destroy());
    if (!authenticate(q)) return socket.end('HTTP/1.1 401 Unauthorized\\r\\nConnection: close\\r\\n\\r\\n');
    socket.write('HTTP/1.1 101 Switching Protocols\\r\\nConnection: Upgrade\\r\\nUpgrade: websocket\\r\\nSec-WebSocket-Accept: x\\r\\n\\r\\n');
    socket.write(JSON.stringify({url: q.url, headers: q.headers}) + '\\n');
  });
  await new Promise(done => server.listen(0, '127.0.0.1', done));
  const close = () => {
    fs.writeFileSync(${JSON.stringify(join(seen, 'closed'))}, 'closed');
    server.closeAllConnections();
    server.close();
    throw Error('a module that fails on the way out');
  };
  return {port: server.address().port, close};
}
`;

type More = {articula?: number; example?: boolean};
// 'new' shares the hub; 'leaves' is one that can also leave a file type to another app.
type Julix = 'leaves' | 'new' | 'old';
function installed(julix: Julix, more: More) {
  const dir = realpathSync(mkdtempSync(join(tmpdir(), 'share-')));
  const remove = () => rmSync(dir, {recursive: true, force: true});
  const home = join(dir, 'home'),
    root = join(dir, 'hub'),
    seen = join(dir, 'seen');
  const put = (file: string, text: string, mode?: number) => {
    mkdirSync(join(home, 'apps', file, '..'), {recursive: true});
    writeFileSync(join(home, 'apps', file), text);
    if (mode) chmodSync(join(home, 'apps', file), mode);
  };
  mkdirSync(root);
  mkdirSync(seen);
  put(
    'malachite/server/hub.ts',
    "export const peek = () => ({id: 'h_test', name: 'Test'});\n" +
      `export const exampleAbove = () => ${more.example ? "'An example'" : 'undefined'};\n`,
  );
  if (more.articula) put('articula/share/gateway.mjs', articulaModule(seen, more.articula));
  put(
    'malachite/server/shareCode.ts',
    "export const ensureCode = () => 'j'.repeat(25);\nexport const readCode = ensureCode;\n" +
      "export const spoken = (code: string) => code;\nexport const codeFile = () => 'code';\n",
  );
  put(
    'malachite/server/main.ts',
    `import fs from 'node:fs';
import http from 'node:http';
fs.writeFileSync(${JSON.stringify(join(seen, 'cells'))}, process.env.PAPERBOAT_SHARE_CELLS ?? 'none');
fs.writeFileSync(${JSON.stringify(join(seen, 'malachite.pid'))}, String(process.pid));
http.createServer((q, r) => r.writeHead(403).end()).listen(Number(process.argv[process.argv.indexOf('--port') + 1]), '127.0.0.1');
`,
  );
  // Simplicial's server writes down what it is told of running code
  const told = `require('node:fs').writeFileSync(${JSON.stringify(join(seen, 'engine'))}, process.env.PAPERBOAT_SHARE_RUN_CODE ?? 'none');\n`;
  put('simplicial/bin/simplicial-engine', '#!/usr/bin/env node\n' + pidTo(join(seen, 'engine.pid')) + told + listen(403), 0o755);
  put('simplicial/bin/paperboat-scratchpad', '#!/usr/bin/env node\n' + pidTo(join(seen, 'scratchpad.pid')) + listen(403), 0o755);
  put(
    'julix/server/gateway.ts',
    `import fs from 'node:fs';
import http from 'node:http';
${julix === 'old' ? '' : 'export const sharesTheHub = true;'}
${julix === 'leaves' ? 'export const leaves = true;' : ''}
export async function mountShared(root: string, grant: unknown) {
  fs.writeFileSync(${JSON.stringify(join(seen, 'grant'))}, JSON.stringify(grant));
  const server = http.createServer((q, r) => r.writeHead(401).end()).listen(0, '127.0.0.1');
  await new Promise(done => server.once('listening', done));
  return {port: (server.address() as {port: number}).port, scripts: () => [], close: () => server.close()};
}
`,
  );
  const said = (file: string) => (existsSync(join(seen, file)) ? readFileSync(join(seen, file), 'utf8') : undefined);
  return {home, root, run: join(dir, 'run'), said, remove};
}

type Env = NodeJS.ProcessEnv | (() => Promise<NodeJS.ProcessEnv>);
async function start(t: TestContext, args: string[] = [], env: Env = {}, julix: Julix = 'new', more: More = {}) {
  const apps = installed(julix, more);
  const probe = net.createServer().listen(0, '127.0.0.1');
  await once(probe, 'listening');
  const port = (probe.address() as net.AddressInfo).port;
  probe.close();
  await once(probe, 'close');
  const clean = {...process.env};
  for (const name of ['PAPERBOAT_SHARE_JULIX', 'PAPERBOAT_SHARE_CELLS', 'PAPERBOAT_BIN']) delete clean[name];
  const child = spawn(process.execPath, [fileURLToPath(new URL('../src/main.ts', import.meta.url)), apps.root, ...args], {
    env: {
      ...clean,
      PAPERBOAT_RUNTIME_DIR: apps.run,
      ...(typeof env === 'function' ? await env() : env),
      PAPERBOAT_HOME: apps.home,
      PAPERBOAT_SHARE_PORT: String(port),
    },
  });
  const ended = once(child, 'exit');
  t.after(async () => {
    child.kill();
    await ended;
    apps.remove();
  });
  let out = '',
    err = '';
  child.stderr.on('data', d => (err += d));
  await new Promise<void>((done, fail) => {
    child.stdout.on('data', d => {
      out += d;
      if (out.includes('Developer code')) done();
    });
    child.once('close', () => fail(Error('share ended: ' + err))); // not 'exit': its last words may still be on their way
  });
  const origin = 'http://127.0.0.1:' + port;
  const stop = async () => {
    child.kill();
    return (await ended)[0] as number | null;
  };
  const given = {grant: apps.said('grant'), cells: apps.said('cells'), engine: apps.said('engine')};
  const kill = async () => {
    child.kill('SIGKILL');
    await ended;
  };
  return {out, err, ...given, home: apps.home, origin, root: apps.root, run: apps.run, said: apps.said, stop, kill};
}

/** A share that has started. Its port is free when it is looked for and let go, and another program may have it by the
 *  time the share takes it: then it starts again with another one, for that error alone. */
async function share(...how: Parameters<typeof start>) {
  for (let tries = 1; ; tries++) {
    try {
      return await start(...how);
    } catch (e) {
      if (tries === 5 || !/listen EADDRINUSE: address already in use 127\.0\.0\.1:/.test(String(e))) throw e;
    }
  }
}

async function signIn(origin: string, name: string) {
  const reply = await fetch(origin + '/h/h_test/auth/sign-in', {
    method: 'POST',
    headers: {origin},
    body: new URLSearchParams({name, code: 'j'.repeat(25)}),
    redirect: 'manual',
  });
  assert.equal(reply.status, 303);
  return reply.headers.get('set-cookie')!.split(';')[0];
}
type Seen = {url: string; headers: Record<string, string>};
// Undefined: the gateway refused the socket. Else the socket and what the app behind it was sent.
function upgrade(url: string, headers: Record<string, string>) {
  return new Promise<(Seen & {socket: Duplex}) | undefined>(resolve => {
    http
      .get(url, {headers: {...headers, connection: 'Upgrade', upgrade: 'websocket'}})
      .on('upgrade', (_, socket, head) => {
        let text = '';
        const read = (part: Buffer) => {
          text += part;
          const end = text.indexOf('\n');
          if (end >= 0) resolve({...(JSON.parse(text.slice(0, end)) as Seen), socket});
        };
        socket.on('error', () => socket.destroy()).on('data', read);
        read(head);
      })
      .on('response', reply => {
        reply.resume();
        resolve(undefined);
      })
      .on('error', () => resolve(undefined));
  });
}
async function inHub(origin: string, cookie: string, app: string, path: string) {
  const reply = await fetch(origin + '/h/h_test/auth/workspace', {
    method: 'POST',
    headers: {origin, cookie},
    body: new URLSearchParams({app, path, window: crypto.randomUUID()}),
  });
  if (reply.status !== 200) return {status: reply.status, apps: [], people: []};
  type Listed = {apps: {name: string; label: string; opens: string[]}[]; people: {name: string; document?: string; state: string}[]};
  return {status: reply.status, ...((await reply.json()) as Listed)};
}

const warning =
  'Running code is on: anyone who signs in can run any code on this computer, as your user.\n' +
  'Give the code only to people you trust with this computer.\nDeveloper code';

const alive = (pid: number) => {
  try {
    process.kill(pid, 0);
    return true;
  } catch {
    return false;
  }
};

// Windows ends what a process started by its job object, not by this
test('a share that is killed leaves none of the servers it started', {skip: process.platform === 'win32'}, async t => {
  const s = await share(t);
  const pids = ['malachite', 'engine', 'scratchpad'].map(name => Number(s.said(name + '.pid')));
  t.after(() => {
    for (const pid of pids.filter(alive)) process.kill(pid, 'SIGKILL');
  });
  assert.deepEqual(pids.map(alive), [true, true, true]);
  await s.kill();
  for (let i = 0; i < 100 && pids.some(alive); i++) await new Promise(done => setTimeout(done, 100));
  assert.deepEqual(pids.map(alive), [false, false, false]);
});

test('without --run-code no app is given a way to run code', async t => {
  const s = await share(t);
  assert.equal(JSON.parse(s.grant!).execute, false);
  assert.equal(s.cells, 'none');
  assert.equal(s.engine, 'none');
  assert.doesNotMatch(s.out, /Running code is on/);
  assert.equal(s.err, '');
});

/** A system that gives out the first of these ports nobody holds: one let go is the next one given. */
const firstFree = async () => {
  const held = Array.from({length: 5}, () => net.createServer().listen(0, '127.0.0.1'));
  await Promise.all(held.map(s => once(s, 'listening')));
  const [first, ...rest] = held.map(s => (s.address() as net.AddressInfo).port);
  await Promise.all(held.map(s => once(s.close(), 'close')));
  const patch = `import net from 'node:net';
const {listen} = net.Server.prototype, held = new Set();
const ports = [${first}, Number(process.env.PAPERBOAT_SHARE_PORT), ${rest}];
net.Server.prototype.listen = function (port, ...more) {
  if (port !== 0) return listen.call(this, port, ...more);
  const given = ports.find(p => !held.has(p));
  held.add(given);
  this.once('close', () => held.delete(given));
  return listen.call(this, given, ...more);
};`;
  return {NODE_OPTIONS: '--import=data:text/javascript,' + encodeURIComponent(patch)};
};

test("each app gets a port of its own, none the share's, also where a port let go is given out again at once", async t => {
  const s = await share(t, [], firstFree);
  assert.equal(s.err, '');
});

test('--run-code is the one permission for Julix, cells and Simplicial, said above the code', async t => {
  const s = await share(t, ['--run-code']);
  assert.equal(JSON.parse(s.grant!).execute, true);
  const cells = JSON.parse(s.cells ?? '{}');
  assert.deepEqual(Object.keys(cells), ['root', 'hub', 'execute']);
  assert.equal(cells.execute, 'julia');
  assert.equal(s.engine, '1');
  assert.ok(s.out.includes(warning), s.out);
});

test("Julix is given the share's own folder for what guests run, apart from the host's runs", async t => {
  const s = await share(t, ['--run-code']);
  const {home} = JSON.parse(s.grant!);
  assert.equal(dirname(home), join(s.home, 'cache', 'shares'));
  assert.ok(existsSync(home));
});

test('the script list is gone: a host who still sets one does not give the whole hub in Julix unawares', async t => {
  for (const args of [[], ['--run-code']]) {
    const s = await share(t, args, {PAPERBOAT_SHARE_JULIX: '{"files":["one.jl"]}'});
    assert.equal(s.grant, undefined);
    assert.match(s.err, /^Julix is not shared: the script list is gone\. Unset PAPERBOAT_SHARE_JULIX /);
  }
});

test('the old setting for cells allows nothing', async t => {
  const s = await share(t, [], {PAPERBOAT_SHARE_CELLS: '{"execute":"julia"}'});
  assert.equal(s.cells, 'none');
  assert.equal(JSON.parse(s.grant!).execute, false);
  assert.match(s.err, /^PAPERBOAT_SHARE_CELLS is gone/);
});

test("a host's own environment does not tell Simplicial that guests may run code", async t => {
  const s = await share(t, [], {PAPERBOAT_SHARE_RUN_CODE: '1'});
  assert.equal(s.engine, 'none');
});

test('a Julix that was not updated is left out and said so', async t => {
  const s = await share(t, ['--run-code'], {}, 'old');
  assert.equal(s.grant, undefined);
  assert.equal(s.err, 'Julix is not shared. Update Julix to share it.\n');
});

test('an Articula that brings no module is not in the shared hub', async t => {
  const s = await share(t, [], {}, 'leaves');
  assert.equal(JSON.parse(s.grant!).leave, undefined);
  const cookie = await signIn(s.origin, 'Ada');
  assert.ok(!(await inHub(s.origin, cookie, 'malachite', 'note.md')).apps.some(a => a.name === 'articula'));
  assert.equal((await inHub(s.origin, cookie, 'articula', 'Pendulum.mo')).status, 400);
  assert.equal((await fetch(s.origin + '/h/h_test/articula/', {headers: {cookie}})).status, 404);
});

test('Articula is mounted on the hub with the one permission to run code', async t => {
  for (const [args, execute] of [
    [[], false],
    [['--run-code'], true],
  ] as const) {
    const s = await share(t, [...args], {}, 'leaves', {articula: 401});
    const {root, grant} = JSON.parse(s.said('articula')!);
    assert.deepEqual([root, grant.execute], [s.root, execute]);
    assert.equal(dirname(grant.home), join(s.home, 'cache', 'shares'));
    // one file has one live copy: Julix is told to leave the .mo files to Articula
    assert.deepEqual(JSON.parse(s.grant!), {...grant, leave: ['mo']});
  }
});

test('a person reaches Articula as themselves, by HTTP and both its sockets, until they sign out', async t => {
  const s = await share(t, [], {}, 'leaves', {articula: 401});
  const {origin} = s,
    base = origin + '/h/h_test/articula';
  const ada = await signIn(origin, 'Ada'),
    bo = await signIn(origin, 'Bo');
  const forged = {cookie: ada, 'x-paperboat-session-id': 'forged', 'x-paperboat-gateway': 'forged', 'x-articula-shared': 'forged'};
  const reply = await fetch(base + '/live/access?window=1', {headers: forged});
  assert.equal(reply.status, 200);
  const got = (await reply.json()) as Seen & {person: {name: string; session: string}};
  assert.equal(got.url, '/live/access?window=1');
  assert.equal(got.person.name, 'Ada');
  assert.equal(got.headers['x-paperboat-session-id'], got.person.session);
  assert.equal(got.headers['x-paperboat-hub-id'], 'h_test');
  assert.match(got.headers['x-paperboat-gateway'], /^[a-f0-9]{64}$/);
  assert.match(got.headers.origin, /^http:\/\/127\.0\.0\.1:\d+$/);
  assert.notEqual(got.headers.origin, origin);
  assert.equal(got.headers.cookie, undefined);
  assert.equal(got.headers['x-articula-shared'], undefined);
  assert.equal((await fetch(base + '/live/access')).status, 401);
  for (const held of ['/_hold', '/%5Fhold', '/_paperboat/revoke'])
    assert.equal((await fetch(base + held, {method: 'POST', headers: {cookie: ada, origin}})).status, 403);

  const open = (path: string, cookie = ada, from = origin) => upgrade(base + path, {...forged, cookie, origin: from});
  const window = '/live/socket?window=' + crypto.randomUUID();
  for (const refused of ['/live/socket', window + '&extra=1', '/?server=elsewhere', '/api/file'])
    assert.equal(await open(refused), undefined);
  assert.equal(await open('/', ''), undefined);
  assert.equal(await open('/', ada, 'https://other.invalid'), undefined);
  const omc = await open('/'),
    live = await open(window),
    other = await open('/', bo);
  assert.ok(omc && live && other);
  assert.equal(omc.url, '/');
  assert.equal(live.url, window);
  for (const socket of [omc, live]) {
    assert.equal(socket.headers['x-paperboat-session-id'], got.person.session);
    assert.equal(socket.headers['x-paperboat-gateway'], got.headers['x-paperboat-gateway']);
    assert.equal(socket.headers.origin, got.headers.origin);
    assert.equal(socket.headers.cookie, undefined);
  }

  const listed = await inHub(origin, ada, 'articula', 'models/Pendulum.mo');
  assert.deepEqual(
    listed.apps.find(a => a.name === 'articula'),
    {name: 'articula', label: 'Articula', opens: ['mo', 'fmu']},
  );
  const seen = (await inHub(origin, bo, 'articula', 'models/Pendulum.mo')).people;
  assert.deepEqual(
    seen.map(p => [p.name, p.document, p.state]),
    [['Ada', 'models/Pendulum.mo', 'here']],
  );

  // the module's own sign-in check, as it asks for each request it queues
  const identity = ['x-paperboat-gateway', 'x-paperboat-hub-id', 'x-paperboat-session-id'].map(k => [k, got.headers[k]]);
  const ask = () => fetch(got.headers.origin + '/access', {headers: Object.fromEntries(identity)});
  assert.equal((await ask()).status, 200);
  const closed = Promise.all([once(omc.socket, 'close'), once(live.socket, 'close')]);
  await fetch(origin + '/h/h_test/auth/sign-out', {method: 'POST', headers: {cookie: ada, origin}, redirect: 'manual'});
  await closed;
  assert.equal((await ask()).status, 401);
  assert.equal(await open('/'), undefined);
  assert.equal(other.socket.destroyed, false);

  other.socket.destroy();
  assert.equal(s.said('closed'), undefined);
  // the stand-in throws as it closes: the share still ends in order, so its other apps were stopped first
  assert.equal(await s.stop(), 0);
  assert.equal(s.said('closed'), 'closed');
});

test('an Articula that lets anyone in without signing in is not shared', async t => {
  await assert.rejects(share(t, [], {}, 'leaves', {articula: 200}), /Installed Articula must require shared hub sign-in\./);
});

test('beside a Julix that cannot leave .mo files to it, Articula is left out and Julix stays as it was', async t => {
  const s = await share(t, [], {}, 'new', {articula: 401});
  assert.equal(s.said('articula'), undefined);
  assert.equal(JSON.parse(s.grant!).leave, undefined);
  assert.equal(s.err, 'Articula is not shared. Update Julix to share it too.\n');
  const cookie = await signIn(s.origin, 'Ada');
  const apps = (await inHub(s.origin, cookie, 'julix', 'one.jl')).apps.map(a => a.name);
  assert.ok(apps.includes('julix') && !apps.includes('articula'));
});

test('a Julix that is not in the share holds nothing of Articula back', async t => {
  for (const [julix, env] of [
    ['old', {}],
    ['new', {PAPERBOAT_SHARE_JULIX: '{"files":["one.jl"]}'}],
  ] as const) {
    const s = await share(t, [], env, julix, {articula: 401});
    assert.ok(s.said('articula'), s.err);
    assert.equal(s.grant, undefined);
    assert.doesNotMatch(s.err, /Articula/);
  }
});

test('a read-only example is not shared in Articula', async t => {
  const s = await share(t, [], {}, 'new', {articula: 401, example: true});
  assert.equal(s.said('articula'), undefined);
  const cookie = await signIn(s.origin, 'Ada');
  assert.equal((await fetch(s.origin + '/h/h_test/articula/', {headers: {cookie}})).status, 404);
});

test('the apps on this computer find the share while it runs, and a hub is shared once', async t => {
  const s = await share(t, [], {}, 'leaves', {articula: 401});
  const live = {malachite: ['md'], simplicial: ['psf'], articula: ['mo'], julix: ['*']};
  const found = await findShare(s.run, s.root);
  assert.deepEqual({...found, socket: ''}, {version: 1, hub: 'h_test', root: s.root, live, socket: ''});
  const again = spawn(process.execPath, [fileURLToPath(new URL('../src/main.ts', import.meta.url)), s.root], {
    env: {...process.env, PAPERBOAT_HOME: s.home, PAPERBOAT_RUNTIME_DIR: s.run, PAPERBOAT_SHARE_PORT: '1'},
  });
  let said = '';
  again.stderr.on('data', d => (said += d));
  assert.equal((await once(again, 'close'))[0], 1);
  assert.equal(said, 'paperboat share: This hub is shared already. Stop that share first.\n');
  assert.equal(await s.stop(), 0);
  assert.equal(await findShare(s.run, s.root), undefined);
  assert.equal(existsSync(found!.socket), false);
});

test('of two shares of a hub started at once, one starts and the other says why not', async t => {
  const apps = installed('new', {});
  const env: NodeJS.ProcessEnv = {...process.env, PAPERBOAT_HOME: apps.home, PAPERBOAT_RUNTIME_DIR: apps.run, PAPERBOAT_SHARE_PORT: '0'};
  delete env.PAPERBOAT_BIN;
  const both = [0, 1].map(() => spawn(process.execPath, [fileURLToPath(new URL('../src/main.ts', import.meta.url)), apps.root], {env}));
  const ended = both.map(child => once(child, 'close'));
  t.after(async () => {
    for (const child of both) child.kill();
    await Promise.all(ended);
    apps.remove();
  });
  const said = await Promise.all(
    both.map(
      (child, i) =>
        new Promise<string>(done => {
          let text = '';
          for (const stream of [child.stdout, child.stderr])
            stream.on('data', d => (text += d).includes('Developer code') && done('started'));
          void ended[i].then(() => done(text));
        }),
    ),
  );
  assert.deepEqual(said.sort(), ['paperboat share: This hub is shared already. Stop that share first.\n', 'started']);
});

test('a hub is shared also where the socket cannot be made', async t => {
  const s = await share(t, [], {PAPERBOAT_RUNTIME_DIR: '/dev/null'});
  assert.match(s.err, /^Your own windows don't join the live editing: /);
  await signIn(s.origin, 'Ada');
});
