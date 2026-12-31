// What `paperboat share` gives the apps it starts, with and without --run-code and with the settings that are gone:
// the real entry, with stand-ins for the installed apps that say what they were given.
import {test, type TestContext} from 'node:test';
import assert from 'node:assert/strict';
import {spawn} from 'node:child_process';
import {createHash} from 'node:crypto';
import {once} from 'node:events';
import {existsSync, mkdirSync, readFileSync, realpathSync, rmSync, writeFileSync} from 'node:fs';
import http from 'node:http';
import net from 'node:net';
import {dirname, join} from 'node:path';
import type {Duplex} from 'node:stream';
import {setTimeout as delay} from 'node:timers/promises';
import {fileURLToPath} from 'node:url';

import {findShare} from '@paperboatlab/collab/share';

import {PeopleStore, type Invitation} from '../src/people.ts';
import {installed, type Julix, type More} from './installed.ts';
import {ownBlock} from './own-ports.ts';

type Apps = ReturnType<typeof installed>;

type Env = NodeJS.ProcessEnv | (() => Promise<NodeJS.ProcessEnv>);
async function start(t: TestContext, args: string[] = [], env: Env = {}, julix: Julix = 'new', more: More = {}, had?: Apps) {
  const apps = had ?? installed(julix, more);
  const clean = {...process.env};
  for (const name of ['PAPERBOAT_SHARE_JULIX', 'PAPERBOAT_SHARE_CELLS', 'PAPERBOAT_BIN']) delete clean[name];
  const child = spawn(process.execPath, [fileURLToPath(new URL('../src/main.ts', import.meta.url)), apps.root, ...args], {
    env: {
      ...clean,
      PAPERBOAT_RUNTIME_DIR: apps.run,
      // the share takes what is free and says which: a port found free and let go is soon another test's
      PAPERBOAT_SHARE_PORT: '0',
      ...(typeof env === 'function' ? await env() : env),
      PAPERBOAT_HOME: apps.home,
    },
  });
  const ended = once(child, 'exit');
  const closed = once(child, 'close'); // its last words are all here by then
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
  const origin = /Shared hub (http:\/\/127\.0\.0\.1:\d+)\//.exec(out)![1];
  const stop = async () => {
    child.kill();
    return (await ended)[0] as number | null;
  };
  const given = {grant: apps.said('grant'), cells: apps.said('cells'), engine: apps.said('engine')};
  const kill = async () => {
    child.kill('SIGKILL');
    await ended;
  };
  return {out, err, log: () => err, ...given, home: apps.home, origin, root: apps.root, run: apps.run, said: apps.said, stop, kill, closed};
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
  const s = await start(t);
  const pids = ['malachite', 'engine', 'scratchpad'].map(name => Number(s.said(name + '.pid')));
  t.after(() => {
    for (const pid of pids.filter(alive)) process.kill(pid, 'SIGKILL');
  });
  assert.deepEqual(pids.map(alive), [true, true, true]);
  await s.kill();
  for (let i = 0; i < 100 && pids.some(alive); i++) await new Promise(done => setTimeout(done, 100));
  assert.deepEqual(pids.map(alive), [false, false, false]);
});

// Malachite's versions file was cut off by a kill 4 s after SIGTERM: a server has 15 s while it lives
for (const [how, end] of [
  ['ends', 'stop'],
  ['is killed', 'kill'],
] as const)
  test('a share that ' + how + ' leaves a server 6 s to write its file', {skip: process.platform === 'win32'}, async t => {
    const s = await start(t, [], {}, 'new', {writes: true});
    const pid = Number(s.said('malachite.pid'));
    t.after(() => void (alive(pid) && process.kill(pid, 'SIGKILL')));
    await s[end]();
    // after a kill it is the share's keeper that stops the server, with nobody to wait for it here
    for (let i = 0; i < 200 && alive(pid); i++) await delay(100);
    assert.equal(alive(pid), false);
    assert.equal(s.said('written'), 'all of it');
  });

