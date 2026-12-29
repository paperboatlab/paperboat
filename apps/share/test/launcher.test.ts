import {test} from 'node:test';
import assert from 'node:assert/strict';
import http from 'node:http';
import {execFileSync} from 'node:child_process';
import {existsSync, mkdirSync, mkdtempSync, readFileSync, realpathSync, renameSync, rmSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import type {AddressInfo} from 'node:net';
import {once} from 'node:events';
import {dirname, join} from 'node:path';
import {gateway} from '../src/gateway.ts';
import {PeopleStore} from '../src/people.ts';
import {guestAnswers, ListUnread} from '../src/guest.ts';
import {createLauncherService, resolveAllowlistedArgv, toGuestOverview} from '../src/launcher.ts';
import {shared} from './shared-hub.ts';

test('resolveAllowlistedArgv enforces strict read-only hub-scoped allowlist', () => {
  assert.deepEqual(resolveAllowlistedArgv(['package', 'status'], '/srv/hubs/a'), ['package', 'status', '--hub', '/srv/hubs/a']);
  assert.deepEqual(resolveAllowlistedArgv(['runtime', 'ps'], '/srv/hubs/a'), ['runtime', 'ps', '--hub', '/srv/hubs/a']);
  assert.deepEqual(resolveAllowlistedArgv(['package', 'check'], '/srv/hubs/a'), ['package', 'check', '/srv/hubs/a']);
  assert.deepEqual(resolveAllowlistedArgv(['help', 'apps'], '/srv/hubs/a'), ['help', 'apps']);
  assert.equal(resolveAllowlistedArgv(['package', 'install', 'evil'], '/srv/hubs/a'), null);
  assert.equal(resolveAllowlistedArgv(['package', 'status', '--hub', '/etc'], '/srv/hubs/a'), null);
  assert.equal(resolveAllowlistedArgv(['app', 'open', 'malachite', '/'], '/srv/hubs/a'), null);
  assert.equal(resolveAllowlistedArgv(['help', '../secret'], '/srv/hubs/a'), null);
  assert.equal(resolveAllowlistedArgv(['sh', '-c', 'id'], '/srv/hubs/a'), null);
  // which hubs are trusted is changed by a person at the host's computer, never by a guest
  for (const verb of ['trust', 'untrust'])
    for (const words of [[], ['h1'], ['/srv/hubs/a'], ['h1', '--json'], ['--json']])
      assert.equal(resolveAllowlistedArgv(['hub', verb, ...words], '/srv/hubs/a'), null, `hub ${verb} ${words}`);
});

test('apps/share launcher endpoints enforce auth, strip host paths, and filter hub leases', async t => {
  const root = mkdtempSync(join(tmpdir(), 'pb-share-launcher-'));
  t.after(() => rmSync(root, {recursive: true, force: true}));
  mkdirSync(join(root, '.paperboat'), {recursive: true});
  mkdirSync(join(root, 'notes'), {recursive: true});
  mkdirSync(join(root, 'stations'), {recursive: true});
  writeFileSync(
    join(root, '.paperboat', 'hub.toml'),
    'id = "h1"\nname = "Shared Lab"\nauthor = "Ada"\ncreated = "2026-12-01"\nkeep = "1y"\n',
  );
  writeFileSync(join(root, 'notes', 'intro.md'), '# Intro');
  writeFileSync(join(root, 'stations', 'pump.pst'), 'pst');
  writeFileSync(join(root, 'flow.psf'), '{}');
  writeFileSync(join(root, 'diagram.diagram.svg'), '<svg/>');
  mkdirSync(join(root, 'runs', 'r1'), {recursive: true});
  writeFileSync(join(root, 'runs', 'r1', 'report.md'), 'runs wins over notes');

  const host = '127.0.0.1';
  const backend = async () => {
    const s = http
      .createServer((_req, res) => {
        res.writeHead(200, {'content-type': 'application/json'}).end('{}');
      })
      .listen(0, host);
    await once(s, 'listening');
    t.after(() => {
      s.closeAllConnections();
      s.close();
    });
    return (s.address() as AddressInfo).port;
  };
  const code = 'k'.repeat(25);
  let unread = false;
  // the gateway is told its address before it listens: this holds the port, and the gateway takes it over
  const held = http.createServer().listen(0, host);
  await once(held, 'listening');
  const {port} = held.address() as AddressInfo;
  const origin = `http://${host}:${port}`;
  const server = gateway(
    [
      {
        id: 'h1',
        name: 'Shared Lab',
        token: 'z'.repeat(64),
        ports: {malachite: await backend(), simplicial: await backend()},
        readCode: () => code,
        people: PeopleStore.open(join(root, 'home'), 'h1'),
        launcher: {
          root,
          scrubRoots: [root, '/home/secret'],
          runCli: async argv => {
            const key = argv.join(' ');
            if (key === 'app list')
              return [
                {
                  name: 'malachite',
                  label: 'Malachite',
                  icon: '/home/secret/icon.png',
                  installed: {version: '0.9.0', from: '/home/secret/mal'},
                },
                {name: 'articula', label: 'Articula', installed: null},
              ];
            if (key === 'session list')
              return [
                {
                  id: 's1',
                  app: 'malachite',
                  project: root,
                  port: 30474,
                  pid: 123,
                  url: 'http://127.0.0.1:30474',
                  log: '/home/secret/s1.log',
                  started: 1,
                },
                {
                  id: 's2',
                  app: 'malachite',
                  project: '/other/hub',
                  port: 30500,
                  pid: 456,
                  url: 'http://127.0.0.1:30500',
                  log: '/home/secret/s2.log',
                  started: 1,
                },
              ];
            if (key === 'station list') return [{name: 'osc', source: 'builtin', dir: '/home/secret/osc', language: 'cpp', port: 51301}];
            if (key === `hub show ${root}` && unread) throw Error(`${root}: timed out`);
            if (key === `hub show ${root}`)
              return {
                id: 'h1',
                name: 'Shared Lab',
                path: root,
                shown: root,
                keep: '1y',
                holds: {notes: 2, runs: 1, models: 2, files: 5, bytes: 40},
                fileTypes: {notes: 1, models: 2, runs: 1, media: 1, others: 0},
                recent: [{path: 'notes/intro.md', category: 'notes', modifiedAt: '2026-12-01T00:00:00.000Z', size: 7}],
              };
            if (key === `package status --hub ${root}`)
              return {packages: [{name: 'p1', source: `${root}/packages/p1`}], loose: [], waiting: [], kinds: []};
            if (key === `package check ${root}`) return [];
            if (key === 'runtime list') return {runtimes: [{name: 'julia', version: '1.11'}], errors: [], backends: []};
            if (key === `runtime ps --hub ${root}`)
              return [
                {id: 'l1', runtime: 'julia@1.11', project: root, deps: '/home/secret/deps', state: 'running'},
                {id: 'l2', runtime: 'julia@1.11', project: '/other/hub', deps: '/other/deps', state: 'running'},
              ];
            if (key === 'about') return {paperboat: '0.11.0', home: '/home/secret', apps: [], toolkits: [{name: 'mine', version: '1'}]};
            if (key === `list --guest ${root}` && unread) throw Error(`${root}: timed out`);
            if (key === `list --guest ${root}`)
              return [
                {id: 'package:kit', kind: 'package', label: 'Kit', description: '', alias: [], installed: true},
                {id: 'runtime:julia', kind: 'runtime', label: 'Julia', installed: true},
                {id: 'package:p1', kind: 'package', label: 'P1', package: 'p1', installed: true},
                {id: 'package:not-here', kind: 'package', label: 'Not here', package: 'not-here', installed: false},
              ];
            return [];
          },
        },
      },
    ],
    origin,
  ).listen(held);
  await once(server, 'listening');
  t.after(() => {
    server.closeAllConnections();
    server.close();
  });
  const base = `${origin}/h/h1`;

  // Unauthenticated requests MUST fail closed with 401.
  for (const ep of ['/health', '/overview', '/apps', '/stations', '/packages', '/list', '/runtimes', '/console/commands']) {
    assert.equal((await fetch(`${base}/api/launcher${ep}`)).status, 401, ep);
  }
  assert.equal(
    (
      await fetch(`${base}/api/launcher/console/exec`, {
        method: 'POST',
        headers: {origin, 'content-type': 'application/json'},
        body: JSON.stringify({argv: ['about']}),
      })
    ).status,
    401,
  );

  // Sign in.
  const login = await fetch(`${base}/auth/sign-in`, {
    method: 'POST',
    headers: {origin},
    body: new URLSearchParams({name: 'Ada', code}),
    redirect: 'manual',
  });
  assert.equal(login.status, 303);
  const cookie = login.headers.get('set-cookie')!.split(';')[0];

  const getJson = async (ep: string) => {
    const res = await fetch(`${base}/api/launcher${ep}`, {headers: {cookie}});
    assert.equal(res.status, 200, ep);
    const text = await res.text();
    assert.ok(!text.includes(root), `${ep} leaked hub root`);
    assert.ok(!text.includes('/home/secret'), `${ep} leaked server path`);
    return JSON.parse(text) as Record<string, any>;
  };

  const health = await getJson('/health');
  assert.equal(health.ok, true);
  assert.equal(health.connectivity, 'available');

  const overview = await getJson('/overview');
  assert.deepEqual(overview.fileTypes, {notes: 1, models: 2, runs: 1, media: 1, others: 0});
  assert.equal(overview.holds.files, 5);
  assert.deepEqual(
    overview.recent.map((r: {path: string}) => r.path),
    ['notes/intro.md'],
  );

  const apps = await getJson('/apps');
  assert.equal(apps.apps[0].launchUrl, '/h/h1/malachite/');
  assert.equal(apps.sessions.length, 1);
  assert.equal(apps.sessions[0].id, 's1');

  const stations = await getJson('/stations');
  assert.deepEqual(
    stations.stations.map((s: {name: string; kind: string}) => [s.name, s.kind]),
    [
      ['osc', 'builtin'],
      ['pump', 'custom-pst'],
    ],
  );

  const pkgs = await getJson('/packages');
  assert.equal(pkgs.status.packages[0].source, 'packages/p1');

  assert.deepEqual(
    (await getJson('/list')).rows.map((r: {id: string}) => r.id),
    ['package:kit', 'runtime:julia', 'package:p1'],
  );

  const runtimes = await getJson('/runtimes');
  assert.equal(runtimes.instances.length, 1);
  assert.equal(runtimes.instances[0].id, 'l1');
  assert.equal(runtimes.instances[0].project, '.');

  const denied = await fetch(`${base}/api/launcher/console/exec`, {
    method: 'POST',
    headers: {cookie, origin, 'content-type': 'application/json'},
    body: JSON.stringify({argv: ['package', 'install', 'evil']}),
  });
  assert.equal(denied.status, 403);

  const execOk = await fetch(`${base}/api/launcher/console/exec`, {
    method: 'POST',
    headers: {cookie, origin, 'content-type': 'application/json'},
    body: JSON.stringify({argv: ['about']}),
  });
  assert.equal(execOk.status, 200);
  const execText = await execOk.text();
  assert.ok(!execText.includes('/home/secret'));
  assert.deepEqual(JSON.parse(execText).result, {paperboat: '0.11.0', apps: []});

  // what may be told can't be read: that is said, never "there is none"; the shared apps are known without it
  unread = true;
  for (const ep of ['/overview', '/packages', '/list', '/runtimes']) {
    const res = await fetch(`${base}/api/launcher${ep}`, {headers: {cookie}});
    assert.equal(res.status, 502, ep);
    assert.deepEqual(await res.json(), {
      error: 'The server could not read what it has. Try again, or tell the person who shares the hub.',
    });
  }
  assert.equal((await getJson('/apps')).apps[0].name, 'malachite');
  assert.equal((await getJson('/stations')).stations.length, 2);
});

test('a server that cannot read its list of apps still names the ones it shares, and reads the list again next time', async () => {
  let fails = 1;
  const service = createLauncherService(
    {
      id: 'h1',
      name: 'Furuta Lab',
      base: '/h/h1',
      ports: {malachite: 1},
      token: 'z'.repeat(64),
      apps: [
        {name: 'malachite', label: 'Malachite', opens: ['md']},
        {name: 'simplicial', label: 'Simplicial', opens: ['psf', 'pst']},
      ],
    },
    {
      runCli: async argv => {
        if (argv[0] !== 'app') return [];
        if (fails-- > 0) throw Error('timed out');
        return [{name: 'malachite', label: 'Malachite', installed: {version: '0.9.0', from: ''}}];
      },
    },
  );
  const without = (await service.apps()) as {apps: Record<string, unknown>[]};
  assert.deepEqual(
    without.apps.map(a => [a.name, a.label, a.launchUrl, a.installed, a.runtimes]),
    [
      ['malachite', 'Malachite', '/h/h1/malachite/', {version: '', from: ''}, []],
      ['simplicial', 'Simplicial', '/h/h1/simplicial/', {version: '', from: ''}, []],
    ],
  );
  const read = (await service.apps()) as {apps: Record<string, unknown>[]};
  assert.deepEqual(read.apps, [
    {
      name: 'malachite',
      label: 'Malachite',
      installed: {version: '0.9.0', from: ''},
      runtimes: [],
      sessions: 0,
      launchUrl: '/h/h1/malachite/',
    },
  ]);
});

test('a guest is told which command failed, and nothing of the server it failed on', async t => {
  const base = mkdtempSync(join(tmpdir(), 'pb-share-fails-'));
  t.after(() => rmSync(base, {recursive: true, force: true}));
  const bin = join(base, 'paperboat');
  writeFileSync(bin, '#!/bin/sh\necho "paperboat: cannot read /srv/Ada Lovelace/hub.toml" >&2\nexit 2\n', {mode: 0o755});
  const hub = {id: 'h1', name: 'Furuta Lab', base: '/h/h1', ports: {malachite: 1}, token: 't', apps: []};
  for (const at of [bin, join(base, 'gone')]) // it fails, and it can't start
    assert.deepEqual(await createLauncherService(hub, {root: '/srv/hubs/furuta', bin: at}).consoleExec({argv: ['hub', 'show']}), {
      ok: false,
      status: 500,
      error: 'paperboat hub show failed on the server',
    });
});

// What the CLI answers is the host's own view of the hub (its folder as `path`, `shown` and `locationLabel`): a fake that returns
// what this test wants can't show a leak, so this one runs the real `paperboat` (PAPERBOAT_BIN, else build/paperboat) in a home of its own.
const realCli = process.env.PAPERBOAT_BIN || new URL('../../../build/paperboat', import.meta.url).pathname;

test('a guest is told nothing of where the host keeps the hub (the real CLI)', {skip: !existsSync(realCli)}, async t => {
  const base = mkdtempSync(join(tmpdir(), 'pb-share-real-'));
  const saved = {HOME: process.env.HOME, PAPERBOAT_HOME: process.env.PAPERBOAT_HOME, PAPERBOAT_FROM: process.env.PAPERBOAT_FROM};
  t.after(() => {
    for (const [k, v] of Object.entries(saved)) {
      if (v === undefined) delete process.env[k];
      else process.env[k] = v;
    }
    rmSync(base, {recursive: true, force: true});
  });
  const home = join(base, 'user');
  process.env.HOME = home;
  process.env.PAPERBOAT_HOME = join(base, 'data');
  // the folder is named otherwise than the hub, and with accents: neither may stand for the other in an answer
  const root = join(home, 'Documents', 'Études de Léa');
  mkdirSync(root, {recursive: true});
  execFileSync(realCli, ['hub', 'new', 'Furuta Lab', '--in', root], {env: process.env});
  mkdirSync(join(root, 'notes'));
  writeFileSync(join(root, 'notes', 'intro.md'), '# Intro');
  writeFileSync(join(root, 'flow.psf'), '{}');

  const service = createLauncherService(
    {id: 'h1', name: 'Furuta Lab', base: '/h/h1', ports: {malachite: 1}, token: 't', apps: []},
    {root, bin: realCli},
  );
  const hostWords = [home, base, 'Documents', 'Études', 'Léa', '~/', 'locationLabel":"Études'];
  const noHost = (what: string, answer: unknown) => {
    const text = JSON.stringify(answer);
    for (const w of hostWords) assert.ok(!text.includes(w), `${what} leaked ${w}: ${text}`);
    assert.ok(!/"(path|shown)"/.test(text.replace(/"recent":\[.*?\]/s, '')), `${what} has a path field: ${text}`);
  };

  const overview = (await service.overview()) as ReturnType<typeof toGuestOverview> & object;
  noHost('overview', overview);
  assert.equal(overview.hub.name, 'Furuta Lab');
  assert.equal(overview.hub.locationLabel, 'Furuta Lab', 'the hub is named by its name, not its folder');
  assert.equal(overview.holds.files, 2);
  assert.equal(overview.holds.notes, 1);
  assert.deepEqual(Object.keys(overview).sort(), ['fileTypes', 'holds', 'hub', 'recent']);
  assert.deepEqual(Object.keys(overview.hub).sort(), ['author', 'created', 'id', 'ignore', 'keep', 'locationLabel', 'name', 'schema']);

  const shown = await service.consoleExec({argv: ['hub', 'show']});
  assert.equal(shown.ok, true);
  noHost('console hub show', shown);
  assert.equal((shown as {result: {hub: {locationLabel: string}}}).result.hub.locationLabel, 'Furuta Lab');

  // the hub is trusted (it was made here): a guest isn't told, and has no command that changes it
  const trusted = readFileSync(join(base, 'data', 'trusted-hubs.json'), 'utf8');
  assert.equal(JSON.parse(trusted).hubs.length, 1);
  for (const answer of [overview, shown]) assert.ok(!JSON.stringify(answer).includes('trust'));
  for (const argv of [
    ['hub', 'untrust', root],
    ['hub', 'trust', 'h1'],
  ])
    assert.equal((await service.consoleExec({argv})).ok, false);
  assert.equal(readFileSync(join(base, 'data', 'trusted-hubs.json'), 'utf8'), trusted);

  // the folder gone: the CLI's refusal names it as ~/…, and a guest reads none of it
  renameSync(root, join(home, 'elsewhere'));
  const gone = await service.consoleExec({argv: ['hub', 'show']});
  noHost('console hub show of a missing folder', gone);
  noHost(
    'overview of a missing folder',
    await service.overview().then(
      v => v,
      (e: Error) => ({error: e.message}),
    ),
  );
});

// A server whose podman and docker hang: `runtime list` takes as long as both of their probes. The Launcher gives up
// after 15 s and says it can't reach the hub, so the gateway has to answer well before that.
test('a podman that hangs is said as runtimes that did not answer, not as a hub out of reach (the real CLI)', {
  skip: !existsSync(realCli) || process.platform === 'win32',
}, async t => {
  const base = mkdtempSync(join(tmpdir(), 'pb-slow-'));
  const names = ['HOME', 'PATH', 'PAPERBOAT_HOME', 'PAPERBOAT_RUNTIME_DIR', 'PAPERBOAT_FROM'] as const;
  const saved = names.map(k => [k, process.env[k]] as const);
  const env = {HOME: join(base, 'user'), PAPERBOAT_HOME: join(base, 'data'), PAPERBOAT_RUNTIME_DIR: join(base, 'run')};
  const bin = join(base, 'bin');
  mkdirSync(bin);
  mkdirSync(env.PAPERBOAT_RUNTIME_DIR, {mode: 0o700});
  for (const engine of ['podman', 'docker']) writeFileSync(join(bin, engine), '#!/bin/sh\nexec sleep 30\n', {mode: 0o755});
  Object.assign(process.env, env, {PATH: `${bin}:${process.env.PATH}`});
  t.after(() => {
    try {
      execFileSync(realCli, ['daemon', 'stop'], {env: process.env, stdio: 'ignore'});
    } finally {
      for (const [k, v] of saved) {
        if (v === undefined) delete process.env[k];
        else process.env[k] = v;
      }
      rmSync(base, {recursive: true, force: true});
    }
  });
  const root = join(env.HOME, 'Documents', 'Furuta Lab');
  mkdirSync(root, {recursive: true});
  execFileSync(realCli, ['hub', 'new', 'Furuta Lab', '--in', root], {env: process.env});
  const service = createLauncherService(
    {id: 'h1', name: 'Furuta Lab', base: '/h/h1', ports: {malachite: 1}, token: 't', apps: []},
    {root, bin: realCli},
  );

  const asked = Date.now();
  await assert.rejects(service.runtimes(), {message: "The server's runtimes didn't answer."});
  assert.ok(Date.now() - asked < 14_000, 'the Launcher waits 15 s');
  // the rest of the hub is answered meanwhile
  assert.equal((await service.overview()).hub.name, 'Furuta Lab');
});

test('what a command does not give in time is named, and what the gateway has is still answered', async t => {
  const base = mkdtempSync(join(tmpdir(), 'pb-late-'));
  t.after(() => rmSync(base, {recursive: true, force: true}));
  const root = join(base, 'hub');
  mkdirSync(join(root, 'stations'), {recursive: true});
  writeFileSync(join(root, 'stations', 'pump.pst'), 'pst');
  // the list a guest may know comes at once; stations, packages and the Console's own command do not
  const bin = join(base, 'paperboat');
  writeFileSync(bin, '#!/bin/sh\ncase "$1" in list) echo "[]" ;; *) exec sleep 30 ;; esac\n', {mode: 0o755});
  const service = createLauncherService(
    {
      id: 'h1',
      name: 'Furuta Lab',
      base: '/h/h1',
      ports: {malachite: 1},
      token: 't',
      apps: [{name: 'malachite', label: 'Malachite', opens: []}],
    },
    {root, bin, answerMs: 500},
  );

  const stations = (await service.stations()) as {stations: {relPath?: string}[]; unanswered?: string};
  assert.equal(stations.unanswered, "The server's stations didn't answer.");
  assert.deepEqual(
    stations.stations.map(s => s.relPath),
    ['stations/pump.pst'],
    "the hub's own are read by the gateway",
  );
  await assert.rejects(service.packages(), {message: "The server's packages didn't answer."});
  await assert.rejects(service.runtimes(), {message: "The server's runtimes didn't answer."});
  const apps = (await service.apps()) as unknown as {apps: {name: string}[]};
  assert.deepEqual(
    apps.apps.map(a => a.name),
    ['malachite'],
    'the apps the hub shares are named whatever `app list` does',
  );
  assert.deepEqual(await service.consoleExec({argv: ['about']}), {
    ok: false,
    status: 502,
    error: "paperboat about didn't answer on the server",
  });
});

test("the hub's author is told to the host alone, on the overview and in the Console", async t => {
  const launcher = {
    root: '/srv/hubs/furuta',
    listStations: async () => ({stations: []}),
    runCli: async (argv: string[]) =>
      argv[0] === 'hub' ? {id: 'a', name: 'Rig', author: 'serveruser', holds: {files: 1}, fileTypes: {notes: 1}, recent: []} : [],
  };
  const {ask, signIn, hostOf, a} = await shared(t, {a: () => ({launcher})});
  const people = [await hostOf(a), await signIn('Ada')];
  const told = [];
  for (const cookie of people) {
    const overview = (await ask('/h/a/api/launcher/overview', {cookie})).body;
    const shown = (await ask('/h/a/api/launcher/console/exec', {cookie, json: {argv: ['hub', 'show']}})).body;
    told.push([overview.hub.author, shown.result.hub.author]);
  }
  assert.deepEqual(told, [
    ['serveruser', 'serveruser'],
    ['', ''],
  ]);
});

test('toGuestOverview keeps the whitelisted fields and nothing else', () => {
  const guest = toGuestOverview(
    {
      id: 'h1',
      name: 'Lab',
      path: '/srv/x/lab',
      shown: '~/lab',
      locationLabel: 'lab',
      place: 'dropbox',
      keep: 'weekly',
      holds: {notes: 1, runs: 0, models: 0, files: 2, bytes: 3, extra: '/srv/x'},
      fileTypes: {notes: 1, models: 0, runs: 0, media: 0, others: 1},
      recent: [{path: 'a.md', category: 'notes', modifiedAt: '2026-12-01T00:00:00.000Z', size: 1, abs: '/srv/x/lab/a.md'}],
    },
    'Lab',
  )!;
  assert.deepEqual(guest.hub, {
    id: 'h1',
    name: 'Lab',
    locationLabel: 'Lab',
    author: '',
    created: '',
    keep: 'always',
    ignore: '',
    schema: 0,
  });
  assert.deepEqual(guest.holds, {notes: 1, runs: 0, models: 0, files: 2, bytes: 3});
  assert.deepEqual(guest.recent, [{path: 'a.md', category: 'notes', modifiedAt: '2026-12-01T00:00:00.000Z', size: 1}]);
  assert.equal(toGuestOverview(null, 'Lab'), null);
  assert.equal(toGuestOverview({id: 'x'}, 'Lab'), null);
});

test("every answer names only what the guest's list has, field by field", () => {
  const hub = '/srv/ada/furuta';
  const row = (id: string, more = {}) => ({id, kind: id.split(':')[0], label: id, installed: true, ...more});
  const list = [
    row('app:solid', {package: 'solid'}),
    row('runtime:julia'),
    row('package:kit', {package: 'kit'}),
    row('example:kit/hello', {package: 'kit'}),
    row('runtime:rust', {package: 'rust-rt', installed: false}),
  ];
  const guest = guestAnswers(list, [{name: 'malachite'}], hub);
  assert.deepEqual(
    guest.list().map(r => r.id),
    ['app:solid', 'runtime:julia', 'package:kit', 'example:kit/hello'],
    'a guest installs nothing',
  );
  const here = {version: '1.0.0', from: '/srv/ada/checkout'};

  assert.deepEqual(
    guest.apps([
      {
        name: 'malachite',
        label: 'Malachite',
        installed: here,
        sessions: 7,
        source: 'checkout',
        index: 'lab',
        runtimes: ['labrt@1', 'julia@1.11'],
      },
      {name: 'solid', label: 'Solid', installed: here, package: 'solid', source: 'index', icon: '/srv/i.png', newField: 'x'},
      {name: 'mine', label: 'My app', installed: here},
      {name: 'julix', label: 'Julix', installed: null},
    ]),
    [
      {name: 'malachite', label: 'Malachite', installed: {version: '1.0.0', from: ''}, runtimes: ['julia@1.11']},
      {name: 'solid', label: 'Solid', package: 'solid', source: 'index', installed: {version: '1.0.0', from: ''}, runtimes: []},
    ],
  );

  assert.deepEqual(
    guest
      .sessions([
        {id: 's1', app: 'malachite', project: hub},
        {id: 's2', app: 'mine', project: hub},
        {id: 's3', app: 'malachite', project: '/srv/ada/other'},
      ])
      .map(s => s.id),
    ['s1'],
  );

  assert.deepEqual(
    guest.stations([
      {name: 'scratchpad', source: 'builtin', language: 'cpp', description: 'd', dir: '/opt/s', port: 51301},
      {name: 'arm', source: 'package', package: 'kit'},
      {name: 'rig', source: 'package', package: 'thesis-tools'},
      {name: 'pump', source: 'installed', dir: '/srv/ada/stations/pump'},
      {name: 'tank', source: 'toolkit'},
    ]),
    [
      {name: 'scratchpad', description: 'd', language: 'cpp', source: 'builtin'},
      {name: 'arm', source: 'package', package: 'kit'},
    ],
  );

  assert.deepEqual(
    guest.examples([
      {id: 'kit/hello', name: 'Hello', package: 'kit', path: '/srv/x', root: '/srv'},
      {id: 'thesis-tools/pole', name: 'Pole'},
      {id: 'own', name: 'Own'},
    ]),
    [{id: 'kit/hello', name: 'Hello', package: 'kit'}],
  );

  const runtimes = guest.runtimes({
    runtimes: [
      {id: 'julia@1.9.0', name: 'julia', version: '1.9.0'},
      {id: 'julia@1.11.9', name: 'julia', version: '1.11.9', source: '/opt/runtime.toml', modes: ['session']},
      {id: 'labrt@0.1.0', name: 'labrt', version: '0.1.0'},
    ],
    errors: ['/srv/ada/half.runtime.toml: name: missing'],
    order: ['podman'],
    backends: [{name: 'podman', available: true, detail: 'podman 6.2.1', reason: 'no socket', machine: {name: 'adas-machine'}}],
  });
  assert.deepEqual(runtimes, {
    runtimes: [{id: 'julia@1.11.9', name: 'julia', version: '1.11.9', modes: ['session']}],
    errors: [],
    order: ['podman'],
    backends: [{name: 'podman', available: true, detail: 'podman 6.2.1'}],
  });

  assert.deepEqual(
    guest.instances([
      {id: 'l1', runtime: 'julia@1.11.9', owner: 'malachite:notes', project: hub, deps: '/srv/deps', state: 'idle', error: 'e'},
      {id: 'l2', runtime: 'julia@1.11.9', owner: 'mine:x', project: `${hub}/runs`, state: 'idle'},
      {id: 'l3', runtime: 'labrt@0.1.0', owner: 'cli', project: hub},
      {id: 'l4', runtime: 'julia@1.11.9', owner: 'cli', project: '/srv/ada/other'},
    ]),
    [
      {id: 'l1', runtime: 'julia@1.11.9', state: 'idle', owner: 'malachite', project: '.', error: ''},
      {id: 'l2', runtime: 'julia@1.11.9', state: 'idle', owner: '', project: '.', error: ''},
    ],
  );

  const addon = (name: string, owners: string[], more = {}) => ({
    kind: 'toolkit',
    name,
    owner: owners[0] ?? 'loose',
    owners,
    by: 'solid',
    ...more,
  });
  const status = guest.packages({
    packages: [
      {
        name: 'kit',
        version: '1.0.0',
        icon: '/srv/kit.svg',
        hub: null,
        addons: [addon('arm', ['kit', 'thesis-tools'], {goes_to: {by: 'mine', label: 'My app'}, why: 'waits for mine'})],
        pinned_by: {app: 'mine', label: 'My app', version: '1'},
        used_by: [
          {app: 'solid', label: 'Solid'},
          {app: 'mine', label: 'My app'},
        ],
      },
      {name: 'thesis-tools', version: '1.0.0', addons: []},
    ],
    loose: [addon('Lib', [])],
    waiting: [addon('leg', ['kit']), addon('pole', ['thesis-tools'])],
    kinds: [
      {kind: 'app', by: 'paperboat', label: 'Apps', version: '1'},
      {kind: 'julia-package', by: 'runtime julia', label: 'Julia', version: '1'},
      {kind: 'lab-part', by: 'runtime labrt', label: 'Lab', version: '1'},
      {kind: 'my-part', by: 'mine', label: 'My part', version: '1'},
    ],
    hub: {path: hub},
  });
  const part = (name: string) => ({kind: 'toolkit', name, by: 'solid', owner: 'kit', owners: ['kit'], goes_to: null});
  assert.deepEqual(status, {
    packages: [
      {
        name: 'kit',
        version: '1.0.0',
        icon: null,
        hub: null,
        addons: [part('arm')],
        pinned_by: null,
        used_by: [{app: 'solid', label: 'Solid'}],
      },
    ],
    loose: [],
    waiting: [part('leg')],
    kinds: [
      {kind: 'app', by: 'paperboat', label: 'Apps', version: '1'},
      {kind: 'julia-package', by: 'runtime julia', label: 'Julia', version: '1'},
    ],
  });

  // a package the hub's own hub.toml asks for is named, the host's own too, and only by that name
  assert.deepEqual(
    guest.checks([
      {kind: 'package', name: 'thesis-tools', range: '^1', state: 'ok', have: '1.0.0', from: '/srv/ada/thesis-tools', install: null},
      {
        kind: 'package',
        name: 'legs',
        range: '^2',
        state: 'old',
        have: '1.0.0',
        from: null,
        install: {package: 'legs', index: 'lab'},
        why: 'w',
      },
      {kind: 'package', name: 'rig', range: '1.0.0', state: 'missing', have: null, path: `${hub}/packages/rig`, clash: true},
    ]),
    [
      {kind: 'package', name: 'thesis-tools', range: '^1', state: 'ok', have: '1.0.0'},
      {kind: 'package', name: 'legs', range: '^2', state: 'old', have: '1.0.0'},
      {kind: 'package', name: 'rig', range: '1.0.0', state: 'missing', have: null, path: `${hub}/packages/rig`},
    ],
  );

  assert.deepEqual(
    guest.about({
      paperboat: '0.16.0',
      channel: 'beta',
      home: '/srv/ada',
      daemon: {pid: 7},
      apps: [
        {name: 'malachite', version: '1', from: '/srv/m'},
        {name: 'mine', version: '1'},
      ],
      toolkits: [{name: 'thesis', version: '1'}],
    }),
    {paperboat: '0.16.0', apps: [{name: 'malachite', version: '1'}]},
  );

  // the list unread: the shared apps, and of the rest that it couldn't be read
  const blind = guestAnswers(null, [{name: 'malachite'}], hub);
  assert.throws(() => blind.list(), ListUnread);
  assert.deepEqual(
    blind
      .apps([
        {name: 'malachite', installed: here},
        {name: 'solid', installed: here},
      ])
      .map(a => a.name),
    ['malachite'],
  );
  for (const answer of [blind.packages, blind.runtimes, blind.instances, blind.examples]) assert.throws(() => answer([]), ListUnread);
});

test("a guest's answers from the real CLI: Paperboat's and the hub's packages, not the host's own", {
  skip: !existsSync(realCli),
}, async t => {
  const base = realpathSync(mkdtempSync(join(tmpdir(), 'pb-share-rows-'))); // a Mac's is reached through a link
  const saved = {...process.env};
  t.after(() => {
    paperboat('daemon', 'stop');
    for (const name of ['rig', 'thesis-tools']) paperboat('package', 'remove', name); // their examples are read-only
    process.env = saved;
    rmSync(base, {recursive: true, force: true});
  });
  const write = (file: string, text: string, mode = 0o644) => {
    mkdirSync(dirname(file), {recursive: true});
    writeFileSync(file, text, {mode});
  };
  const pkg = (name: string, more = '') => `paperboat-package = 1\n[package]\nname = "${name}"\nversion = "1.0.0"\n${more}`;
  const example = `[[addon]]\nkind = "example"\nname = "pole"\nsource = { path = "examples/pole" }\n`;
  const runtime = `[[addon]]\nkind = "runtime"\nname = "labrt"\nsource = { path = "lab.runtime.toml" }\n`;
  const data = join(base, 'shipped');
  const index = join(base, 'paperboats-index');
  write(join(data, 'apps.toml'), '');
  write(join(data, 'indexes.toml'), `[[index]]\nname = "own"\nsource = "${index}"\n`);
  write(join(index, 'index.toml'), 'paperboat-index = 1\nname = "own"\n');
  write(join(index, 'packages/kit/1.0.0.toml'), pkg('kit', 'label = "Kit"\ndescription = "Tools."\n'));
  write(join(index, 'packages/absent/1.0.0.toml'), pkg('absent'));
  process.env = {
    ...saved,
    HOME: join(base, 'user'),
    PAPERBOAT_HOME: join(base, 'user', 'data'),
    PAPERBOAT_RUNTIME_DIR: join(base, 'run'),
    PAPERBOAT_DATA_DIR: data,
    PAPERBOAT_GITHUB_API: 'file:///nowhere',
    PAPERBOAT_BACKENDS: 'native',
  };
  const paperboat = (...args: string[]) => execFileSync(realCli, args, {env: process.env, encoding: 'utf8'});
  const root = join(base, 'user', 'Études de Léa');
  mkdirSync(root, {recursive: true});
  paperboat('hub', 'new', 'Furuta Lab', '--in', root);
  for (const [folder, name] of [
    [join(root, 'packages', 'rig'), 'rig'],
    [join(base, 'user', 'thesis-tools'), 'thesis-tools'],
  ]) {
    write(join(folder, 'paperboat-package.toml'), pkg(name, name === 'rig' ? example : example + runtime));
    write(join(folder, 'examples/pole/example.toml'), 'kind = "flow"\napp = "simplicial"\nname = "Pole"\n');
  }
  write(
    join(base, 'user', 'thesis-tools', 'lab.runtime.toml'),
    'name = "labrt"\nversion = "0.1.0"\nprotocol = "paperboat-runtime/0"\nmodes = ["exec"]\n[native]\nrequires = "sh"\n',
  );
  const mine = join(base, 'user', 'my-app');
  write(
    join(mine, 'app.toml'),
    'name = "mine"\nlabel = "My unpublished app"\ndescription = "Mine."\nlaunch = "serve"\nport = 27265\ncommands = ["mine"]\n',
  );
  write(join(mine, 'commands.toml'), '[[command]]\nid = "mine.go"\nname = "mine go"\ndesc = "Goes"\n');
  write(join(mine, 'serve'), '#!/bin/sh\n', 0o755);
  paperboat('package', 'install', 'kit');
  paperboat('package', 'install', '--from', join(root, 'packages', 'rig'), '--hub', root);
  paperboat('package', 'install', '--from', join(base, 'user', 'thesis-tools'));
  paperboat('app', 'install', 'mine', '--from', mine);
  const host = JSON.parse(paperboat('list', '--json')).map((r: {id: string}) => r.id);
  for (const id of ['package:kit', 'package:absent', 'example:rig/pole', 'example:thesis-tools/pole', 'app:mine', 'runtime:labrt'])
    assert.ok(host.includes(id), `the host's own list has ${id}: ${host}`);

  const service = (folder: string) =>
    createLauncherService(
      {id: 'h1', name: 'Furuta Lab', base: '/h/h1', ports: {malachite: 1}, token: 't', apps: []},
      {root: folder, bin: realCli},
    );
  const shared = (folder: string) => service(folder).list();
  const rows = (await shared(root)).rows.filter(r => r.kind !== 'runtime'); // the runtimes that ship are this build's
  assert.deepEqual(
    rows.map(r => r.id),
    ['example:rig/pole', 'package:kit'],
  );
  const text = JSON.stringify(rows);
  for (const word of [base, 'Études', 'thesis', 'unpublished', 'mine', 'own', 'absent', '1.0.0', 'from', 'hub'])
    assert.ok(!text.includes(word), `a guest reads ${word}: ${text}`);
  // in another hub that the host shares, this one's packages are the host's own
  const other = join(base, 'user', 'other');
  mkdirSync(other);
  assert.deepEqual(
    (await shared(other)).rows.filter(r => r.kind !== 'runtime').map(r => r.id),
    ['package:kit'],
  );

  // every other answer, each with something in it, names none of the host's own either
  const guest = service(root);
  const hostSays = (...args: string[]) => paperboat(...args, '--json');
  assert.match(hostSays('runtime', 'list') + hostSays('package', 'status') + hostSays('app', 'list'), /labrt.*thesis-tools.*unpublished/s);
  const packages = (await guest.packages()) as unknown as {status: {packages: {name: string; source: string}[]}};
  assert.deepEqual(
    packages.status.packages.map(p => [p.name, p.source]),
    [
      ['kit', 'index:own kit@1.0.0'],
      ['rig', 'packages/rig'],
    ],
  );
  const catalog = (await guest.runtimes()) as unknown as {catalog: {runtimes: {name: string}[]}};
  assert.ok(catalog.catalog.runtimes.length, 'the runtimes that ship');
  const answers: Record<string, unknown> = {
    apps: await guest.apps(),
    stations: await guest.stations(),
    packages,
    runtimes: catalog,
    commands: await guest.consoleCommands(),
  };
  for (const c of await guest.consoleCommands()) {
    if (c.name === 'station list') continue; // Simplicial's, which isn't here
    const out = await guest.consoleExec({argv: c.name.split(' ')});
    assert.ok(out.ok, c.name);
    answers[c.name] = out.result;
  }
  for (const [what, answer] of Object.entries(answers))
    for (const word of [base, 'thesis', 'unpublished', 'mine', 'labrt', 'Not published', '<server>'])
      assert.ok(!JSON.stringify(answer).includes(word), `${what}: a guest reads ${word}: ${JSON.stringify(answer)}`);

  // but one that the hub asks for is said to be here, by the name the hub gives it
  const hubToml = join(root, '.paperboat', 'hub.toml');
  writeFileSync(hubToml, `${readFileSync(hubToml, 'utf8')}\n[packages]\nthesis-tools = "^1.0.0"\n`);
  assert.deepEqual((await guest.packages()).checks, [{kind: 'package', name: 'thesis-tools', range: '^1.0.0', state: 'ok', have: '1.0.0'}]);
});
