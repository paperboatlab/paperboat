import {test} from 'node:test';
import assert from 'node:assert/strict';
import http from 'node:http';
import {execFileSync} from 'node:child_process';
import {existsSync, mkdirSync, mkdtempSync, renameSync, rmSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import type {AddressInfo} from 'node:net';
import {once} from 'node:events';
import {dirname, join} from 'node:path';
import {gateway} from '../src/gateway.ts';
import {toGuestList} from '../src/guest.ts';
import {createLauncherService, resolveAllowlistedArgv, toGuestOverview} from '../src/launcher.ts';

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
      .createServer((req, res) => {
        if (req.url === '/api/hub/overview') {
          res.writeHead(404).end(); // Force fallback path so we verify it directly.
          return;
        }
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
  const probe = http.createServer().listen(0, host);
  await once(probe, 'listening');
  const port = (probe.address() as AddressInfo).port;
  probe.close();
  await once(probe, 'close');
  const origin = `http://${host}:${port}`;
  const server = gateway(
    [
      {
        id: 'h1',
        name: 'Shared Lab',
        token: 'z'.repeat(64),
        ports: {malachite: await backend(), simplicial: await backend()},
        readCode: () => code,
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
            if (key === `package status --hub ${root}`)
              return {packages: [{name: 'p1', source: `${root}/packages/p1`}], loose: [], waiting: [], kinds: []};
            if (key === `package check ${root}`) return [];
            if (key === 'runtime list') return {runtimes: [{name: 'julia', version: '1.11'}], errors: [], backends: []};
            if (key === `runtime ps --hub ${root}`)
              return [
                {id: 'l1', runtime: 'julia@1.11', project: root, deps: '/home/secret/deps', state: 'running'},
                {id: 'l2', runtime: 'julia@1.11', project: '/other/hub', deps: '/other/deps', state: 'running'},
              ];
            if (key === 'about') return {version: '0.11.0', home: '/home/secret'};
            if (key === 'list')
              return [
                {id: 'package:kit', kind: 'package', label: 'Kit', description: '', alias: [], installed: true, from: 'paperboat'},
                {
                  id: 'package:mine',
                  kind: 'package',
                  label: '/home/secret/mine',
                  description: '',
                  alias: [],
                  installed: true,
                  from: 'yours',
                },
              ];
            return [];
          },
        },
      },
    ],
    origin,
  ).listen(port, host);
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
  assert.equal(overview.recent.length, 5);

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
    ['package:kit'],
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
  assert.equal(JSON.parse(execText).result.version, '0.11.0');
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
    {name: 'malachite', label: 'Malachite', installed: {version: '0.9.0', from: ''}, launchUrl: '/h/h1/malachite/'},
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

  const overview = (await service.overview({})) as ReturnType<typeof toGuestOverview> & object;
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

  // the folder gone: the CLI's refusal names it as ~/…, and a guest reads none of it
  renameSync(root, join(home, 'elsewhere'));
  const gone = await service.consoleExec({argv: ['hub', 'show']});
  noHost('console hub show of a missing folder', gone);
  noHost(
    'overview of a missing folder',
    await service.overview({}).then(
      v => v,
      (e: Error) => ({error: e.message}),
    ),
  );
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

test('toGuestList: what the server has of Paperboat and of this hub, field by field; nothing of the host, another hub or an unknown source', t => {
  const hub = mkdtempSync(join(tmpdir(), 'pb-share-list-'));
  t.after(() => rmSync(hub, {recursive: true, force: true}));
  mkdirSync(join(hub, 'other'));
  const row = (id: string, more = {}) => ({
    id,
    kind: 'package',
    label: id,
    description: 'd',
    alias: ['w'],
    installed: true,
    from: 'paperboat',
    ...more,
  });
  const rows = toGuestList(
    [
      row('package:kit', {
        package: 'kit',
        path: '/srv/ada/kit',
        version: '1.0.0',
        index: 'lab',
        source: 'index:lab kit@1.0.0',
        new_field: {path: '/srv'},
      }),
      row('solid.pad', {kind: 'action', on: ['face', 7], app: 'solid', alias: ['pull', {x: 1}]}),
      row('package:rig', {from: 'hub', hub: join(hub, 'other', '..'), package: 'rig'}),
      row('package:not-here', {installed: false}),
      row('package:maybe', {installed: 'true'}),
      row('package:mine', {from: 'yours'}),
      row('package:another-hub', {from: 'hub', hub: join(hub, 'other')}),
      row('package:hub-gone', {from: 'hub', hub: '/no/such/hub'}),
      row('package:no-hub', {from: 'hub'}),
      row('package:no-source', {from: undefined}),
      null,
      'text',
    ],
    hub,
  );
  const guest = (id: string, more = {}) => ({
    id,
    kind: 'package',
    label: id,
    description: 'd',
    alias: ['w'],
    on: [],
    app: '',
    package: '',
    installed: true,
    ...more,
  });
  assert.deepEqual(rows, [
    guest('package:kit', {package: 'kit'}),
    guest('solid.pad', {kind: 'action', on: ['face'], app: 'solid', alias: ['pull']}),
    guest('package:rig', {package: 'rig'}),
  ]);
  assert.deepEqual(toGuestList([row('package:rig', {from: 'hub', hub})]), [], 'a share with no folder has no packages of its own');
  assert.deepEqual(toGuestList({error: 'no'}, hub), []);
});

test("a guest's list from the real CLI: Paperboat's and the hub's packages, not the host's own", {skip: !existsSync(realCli)}, async t => {
  const base = mkdtempSync(join(tmpdir(), 'pb-share-rows-'));
  const saved = {...process.env};
  t.after(() => {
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
  };
  const paperboat = (...args: string[]) => execFileSync(realCli, args, {env: process.env, encoding: 'utf8'});
  const root = join(base, 'user', 'Études de Léa');
  mkdirSync(root, {recursive: true});
  paperboat('hub', 'new', 'Furuta Lab', '--in', root);
  for (const [folder, name] of [
    [join(root, 'packages', 'rig'), 'rig'],
    [join(base, 'user', 'thesis-tools'), 'thesis-tools'],
  ]) {
    write(join(folder, 'paperboat-package.toml'), pkg(name, example));
    write(join(folder, 'examples/pole/example.toml'), 'kind = "flow"\napp = "simplicial"\nname = "Pole"\n');
  }
  const mine = join(base, 'user', 'my-app');
  write(join(mine, 'app.toml'), 'name = "mine"\nlabel = "My unpublished app"\ndescription = "Mine."\nlaunch = "serve"\nport = 27265\n');
  write(join(mine, 'serve'), '#!/bin/sh\n', 0o755);
  paperboat('package', 'install', 'kit');
  paperboat('package', 'install', '--from', join(root, 'packages', 'rig'), '--hub', root);
  paperboat('package', 'install', '--from', join(base, 'user', 'thesis-tools'));
  paperboat('app', 'install', 'mine', '--from', mine);
  const host = JSON.parse(paperboat('list', '--json')).map((r: {id: string}) => r.id);
  for (const id of ['package:kit', 'package:absent', 'example:rig/pole', 'example:thesis-tools/pole', 'app:mine'])
    assert.ok(host.includes(id), `the host's own list has ${id}: ${host}`);

  const shared = (folder: string) =>
    createLauncherService(
      {id: 'h1', name: 'Furuta Lab', base: '/h/h1', ports: {malachite: 1}, token: 't', apps: []},
      {root: folder, bin: realCli},
    ).list();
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
});
