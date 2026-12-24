import {test} from 'node:test';
import assert from 'node:assert/strict';
import {
  chmodSync,
  existsSync,
  mkdirSync,
  mkdtempSync,
  readFileSync,
  readdirSync,
  rmSync,
  statSync,
  symlinkSync,
  utimesSync,
  writeFileSync,
} from 'node:fs';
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
  parseRemoteHubUrl,
  readHubMeta,
  readHubOverviewFallback,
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

test('parseRemoteHubUrl allows https off-loopback and http on loopback only', () => {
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
  assert.equal(parseRemoteHubUrl('http://lab.example.org/h/abc'), null);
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

test('readHubOverviewFallback categorizes 5 file types per #732/#591 and omits raw host paths', t => {
  const hub = makeTempHub(t);
  mkdirSync(join(hub, 'notes'), {recursive: true});
  mkdirSync(join(hub, 'runs', 'r1'), {recursive: true});
  mkdirSync(join(hub, 'nested', 'runs', 'r2'), {recursive: true});
  writeFileSync(join(hub, 'notes', 'a.md'), '# hello');
  writeFileSync(join(hub, 'flow.psf'), '{}');
  writeFileSync(join(hub, 'unit.pst'), 'pst');
  writeFileSync(join(hub, 'motor.mo'), 'model M end M;');
  writeFileSync(join(hub, 'arch.diagram.svg'), '<svg/>');
  writeFileSync(join(hub, 'plot.png'), 'png');
  writeFileSync(join(hub, 'solve.jl'), '1+1');
  writeFileSync(join(hub, 'runs', 'r1', 'summary.md'), 'runs wins over notes');
  writeFileSync(join(hub, 'nested', 'runs', 'r2', 'chart.png'), 'runs wins over media');
  writeFileSync(join(hub, 'result.pbr'), 'pbr');
  writeFileSync(join(hub, 'ignored.tmp'), 'tmp excluded');

  const overview = readHubOverviewFallback(hub);
  assert.deepEqual(overview.fileTypes, {notes: 1, models: 3, runs: 3, media: 2, others: 1});
  assert.equal(
    overview.fileTypes.notes + overview.fileTypes.models + overview.fileTypes.runs + overview.fileTypes.media + overview.fileTypes.others,
    overview.holds.files,
  );
  assert.equal(overview.holds.files, 10);
  assert.equal(overview.holds.runs, 1); // runs/r1: the runs straight under runs/ at the root; the Runs slice has 3 files, nested/runs/r2 and result.pbr too
  assert.equal(overview.recent.length, 10);
  assert.ok(overview.recent.every(r => Boolean(r.category && r.modifiedAt)));
  assert.ok(!JSON.stringify(overview).includes(hub));
});

// tests/data/hub-overview.json: one small hub and what its overview says, kept equal by the CLI's `hub show` (tests/cli_test.cpp),
// this fallback and Malachite's overview. It says how the tree is built and what is asked in its `about`.
type Row = {path: string; category: string; modifiedAt: string | {fromNowSeconds: number}; size: number};
type OverviewFixture = {
  hub: {toml: string};
  files: {
    path: string;
    size?: number;
    text?: string;
    mtime?: string;
    mtimeFromNowSeconds?: number;
    mtimeSeconds?: number;
    fallbackMtime?: string;
  }[];
  bulk: {dir: string; count: number; ext: string; size: number; mtime: string; stepSeconds: number}[];
  links: {path: string; to: string}[];
  folders: string[];
  unreadable: string[];
  limits: {ask: number | null; rows: number}[];
  expected: {
    files: number;
    bytes: number;
    holds: Record<string, number>;
    fileTypes: Record<string, number>;
    recent: Row[];
  };
};
const overviewFixture = JSON.parse(
  readFileSync(new URL('../../../tests/data/hub-overview.json', import.meta.url), 'utf8'),
) as OverviewFixture;

function buildFixtureHub(t: import('node:test').TestContext) {
  const dir = mkdtempSync(join(tmpdir(), 'pb-overview-'));
  t.after(() => {
    for (const folder of overviewFixture.unreadable) if (existsSync(join(dir, folder))) chmodSync(join(dir, folder), 0o755);
    rmSync(dir, {recursive: true, force: true});
  });
  mkdirSync(join(dir, HUB_META_DIR), {recursive: true});
  writeFileSync(join(dir, HUB_META_DIR, HUB_TOML_NAME), overviewFixture.hub.toml);
  const start = Math.floor(Date.now() / 1000); // the clock's start, whole seconds
  const put = (path: string, text: string, seconds: number) => {
    mkdirSync(join(dir, path, '..'), {recursive: true});
    writeFileSync(join(dir, path), text);
    utimesSync(join(dir, path), seconds, seconds);
  };
  for (const f of overviewFixture.files) {
    const text = f.text ?? 'x'.repeat(f.size ?? 0);
    if (f.mtimeSeconds !== undefined) {
      // a time past what a Date holds, when the file system keeps it; else the fallback, which is no date a list shows either
      put(f.path, text, Date.parse(f.fallbackMtime ?? '') / 1000);
      try {
        utimesSync(join(dir, f.path), f.mtimeSeconds, f.mtimeSeconds);
        if (statSync(join(dir, f.path)).mtimeMs !== f.mtimeSeconds * 1000) throw Error('kept as something else');
      } catch {
        utimesSync(join(dir, f.path), Date.parse(f.fallbackMtime ?? '') / 1000, Date.parse(f.fallbackMtime ?? '') / 1000);
      }
    } else {
      put(f.path, text, f.mtime !== undefined ? Date.parse(f.mtime) / 1000 : start + (f.mtimeFromNowSeconds ?? 0));
    }
  }
  for (const b of overviewFixture.bulk)
    for (let i = 0; i < b.count; i++)
      put(`${b.dir}/f${String(i).padStart(3, '0')}.${b.ext}`, 'x'.repeat(b.size), Date.parse(b.mtime) / 1000 + i * b.stepSeconds);
  for (const folder of overviewFixture.folders) mkdirSync(join(dir, folder), {recursive: true});
  for (const link of overviewFixture.links) symlinkSync(link.to, join(dir, link.path));
  for (const folder of overviewFixture.unreadable) {
    chmodSync(join(dir, folder), 0o000);
    try {
      readdirSync(join(dir, folder)); // a user that reads it anyway (root) leaves nothing to skip: take it out
      chmodSync(join(dir, folder), 0o755);
      rmSync(join(dir, folder), {recursive: true});
    } catch {}
  }
  return {dir, start};
}

// what `recent` says of a row: a modifiedAt from the clock's start is that plus its seconds
const resolved = (rows: Row[], start: number) =>
  rows.map(r => ({
    ...r,
    modifiedAt: typeof r.modifiedAt === 'string' ? r.modifiedAt : new Date((start + r.modifiedAt.fromNowSeconds) * 1000).toISOString(),
  }));

test('readHubOverviewFallback gives the overview of tests/data/hub-overview.json', t => {
  const {dir, start} = buildFixtureHub(t);
  const want = overviewFixture.expected;
  const overview = readHubOverviewFallback(dir);
  assert.equal(overview.holds.files, want.files);
  assert.equal(overview.holds.bytes, want.bytes);
  assert.deepEqual(overview.holds, want.holds); // the totals line only: no category repeated in it
  assert.deepEqual(overview.fileTypes, want.fileTypes);
  assert.deepEqual(overview.recent, resolved(want.recent, start));
  assert.ok(!JSON.stringify(overview).includes(dir));
  for (const {ask, rows} of overviewFixture.limits) {
    const some = readHubOverviewFallback(dir, ask === null ? {} : {recentLimit: ask}).recent;
    assert.equal(some.length, rows, `limit ${ask}`);
    assert.deepEqual(some.slice(0, 20), resolved(want.recent, start).slice(0, rows), `limit ${ask}`);
  }
});

test('readHubOverviewFallback has no cap on the files it counts', t => {
  const hub = makeTempHub(t);
  mkdirSync(join(hub, 'many'));
  for (let i = 0; i < 50_010; i++) writeFileSync(join(hub, 'many', `${i}.txt`), '');
  const overview = readHubOverviewFallback(hub);
  assert.equal(overview.holds.files, 50_010);
  assert.equal(overview.fileTypes.others, 50_010);
  assert.equal(overview.recent.length, 20);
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
  const shown = () => [discoverHubPstFiles(hub).map(f => f.relPath), readHubOverviewFallback(hub).recent.map(f => f.path)];
  // the settings are there by another name too on such a disk, a Mac's; on another one a second file stands in for it
  const other = join(hub, HUB_META_DIR, 'HUB.TOML');
  if (!existsSync(other)) {
    assert.deepEqual(shown(), [['drafts/tank.pst'], ['drafts/tank.pst']]);
    writeFileSync(other, '');
  }
  assert.deepEqual(shown(), [[], []]);
});
