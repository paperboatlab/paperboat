import '../../../scripts/own-folders.mts';
import {test} from 'node:test';
import assert from 'node:assert/strict';
import {existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync, symlinkSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join} from 'node:path';
import {
  HUB_META_DIR,
  HUB_TOML_NAME,
  createScopedClient,
  discoverHubPstFiles,
  fakeTransport,
  isPathWithinRoot,
  mergeScopedStations,
  needsHttps,
  parseRemoteHubUrl,
  readHubMeta,
  remoteHubPartition,
  sanitizeHostPaths,
  withRecentHub,
  type RecentHubEntry,
} from '../src/index.ts';
import {hubIgnoreTest} from '../src/stations-fs.ts';

function makeTempHub(t: import('node:test').TestContext, id = 'lab-1', extraToml = '') {
  const dir = mkdtempSync(join(tmpdir(), 'pb-hub-test-'));
  t.after(() => rmSync(dir, {recursive: true, force: true}));
  mkdirSync(join(dir, HUB_META_DIR), {recursive: true});
  writeFileSync(
    join(dir, HUB_META_DIR, HUB_TOML_NAME),
    `id = "${id}"\nname = "Pump Lab"\nauthor = "Ada"\ncreated = "2026-12-01T00:00:00Z"\nkeep = "1y"\nignore = "scratch/"\nschema = 1\n${extraToml}`,
  );
  return dir;
}

test('parseRemoteHubUrl allows https anywhere and http on the local network only', () => {
  assert.deepEqual(parseRemoteHubUrl('http://127.0.0.1:30470/h/lab_1/'), {
    origin: 'http://127.0.0.1:30470',
    hubId: 'lab_1',
    url: 'http://127.0.0.1:30470/h/lab_1',
    basePath: '/h/lab_1',
  });
  assert.deepEqual(parseRemoteHubUrl('https://lab.example.org/h/abc-123'), {
    origin: 'https://lab.example.org',
    hubId: 'abc-123',
    url: 'https://lab.example.org/h/abc-123',
    basePath: '/h/abc-123',
  });
  for (const host of [
    'server.local',
    'Server.LOCAL:30470',
    '192.168.1.20',
    '10.0.0.7',
    '172.31.255.1',
    '169.254.3.4',
    '[fd12:3456::1]',
    '[fe80::1]',
  ])
    assert.ok(parseRemoteHubUrl(`http://${host}/h/abc`), host);
  // a name that only looks like one of the network, and addresses that a router passes on
  for (const host of [
    'lab.example.org',
    'local.example.org',
    '10.example.org',
    'mylocal',
    '8.8.8.8',
    '172.32.0.1',
    '192.169.0.1',
    '[2001:db8::1]',
    '[fd::1]',
  ])
    assert.equal(parseRemoteHubUrl(`http://${host}/h/abc`), null, host);
  // what is said to an address that only https would do for
  assert.equal(needsHttps(' http://lab.example.org/h/abc '), true);
  for (const other of ['http://server.local/h/abc', 'https://lab.example.org/h/abc', 'lab.example.org', 'ftp://lab.example.org'])
    assert.equal(needsHttps(other), false, other);
  assert.equal(parseRemoteHubUrl('https://user:pass@lab.example.org/h/abc'), null);
  assert.equal(parseRemoteHubUrl('https://lab.example.org/not-a-hub'), null);
  assert.equal(parseRemoteHubUrl('https://lab.example.org/h/bad..id'), null);
  assert.equal(remoteHubPartition('remote-lab 1'), 'persist:remote-hub-remote-lab_1');
});