// As `paperboat share` starts it in a terminal: stdout and stderr are the log, the terminal is on two more descriptors.
function inTerminal(t: TestContext, apps: Apps) {
  const child = spawn(process.execPath, [fileURLToPath(new URL('../src/main.ts', import.meta.url)), apps.root, '--run-code'], {
    env: {
      ...process.env,
      PAPERBOAT_RUNTIME_DIR: apps.run,
      PAPERBOAT_SHARE_PORT: '0',
      PAPERBOAT_SHARE_SAY: '3,4',
      PAPERBOAT_SHARE_LOG: '/run/share.log',
      PAPERBOAT_HOME: apps.home,
    },
    stdio: ['ignore', 'pipe', 'pipe', 'pipe', 'pipe'],
  });
  const wrote = ['', '', '', '', ''];
  for (const fd of [1, 2, 3, 4]) child.stdio[fd]!.on('data', (d: Buffer) => (wrote[fd] += d));
  const ended = once(child, 'close');
  t.after(async () => {
    child.kill();
    await ended;
    apps.remove();
  });
  return {wrote, ended};
}

test('a share in a terminal says only its own words there, what the apps print goes to the log', async t => {
  const {wrote, ended} = inTerminal(t, installed('new', {says: true}));
  for (const late = Date.now() + 30_000; !wrote[3].includes('Developer code') && Date.now() < late; ) await delay(50);
  assert.match(
    wrote[3],
    /^Shared hub http:\S+\n(Running code is on:.*\n)(Give the code .*\n)Developer code in code\n$/,
    wrote[2] + wrote[4],
  );
  assert.equal(wrote[4], '');
  assert.match(wrote[1], /^Julix server on /);
  assert.match(wrote[2], /simplicial-engine warns/);
  assert.doesNotMatch(wrote[1] + wrote[2], /Shared hub|Developer code/);
  void ended;
});

test('a share in a terminal names the log when an app does not start', async t => {
  const apps = installed('new', {says: true});
  writeFileSync(join(apps.dir, 'seen/break-engine'), '');
  const {wrote, ended} = inTerminal(t, apps);
  assert.equal((await ended)[0], 1);
  assert.equal(wrote[4], 'paperboat share: Simplicial did not start: its server ended. It printed why to /run/share.log\n');
  assert.equal(wrote[3], '');
});

// it answers at 127.0.0.1 alone, so a browser elsewhere is here through a tunnel of its own
test('the sign-in page of the developer code does not say that the connection is unencrypted', async t => {
  const s = await start(t);
  const page = await (await fetch(s.origin + '/h/h_test/auth/sign-in', {headers: {accept: 'text/html'}})).text();
  assert.match(page, /developer code/);
  assert.doesNotMatch(page, /encrypted/);
});

test('without --run-code no app is given a way to run code', async t => {
  const s = await start(t);
  assert.equal(JSON.parse(s.grant!).execute, false);
  assert.equal(s.cells, 'none');
  assert.equal(s.engine, 'none');
  assert.doesNotMatch(s.out, /Running code is on/);
  assert.equal(s.err, '');
});

/** A system that gives out the first of these ports nobody holds: one let go is the next one given. They and the share's
 *  are in a block of this test's own (own-ports.ts), so no other test is given one of them. */
const firstFree = async () => {
  const from = await ownBlock();
  const [first, shared, ...rest] = Array.from({length: 6}, (_, i) => from + 1 + i);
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
  return {NODE_OPTIONS: '--import=data:text/javascript,' + encodeURIComponent(patch), PAPERBOAT_SHARE_PORT: String(shared)};
};

test("each app gets a port of its own, none the share's, also where a port let go is given out again at once", async t => {
  const s = await start(t, [], firstFree);
  assert.equal(s.err, '');
});

test('a share started again has its station where the pages left open look for it', async t => {
  const apps = installed('new', {});
  let cookie = '';
  const port = async () => {
    const s = await start(t, [], {}, 'new', {}, apps);
    cookie ||= await signIn(s.origin, 'Ada');
    const listed = await fetch(s.origin + '/h/h_test/simplicial/__paperboat/stations', {headers: {cookie}});
    const [station] = (await listed.json()) as {engine: string; port: number}[];
    await s.stop();
    return station.port;
  };
  const first = await port();
  assert.equal(await port(), first);
  // unless something else has it by then
  const other = http.createServer().listen(first, '127.0.0.1');
  t.after(() => void other.close());
  await once(other, 'listening');
  assert.notEqual(await port(), first);
});

test('a share started again, whose station’s port is taken before the station listens, keeps the one it got instead', async t => {
  const apps = installed('new', {});
  const at = (file: string) => join(dirname(apps.root), 'seen', file);
  let cookie = '';
  const port = async (starting = start(t, [], {}, 'new', {}, apps)) => {
    const s = await starting;
    cookie ||= await signIn(s.origin, 'Ada');
    const listed = await fetch(s.origin + '/h/h_test/simplicial/__paperboat/stations', {headers: {cookie}});
    const [station] = (await listed.json()) as {engine: string; port: number}[];
    await s.stop();
    return station.port;
  };
  const first = await port();
  rmSync(at('scratchpad.port'));
  writeFileSync(at('hold-station'), '');
  const starting = start(t, [], {}, 'new', {}, apps);
  await soon(async () => existsSync(at('scratchpad.port')) && !!readFileSync(at('scratchpad.port'), 'utf8'));
  // the share found its last port free and started the station on it
  assert.equal(Number(readFileSync(at('scratchpad.port'), 'utf8')), first);
  const other = http.createServer((_, r) => r.writeHead(404).end()).listen(first, '127.0.0.1');
  t.after(() => void other.close());
  await once(other, 'listening');
  rmSync(at('hold-station'));
  const second = await port(starting);
  assert.notEqual(second, first);
  // also when the first one is free again
  other.closeAllConnections();
  await once(other.close(), 'close');
  assert.equal(await port(), second);
});

test('--run-code is the one permission for Julix, cells and Simplicial, said above the code', async t => {
  const s = await start(t, ['--run-code']);
  assert.equal(JSON.parse(s.grant!).execute, true);
  const cells = JSON.parse(s.cells ?? '{}');
  assert.deepEqual(Object.keys(cells), ['root', 'hub', 'execute']);
  assert.equal(cells.execute, 'julia');
  assert.equal(s.engine, '1');
  assert.ok(s.out.includes(warning), s.out);
});

test("Julix is given the share's own folder for what guests run, apart from the host's runs", async t => {
  const s = await start(t, ['--run-code']);
  const {home} = JSON.parse(s.grant!);
  assert.equal(dirname(home), join(s.home, 'cache', 'shares'));
  assert.ok(existsSync(home));
});

test('the script list is gone: a host who still sets one does not give the whole hub in Julix unawares', async t => {
  for (const args of [[], ['--run-code']]) {
    const s = await start(t, args, {PAPERBOAT_SHARE_JULIX: '{"files":["one.jl"]}'});
    assert.equal(s.grant, undefined);
    assert.match(s.err, /^Julix is not shared: the script list is gone\. Unset PAPERBOAT_SHARE_JULIX /);
  }
});

test('the old setting for cells allows nothing', async t => {
  const s = await start(t, [], {PAPERBOAT_SHARE_CELLS: '{"execute":"julia"}'});
  assert.equal(s.cells, 'none');
  assert.equal(JSON.parse(s.grant!).execute, false);
  assert.match(s.err, /^PAPERBOAT_SHARE_CELLS is gone/);
});

test("a host's own environment does not tell Simplicial that guests may run code", async t => {
  const s = await start(t, [], {PAPERBOAT_SHARE_RUN_CODE: '1'});
  assert.equal(s.engine, 'none');
});

test('a Julix that was not updated is left out and said so', async t => {
  const s = await start(t, ['--run-code'], {}, 'old');
  assert.equal(s.grant, undefined);
  assert.equal(s.err, 'Julix is not shared. Update Julix to share it.\n');
});