test('discoverHubPstFiles finds custom .pst stations and skips hidden/ignored/symlink escapes', t => {
  const hub = makeTempHub(t);
  const outside = mkdtempSync(join(tmpdir(), 'pb-outside-'));
  t.after(() => rmSync(outside, {recursive: true, force: true}));
  writeFileSync(join(outside, 'secret.pst'), 'secret');

  mkdirSync(join(hub, 'stations'), {recursive: true});
  mkdirSync(join(hub, '.git'), {recursive: true});
  mkdirSync(join(hub, 'node_modules', 'pkg'), {recursive: true});
  mkdirSync(join(hub, 'scratch'), {recursive: true});
  writeFileSync(join(hub, 'pump.pst'), 'root');
  writeFileSync(join(hub, 'stations', 'valve.pst'), 'nested');
  writeFileSync(join(hub, HUB_META_DIR, 'hidden.pst'), 'hidden');
  writeFileSync(join(hub, '.git', 'git.pst'), 'hidden');
  writeFileSync(join(hub, 'node_modules', 'pkg', 'dep.pst'), 'dep');
  writeFileSync(join(hub, 'scratch', 'ignored.pst'), 'ignored');
  symlinkSync(join(outside, 'secret.pst'), join(hub, 'escape.pst'));

  const found = discoverHubPstFiles(hub, {includeAbsolutePath: false});
  assert.deepEqual(
    found.map(f => ({name: f.name, relPath: f.relPath, path: f.path})),
    [
      {name: 'pump', relPath: 'pump.pst', path: undefined},
      {name: 'valve', relPath: 'stations/valve.pst', path: undefined},
    ],
  );

  // the hub's `ignore` as every list of the hub reads it
  mkdirSync(join(hub, 'drafts'));
  for (const f of ['old.pst', 'stations/old.pst', 'p1.pst', 'p12.pst', 'drafts/new.pst', 'drafts.pst']) writeFileSync(join(hub, f), '');
  assert.deepEqual(
    discoverHubPstFiles(hub, {ignore: '/old.pst p?.pst drafts/ scratch/ stations/* !stations/old.pst'}).map(f => f.relPath),
    ['drafts.pst', 'p12.pst', 'pump.pst', 'stations/old.pst'],
  );
});

test('mergeScopedStations keeps built-in and example/package stations and scopes custom .pst to active hub', () => {
  const base = [
    {name: 'oscillator', source: 'builtin', dir: '/opt/simplicial/builtin/osc', language: 'cpp', port: 51301},
    {name: 'tank-demo', source: 'example', dir: '/home/u/.local/share/paperboat/examples/tank', language: 'python', port: 51302},
    {
      name: 'pkg-motor',
      source: 'package',
      package: 'motors',
      dir: '/home/u/.local/share/paperboat/pkg/motor',
      language: 'julia',
      port: 51303,
    },
    {name: 'user-local', source: 'installed', dir: '/home/u/stations/user-local', language: 'cpp', port: 51304},
  ];
  const pst = [
    {name: 'pump', relPath: 'stations/pump.pst', path: '/hub/stations/pump.pst', size: 12, modifiedAt: '2026-12-01T00:00:00.000Z'},
  ];

  const scoped = mergeScopedStations(base, pst, [], {hubActive: true});
  assert.deepEqual(
    scoped.map(s => [s.name, s.kind, s.editable]),
    [
      ['oscillator', 'builtin', false],
      ['tank-demo', 'example', false],
      ['pkg-motor', 'package', false],
      ['pump', 'custom-pst', true],
    ],
  );

  const user = mergeScopedStations(base, pst, [], {hubActive: false});
  assert.deepEqual(
    user.map(s => s.name),
    ['oscillator', 'tank-demo', 'pkg-motor', 'user-local'],
  );
});

test('sanitizeHostPaths, isPathWithinRoot, and withRecentHub behave strictly', () => {
  assert.equal(isPathWithinRoot('/hub/a/sub', '/hub/a'), true);
  assert.equal(isPathWithinRoot('/hub/a', '/hub/a'), true);
  assert.equal(isPathWithinRoot('/hub/ab', '/hub/a'), false);
  const scrubbed = sanitizeHostPaths({p: '/srv/hubs/lab/notes/a.md', h: '/home/alice/.local/share/paperboat'}, ['/srv/hubs/lab']);
  assert.equal(scrubbed.p, 'notes/a.md');
  assert.equal(scrubbed.h, '<server>');

  // other places of the server's: never relative to anything (a home, the data folder), and `~/…` is a home too
  const guarded = sanitizeHostPaths(
    {
      own: '/srv/hubs/lab/notes/a.md',
      beside: '/home/alice/Documents/other/x.md',
      tilde: "can't find Lab's folder (~/Documents/lab) · try ~/x",
      plain: 'a~/b.md',
    },
    ['/srv/hubs/lab', '/home/alice'],
    ['/srv/hubs/lab'],
  );
  assert.equal(guarded.own, 'notes/a.md');
  assert.equal(guarded.beside, '<server>');
  assert.equal(guarded.tilde, "can't find Lab's folder (<server>) · try <server>");
  assert.equal(guarded.plain, 'a~/b.md');

  let recent: RecentHubEntry[] = [];
  for (let i = 0; i < 8; i++) {
    recent = withRecentHub(recent, {kind: 'local', id: `h${i}`, name: `H${i}`, path: `/h${i}`, lastConnectedAt: `2026-12-0${i + 1}`});
  }
  assert.equal(recent.length, 6);
  assert.equal(recent[0].id, 'h7');
});