test('an Articula that brings no module is not in the shared hub', async t => {
  const s = await start(t, [], {}, 'leaves');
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
    const s = await start(t, [...args], {}, 'leaves', {articula: 401});
    const {root, grant} = JSON.parse(s.said('articula')!);
    assert.deepEqual([root, grant.execute], [s.root, execute]);
    assert.equal(dirname(grant.home), join(s.home, 'cache', 'shares'));
    // one file has one live copy: Julix is told to leave the .mo files to Articula
    assert.deepEqual(JSON.parse(s.grant!), {...grant, leave: ['mo']});
  }
});

test('a person reaches Articula as themselves, by HTTP and both its sockets, until they sign out', async t => {
  const s = await start(t, [], {}, 'leaves', {articula: 401});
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
  await assert.rejects(start(t, [], {}, 'leaves', {articula: 200}), /Installed Articula must require shared hub sign-in\./);
});

test('beside a Julix that cannot leave .mo files to it, Articula is left out and Julix stays as it was', async t => {
  const s = await start(t, [], {}, 'new', {articula: 401});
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
    const s = await start(t, [], env, julix, {articula: 401});
    assert.ok(s.said('articula'), s.err);
    assert.equal(s.grant, undefined);
    assert.doesNotMatch(s.err, /Articula/);
  }
});

test('a read-only example is not shared in Articula', async t => {
  const s = await start(t, [], {}, 'new', {articula: 401, example: true});
  assert.equal(s.said('articula'), undefined);
  const cookie = await signIn(s.origin, 'Ada');
  assert.equal((await fetch(s.origin + '/h/h_test/articula/', {headers: {cookie}})).status, 404);
});

test('the apps on this computer find the share while it runs, and a hub is shared once', async t => {
  const s = await start(t, [], {}, 'leaves', {articula: 401});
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

test('a share that can’t make its socket stops and says why: nothing else would keep a second one out', async t => {
  await assert.rejects(start(t, [], {PAPERBOAT_RUNTIME_DIR: '/dev/null'}), /This hub can't be shared: .*socket can't be made.*\/dev\/null/);
});

test('a hub’s people are written by one share: not by one of a copy of its folder, nor by one that looks elsewhere', async t => {
  const s = await start(t);
  const copy = join(dirname(s.root), 'copy');
  mkdirSync(copy);
  // the folder itself, by a share that has another runtime folder, as one started without XDG_RUNTIME_DIR
  for (const [root, run] of [
    [s.root, join(dirname(s.root), 'other-run')],
    [copy, s.run],
  ]) {
    await refused(t, s.home, root, run);
  }
  await signIn(s.origin, 'Ada');
});

async function refused(
  t: TestContext,
  home: string,
  root: string,
  run: string,
  why = /A hub with this id is shared already, perhaps from a copy of its folder\. Stop that share first\./,
) {
  const second = spawn(process.execPath, [fileURLToPath(new URL('../src/main.ts', import.meta.url)), root], {
    env: {...process.env, PAPERBOAT_RUNTIME_DIR: run, PAPERBOAT_HOME: home, PAPERBOAT_SHARE_PORT: '0'},
  });
  t.after(() => second.kill('SIGKILL'));
  let err = '';
  second.stderr.on('data', d => (err += d));
  const [status] = await once(second, 'close', {signal: AbortSignal.timeout(20_000)});
  assert.equal(status, 1);
  assert.match(err, why);
}

test('what is in the way of the hub folder’s socket is named, never waited on', async t => {
  const apps = installed('new', {});
  t.after(apps.remove);
  const file = join(apps.run, 'shares', createHash('sha256').update(realpathSync(apps.root)).digest('hex').slice(0, 16) + '-1.sock');
  mkdirSync(dirname(file), {recursive: true, mode: 0o700});
  writeFileSync(file, 'left over');
  await refused(t, apps.home, apps.root, apps.run, new RegExp(file + ' is in the way: remove it\\.'));
});

/** A link for the host and one for a guest who may only edit, in the people of the hub before the share reads them. */
function links() {
  const codes = {host: '', edit: ''};
  const before = (home: string) => {
    const people = PeopleStore.open(home, 'h_test');
    codes.host = people.hostLink().code;
    codes.edit = (people.invite({many: false, may: 'edit', days: 1}) as Invitation).code;
  };
  return {codes, before};
}
async function comeIn(origin: string, code: string, name: string) {
  const reply = await fetch(origin + '/join', {
    method: 'POST',
    headers: {origin, 'content-type': 'application/json'},
    body: JSON.stringify({code, name}),
  });
  assert.equal(reply.status, 200);
  return reply.headers.get('set-cookie')!.split(';')[0];
}
/** What a request to each app is answered with: a stand-in's own status once it is reached, 503 while it is not. */
const reached = async (origin: string, cookie: string) =>
  Promise.all(
    ['malachite', 'simplicial', 'julix', 'articula'].map(async app => {
      const reply = await fetch(origin + '/h/h_test/' + app + '/', {headers: {cookie}});
      await reply.body?.cancel();
      return reply.status;
    }),
  );
const soon = async (done: () => Promise<boolean>) => {
  for (let i = 0; i < 200 && !(await done()); i++) await delay(50);
  assert.ok(await done());
};

test('apps that do not know who may run code are started again without the right, and keep without it for a while', async t => {
  const {codes, before} = links();
  const s = await start(t, ['--run-code'], {}, 'leaves', {articula: 401, before});
  const given = () => [
    s.said('cells') === 'none' ? false : JSON.parse(s.said('cells')!).execute === 'julia',
    s.said('engine') === '1',
    JSON.parse(s.said('grant')!).execute,
    JSON.parse(s.said('articula')!).grant.execute,
  ];
  const up = async (cookie: string) => (await reached(s.origin, cookie)).join() === '403,403,401,200';
  const mika = await comeIn(s.origin, codes.host, 'Mika');
  assert.deepEqual(given(), [true, true, true, true]);
  const first = Number(s.said('malachite.pid'));
  assert.ok(await up(mika));
  const jonas = await comeIn(s.origin, codes.edit, 'Jonas');
  await soon(() => up(jonas));
  assert.deepEqual(given(), [false, false, false, false]);
  const second = Number(s.said('malachite.pid'));
  assert.deepEqual([second !== first, alive(first)], [true, false]);
  const listed = await (await fetch(s.origin + '/h/h_test/auth/people', {headers: {cookie: mika}})).json();
  const {id} = (listed as {people: {id: string; name: string}[]}).people.find(p => p.name === 'Jonas')!;
  const changed = await fetch(s.origin + '/h/h_test/auth/people/' + id, {
    method: 'PATCH',
    headers: {cookie: mika, origin: s.origin, 'content-type': 'application/json'},
    body: '{"may":"run"}',
  });
  assert.equal(changed.status, 200);
  // it comes back ten minutes later (older.test.ts), not at once: nothing is started again now
  await delay(1500);
  assert.ok(await up(jonas));
  assert.deepEqual(given(), [false, false, false, false]);
  assert.equal(Number(s.said('malachite.pid')), second);
  // the module in this process is asked again who is there, and hears what they may
  const told = await (await fetch(s.origin + '/h/h_test/articula/', {headers: {cookie: jonas}})).json();
  assert.equal((told as {person: {may: string}}).person.may, 'run');
  // what was started again ends with the share
  assert.equal(await s.stop(), 0);
  await soon(async () => !alive(second));
});

test('an app whose new start ends is started again after a while, and the share goes on', async t => {
  const {codes, before} = links();
  const s = await start(t, ['--run-code'], {}, 'leaves', {before});
  const broken = join(dirname(s.root), 'seen', 'break-engine');
  const mika = await comeIn(s.origin, codes.host, 'Mika');
  writeFileSync(broken, '');
  await comeIn(s.origin, codes.edit, 'Jonas');
  // a new start is waited for as long as its server lives, a minute at most, and so is what the share says of it
  for (const late = Date.now() + 90_000; !s.log().includes('Simplicial did not start again') && Date.now() < late; ) await delay(50);
  // a failure shows all that the share said
  assert.match(s.log(), /Simplicial did not start again: its server ended\./);
  rmSync(broken);
  // the request waits for the next start
  const reply = await fetch(s.origin + '/h/h_test/simplicial/', {headers: {cookie: mika}});
  assert.equal(reply.status, 403);
  assert.equal(s.said('engine'), 'none');
  await soon(async () => /Simplicial runs again\./.test(s.log()));
  assert.equal(s.log().match(/Simplicial did not start again/g)!.length, 1);
  assert.equal(await s.stop(), 0);
});

// another program takes the port the share found free, before Malachite's server listens there: one that answers, or not
const others = {
  'answers there': () => http.createServer((_, r) => r.writeHead(404).end()),
  'says nothing': () => net.createServer(socket => socket.on('error', () => {})),
};
for (const [how, other] of Object.entries(others))
  for (const again of [false, true])
    test(`a server whose port is another’s when it ${again ? 'starts again' : 'first starts'}, which ${how}, gets another`, async t => {
      const {codes, before} = links();
      let seen = '';
      const at = (file: string) => join(seen, file);
      const starting = start(t, ['--run-code'], {}, 'leaves', {
        before: home => {
          seen = join(dirname(home), 'seen');
          before(home);
          if (!again) writeFileSync(at('hold'), '');
        },
      });
      const taker = other();
      const sockets = new Set<net.Socket>();
      taker.on('connection', socket => sockets.add(socket));
      t.after(() => {
        for (const socket of sockets) socket.destroy();
        taker.close();
      });
      // to have it started again, somebody who may only edit comes in
      let cookie = '';
      if (again) {
        const {origin} = await starting;
        await comeIn(origin, codes.host, 'Mika');
        rmSync(at('malachite.port'));
        writeFileSync(at('hold'), '');
        cookie = await comeIn(origin, codes.edit, 'Jonas');
      }
      await soon(async () => existsSync(at('malachite.port')) && !!readFileSync(at('malachite.port'), 'utf8'));
      const port = Number(readFileSync(at('malachite.port'), 'utf8'));
      taker.listen(port, '127.0.0.1');
      await once(taker, 'listening');
      rmSync(at('hold'));
      const s = await starting;
      cookie ||= await comeIn(s.origin, codes.host, 'Mika');
      // the request waits for a server that is started again
      const reply = await fetch(s.origin + '/h/h_test/malachite/', {headers: {cookie}});
      assert.equal(reply.status, 403);
      assert.notEqual(Number(s.said('malachite.port')), port);
      assert.equal(await s.stop(), 0);
    });

test('without --run-code nothing is started again, whoever comes', async t => {
  const {codes, before} = links();
  const s = await start(t, [], {}, 'leaves', {articula: 401, before});
  const first = s.said('malachite.pid');
  await comeIn(s.origin, codes.host, 'Mika');
  const jonas = await comeIn(s.origin, codes.edit, 'Jonas');
  assert.deepEqual(await reached(s.origin, jonas), [403, 403, 401, 200]);
  assert.deepEqual([s.said('malachite.pid'), s.said('cells'), s.err], [first, 'none', '']);
});

test("an app's server that ends stops the share, which says which one ended and how", async t => {
  for (const [app, program] of [
    ['engine', 'apps/simplicial/bin/simplicial-engine'],
    ['malachite', 'apps/malachite/server/main.ts'],
  ]) {
    const share = await start(t);
    process.kill(Number(share.said(app + '.pid')), 'SIGKILL');
    assert.equal((await share.closed)[0], 1);
    assert.ok(share.log().includes(join(share.home, program) + ' was ended by SIGKILL, so the share stops.\n'), share.log());
  }
});

test("an app's server that never comes up is named by the share that gives up", async t => {
  const apps = installed('new', {});
  writeFileSync(join(dirname(apps.root), 'seen', 'break-engine'), '');
  await assert.rejects(start(t, [], {}, 'new', {}, apps), /paperboat share: Simplicial did not start: its server ended/);
});