test('createScopedClient injects --hub locally, filters leases/sessions, supports AbortSignal, and talks remote', async () => {
  const local = fakeTransport({
    'package status': () => ({packages: [], loose: [], waiting: [], kinds: []}),
    'session list': [
      {id: 's1', app: 'malachite', project: '/hubs/a', port: 1, pid: 1, url: 'http://127.0.0.1:1', log: '', started: 1},
      {id: 's2', app: 'malachite', project: '/hubs/b', port: 2, pid: 2, url: 'http://127.0.0.1:2', log: '', started: 1},
    ],
    'runtime ps': [
      {
        id: 'l1',
        runtime: 'julia@1.11',
        mode: 'session',
        owner: 'julix',
        backend: 'native',
        state: 'running',
        error: '',
        project: '/hubs/a/sub',
        uptime_s: 1,
        idle_s: 0,
      },
      {
        id: 'l2',
        runtime: 'julia@1.11',
        mode: 'session',
        owner: 'julix',
        backend: 'native',
        state: 'running',
        error: '',
        project: '/hubs/other',
        uptime_s: 1,
        idle_s: 0,
      },
    ],
  });
  const statuses: string[] = [];
  const client = createScopedClient({
    local,
    scope: {kind: 'local', hub: {id: 'a', name: 'A', path: '/hubs/a'}},
    onStatus: s => statuses.push(`${s.connectivity}:${s.authRequired}`),
  });

  await client.getPackages();
  assert.equal(local.calls[0], 'package status --hub /hubs/a');
  // an install takes the hub by name, or from the hub's own packages/; from anywhere else it is as with no hub
  for (const [line, ran] of [
    ['package install kit', 'package install kit --hub /hubs/a'],
    ['package install --from /hubs/a/packages/own', 'package install --from /hubs/a/packages/own --hub /hubs/a'],
    ['package install --from /home/me/own', 'package install --from /home/me/own'],
    ['package install --from https://example.org/x.git@v1', 'package install --from https://example.org/x.git@v1'],
  ]) {
    await client.transport.call(line.split(' ')).catch(() => {}); // the fake answers none of these
    assert.equal(local.calls.at(-1), ran);
  }
  const sessions = await client.listSessions();
  assert.deepEqual(
    sessions.map(s => s.id),
    ['s1'],
  );
  const leases = await client.listInstances();
  assert.deepEqual(
    leases.map(l => l.id),
    ['l1'],
  );

  const ac = new AbortController();
  ac.abort();
  await assert.rejects(client.getPackages(ac.signal), /aborted/);

  client.setScope({
    kind: 'remote',
    hub: {id: 'r1', url: 'https://lab.example.org/h/lab1', hubId: 'lab1', name: 'Lab 1', lastConnectedAt: ''},
  });
  const remoteClient = createScopedClient({
    local,
    scope: {kind: 'remote', hub: {id: 'r1', url: 'https://lab.example.org/h/lab1', hubId: 'lab1', name: 'Lab 1', lastConnectedAt: ''}},
    remoteFetch: async url => {
      if (url.endsWith('/health')) return new Response('{}', {status: 401});
      return new Response(JSON.stringify({apps: [{name: 'malachite'}], sessions: []}), {status: 200});
    },
    onStatus: s => statuses.push(`${s.connectivity}:${s.authRequired}`),
  });
  const h = await remoteClient.checkHealth();
  assert.equal(h.connectivity, 'unavailable');
  assert.equal(h.authRequired, true);
  const apps = await remoteClient.listApps();
  assert.equal(apps[0].name, 'malachite');
  assert.equal(remoteClient.getStatus().connectivity, 'available');
});

test('readHubMeta: a hub.toml that says nothing of keep and ignore has the defaults of a hub made now, and reads a name as it was written', t => {
  const bare = mkdtempSync(join(tmpdir(), 'pb-hub-bare-'));
  t.after(() => rmSync(bare, {recursive: true, force: true}));
  mkdirSync(join(bare, HUB_META_DIR), {recursive: true});
  writeFileSync(join(bare, HUB_META_DIR, HUB_TOML_NAME), 'id = "bare"\nname = "Bare"\n');
  const meta = readHubMeta(bare)!;
  assert.equal(meta.keep, 'always');
  assert.equal(meta.ignore, '.paperboat/out/ out/ *.tmp');

  // a keep it doesn't know is the default too; an ignore that is there and empty is empty
  const odd = mkdtempSync(join(tmpdir(), 'pb-hub-odd-'));
  t.after(() => rmSync(odd, {recursive: true, force: true}));
  mkdirSync(join(odd, HUB_META_DIR), {recursive: true});
  writeFileSync(join(odd, HUB_META_DIR, HUB_TOML_NAME), 'id = "odd"\nname = "Odd"\nkeep = "1 year"\nignore = ""\n');
  assert.equal(readHubMeta(odd)!.keep, 'always');
  assert.equal(readHubMeta(odd)!.ignore, '');

  // what `paperboat hub rename` writes for a name with a hash, a quote's escape and a letter that isn't ASCII
  const dir = mkdtempSync(join(tmpdir(), 'pb-hub-name-'));
  t.after(() => rmSync(dir, {recursive: true, force: true}));
  mkdirSync(join(dir, HUB_META_DIR), {recursive: true});
  writeFileSync(
    join(dir, HUB_META_DIR, HUB_TOML_NAME),
    'id = "h1"\nname = "C\\u0023 notes \\u0023 \\\\ \\u00e9 \\t"\nauthor = "A # B" # a comment\n',
  );
  const named = readHubMeta(dir)!;
  assert.equal(named.name, 'C# notes # \\ \u00e9 \t');
  assert.equal(named.author, 'A # B');

  // an id that isn't one is no hub (it is a folder name under the data folder and a Git directory)
  const bad = mkdtempSync(join(tmpdir(), 'pb-hub-badid-'));
  t.after(() => rmSync(bad, {recursive: true, force: true}));
  mkdirSync(join(bad, HUB_META_DIR), {recursive: true});
  writeFileSync(join(bad, HUB_META_DIR, HUB_TOML_NAME), 'id = "../../x"\nname = "Bad"\n');
  assert.equal(readHubMeta(bad), null);
});

test('hubIgnoreTest leaves out what tests/data/hub-ignore.json says, as the CLI and Malachite do', () => {
  const {cases} = JSON.parse(readFileSync(new URL('../../../tests/data/hub-ignore.json', import.meta.url), 'utf8')) as {
    cases: {why: string; patterns: string; path: string; folds?: boolean; leftOut: boolean}[];
  };
  for (const c of cases)
    for (const folds of c.folds === undefined ? [true, false] : [c.folds])
      assert.equal(hubIgnoreTest(c.patterns, true, folds)(c.path), c.leftOut, `${c.why}: ${c.patterns} · ${c.path}`);
});

test("a hub's files are read in either case where its disk takes both for one name", t => {
  const hub = mkdtempSync(join(tmpdir(), 'pb-hub-case-'));
  t.after(() => rmSync(hub, {recursive: true, force: true}));
  mkdirSync(join(hub, HUB_META_DIR));
  mkdirSync(join(hub, 'drafts'));
  writeFileSync(join(hub, HUB_META_DIR, HUB_TOML_NAME), 'id = "hcase"\nname = "Furuta Lab"\nignore = "Drafts/"\n');
  writeFileSync(join(hub, 'drafts', 'tank.pst'), '');
  const shown = () => discoverHubPstFiles(hub).map(f => f.relPath);
  // the settings are there by another name too on such a disk, a Mac's; on another one a second file stands in for it
  const other = join(hub, HUB_META_DIR, 'HUB.TOML');
  if (!existsSync(other)) {
    assert.deepEqual(shown(), ['drafts/tank.pst']);
    writeFileSync(other, '');
  }
  assert.deepEqual(shown(), []);
});
