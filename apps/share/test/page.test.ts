// The hub's page in a browser: who gets it, its files by their names, and each route it asks, as nobody, a guest who may
// edit, one who may run code, and the host. The hubs are made up.
import {test, type TestContext} from 'node:test';
import assert from 'node:assert/strict';
import {mkdirSync, mkdtempSync, rmSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {dirname, join} from 'node:path';
import type {LauncherProvider} from '../src/launcher.ts';
import {shared, type Ask} from './shared-hub.ts';

/** A built page, and beside it a file that is none of its own. */
function built(t: TestContext) {
  const dir = mkdtempSync(join(tmpdir(), 'page-'));
  t.after(() => rmSync(dir, {recursive: true, force: true}));
  const page = join(dir, 'page');
  for (const [name, text] of [
    ['page/index.html', '<!doctype html><script type="module" src="main.js"></script>'],
    ['page/main.js', 'export {}'],
    ['page/main.css', 'body{}'],
    ['page/fonts/a.woff2', 'font'],
    ['page/marks/paperboat/mark.svg', '<svg/>'],
    ['page/marks/paperboat/icon.icns', 'icns'],
    ['main.mjs', 'the program beside the page'],
  ]) {
    mkdirSync(dirname(join(dir, name)), {recursive: true});
    writeFileSync(join(dir, name), text);
  }
  return page;
}

const root = '/srv/hubs/furuta';
/** A CLI that answers every command the page's routes run, with a path of the server in it here and there. */
const launcher: LauncherProvider = {
  root,
  listStations: async () => ({stations: []}),
  runCli: async argv => {
    const two = argv.slice(0, 2).join(' ');
    if (two === 'hub show') return {id: 'b', name: 'Rig', path: root, holds: {files: 1}, fileTypes: {notes: 1}, recent: []};
    if (two === 'runtime list') return {runtimes: [], errors: [], backends: []};
    if (two === 'package status') return {packages: [], loose: [], waiting: [], kinds: []};
    if (argv[0] === 'about') return {paperboat: '0.19.0', home: '/home/secret'};
    return [];
  },
};

const files = [
  ['', 'text/html; charset=utf-8'],
  ['main.js', 'text/javascript; charset=utf-8'],
  ['main.css', 'text/css; charset=utf-8'],
  ['fonts/a.woff2', 'font/woff2'],
  ['marks/paperboat/mark.svg', 'image/svg+xml'],
] as const;
const reads = ['health', 'overview', 'apps', 'stations', 'packages', 'list', 'runtimes', 'console/commands'];
/** The whole of what a Console runs on a shared hub, for a guest and the host alike. */
const TEN = [
  'help',
  'about',
  'app list',
  'station list',
  'example list',
  'runtime list',
  'runtime ps',
  'package status',
  'package check',
  'hub show',
];

/** The hub with links alone (`b`, as a server shares one), and the three who belong to it. */
async function three(t: TestContext) {
  const hub = await shared(t, {page: built(t), b: {launcher}});
  const host = await hub.hostOf(hub.b);
  const edit = await hub.comeIn((await hub.invite(host, {may: 'edit'}, 'b')).code, 'Ada');
  const run = await hub.comeIn((await hub.invite(host, {may: 'run'}, 'b')).code, 'Jonas');
  return {...hub, host, edit, run, all: [edit, run, host]};
}

test('the page and its files are for who is signed in, each by its own name', async t => {
  const {ask, all} = await three(t);
  for (const cookie of all)
    for (const [name, type] of files) {
      const got = await ask('/h/b/' + name, {cookie});
      assert.deepEqual([got.status, got.headers['content-type']], [200, type], name);
      assert.match(String(got.headers['content-security-policy']), /script-src 'self'; object-src 'none'; base-uri 'none'/);
      assert.match(String(got.headers['content-security-policy']), /frame-ancestors 'none'/);
      assert.equal(got.headers['x-content-type-options'], 'nosniff');
      // every file but index.html is named by what it holds: kept for good, by this browser alone
      assert.equal(got.headers['cache-control'], name ? 'private, max-age=31536000, immutable' : 'no-store', name);
    }
  // an app is where it was, so that an old link to it still opens it
  assert.equal((await ask('/h/b/malachite/', {cookie: all[0]})).status, 200);
  // the hub's address without its slash leads to the page
  const bare = await ask('/h/b', {cookie: all[0]});
  assert.deepEqual([bare.status, bare.headers.location], [303, '/h/b/']);
  // what lies beside the page, and a kind of file a page has no use for, is no file of it
  for (const path of ['main.mjs', 'marks/paperboat/icon.icns', '../main.mjs', '%2e%2e/main.mjs', '..%2fmain.mjs', 'fonts']) {
    const got = await ask('/h/b/' + path, {cookie: all[2]});
    assert.ok(got.status >= 400 && !got.text.includes('program'), `${path}: ${got.status}`);
  }
});

test('text goes compressed to a browser that takes it, the better way first', async t => {
  const {origin, all} = await three(t);
  const get = (name: string, accepted: string) => fetch(origin + '/h/b/' + name, {headers: {cookie: all[0], 'accept-encoding': accepted}});
  for (const [accepted, way] of [
    ['gzip, deflate, br', 'br'],
    ['gzip', 'gzip'],
    ['br;q=0, gzip;q=0.5', 'gzip'],
    ['identity', null],
  ] as const) {
    const got = await get('main.js', accepted);
    assert.deepEqual(
      [got.headers.get('content-encoding'), got.headers.get('vary'), await got.text()],
      [way, 'Accept-Encoding', 'export {}'],
      accepted,
    );
  }
  // a font is compressed as it is
  assert.equal((await get('fonts/a.woff2', 'br')).headers.get('content-encoding'), null);
});

test('nobody gets neither the page nor a file of it, and no word of the hub', async t => {
  const {ask} = await three(t);
  const paths = [...files.map(f => '/h/b/' + f[0]), ...reads.map(r => '/h/b/api/launcher/' + r), '/h/b', '/h/b/auth/people'];
  // a browser reads how to come in, the same at every path and at an address where there is no hub
  const shown = (await ask('/h/b/', {headers: {accept: 'text/html'}})).text;
  assert.match(shown, /To come in, open your invitation link\./);
  // no heading, where a hub's name would stand, nor anything to run or fill in
  assert.ok(!/<h1|<form|<script|&lt;Bench|Furuta/.test(shown));
  for (const path of [...paths, '/h/none/', '/h/none/api/launcher/overview']) {
    const got = await ask(path, {headers: {accept: 'text/html'}});
    assert.deepEqual([got.status, got.text], [403, shown], path);
    // and anything else is told nothing
    const bare = await ask(path);
    assert.deepEqual([bare.status, bare.text], [401, '{}'], path);
  }
  assert.equal((await ask('/h/b/api/launcher/console/exec', {json: {argv: ['about']}})).status, 401);
  // a hub shared with a developer code asks for it, on the kit's page and not the hub's
  const signIn = await ask('/h/a/', {headers: {accept: 'text/html'}});
  assert.equal(signIn.status, 401);
  assert.match(signIn.text, /<form/);
  assert.ok(!signIn.text.includes('main.js'));
  assert.equal((await ask('/h/a/main.js')).status, 401);
});

test('each route the page reads answers a guest and the host, without a path of the server', async t => {
  const {ask, all} = await three(t);
  for (const cookie of all)
    for (const route of reads) {
      const got = await ask('/h/b/api/launcher/' + route, {cookie});
      assert.equal(got.status, 200, route);
      assert.ok(!got.text.includes(root) && !got.text.includes('/home/secret'), route);
    }
  assert.deepEqual((await ask('/h/b/api/launcher/health', {cookie: all[0]})).body.hub, {id: 'b', name: 'Rig <Bench>', server: true});
});

test('a hub shared from a folder says so to its page', async t => {
  const {ask, signIn} = await shared(t, {page: built(t), a: () => ({launcher})});
  const cookie = await signIn('Ada');
  assert.equal((await ask('/h/a/', {cookie})).status, 200);
  assert.equal((await ask('/h/a/api/launcher/health', {cookie})).body.hub.server, false);
});

test('the Console runs ten commands that only read and refuses an eleventh, a guest and the host alike', async t => {
  const {ask, all, origin} = await three(t);
  for (const cookie of all) {
    const catalogue = await ask('/h/b/api/launcher/console/commands', {cookie});
    assert.deepEqual(
      (catalogue.body as {name: string}[]).map(c => c.name),
      TEN,
    );
    const run = (argv: string[], how: Ask = {}) => ask('/h/b/api/launcher/console/exec', {cookie, json: {argv}, ...how});
    for (const name of TEN) assert.equal((await run(name.split(' '))).status, 200, name);
    for (const argv of [['app', 'install', 'malachite'], ['hub', 'trust'], ['settings', 'set', 'theme', 'dark'], ['share']])
      assert.equal((await run(argv)).status, 403, argv.join(' '));
    // a change is taken only as JSON, from the page's own address
    assert.equal((await run(['about'], {headers: {'content-type': 'text/plain'}})).status, 400);
    assert.equal((await run(['about'], {headers: {origin: 'https://other.invalid'}})).status, 403);
    assert.equal((await run(['about'], {headers: {origin}})).status, 200);
    assert.equal((await ask('/h/b/api/launcher/console/exec', {cookie})).status, 405);
  }
});

test('People are read by everybody and changed by the host alone', async t => {
  const {ask, host, edit, run} = await three(t);
  const seen = async (cookie: string) => (await ask('/h/b/auth/people', {cookie})).body;
  assert.ok(Array.isArray((await seen(host)).invitations));
  const [ada, jonas] = (await seen(host)).people.slice(1);
  for (const cookie of [edit, run]) {
    assert.equal((await seen(cookie)).invitations, undefined);
    assert.equal((await ask('/h/b/auth/invitations', {cookie, json: {many: false, may: 'run', days: 7}})).status, 403);
    for (const person of [ada, jonas]) {
      const at = '/h/b/auth/people/' + person.id;
      assert.equal((await ask(at, {cookie, method: 'PATCH', json: {may: 'run'}})).status, 403);
      assert.equal((await ask(at, {cookie, method: 'DELETE', json: {}})).status, 403);
    }
  }
  assert.equal((await ask('/h/b/auth/people/' + ada.id, {cookie: host, method: 'PATCH', json: {may: 'run'}})).status, 200);
  // and nobody at all reads or writes them
  assert.equal((await ask('/h/b/auth/people')).status, 401);
  assert.equal((await ask('/h/b/auth/invitations', {json: {many: false, may: 'run', days: 7}})).status, 401);
  assert.equal((await ask('/h/b/auth/leave', {json: {}})).status, 401);
  // Leave and Sign out are a person's own
  assert.equal((await ask('/h/b/auth/leave', {cookie: edit, json: {}})).status, 204);
  assert.equal((await ask('/h/b/', {cookie: edit})).status, 401);
  assert.equal((await ask('/h/b/auth/sign-out', {cookie: run, method: 'POST'})).status, 303);
});

test('the page says that somebody is in the hub, and is told who else is', async t => {
  const {ask, host, edit, run} = await three(t);
  type Told = {name: string; state: string; document?: string}[];
  const report = (cookie: string, app: string, path = '') =>
    ask('/h/b/auth/workspace', {
      cookie,
      body: String(new URLSearchParams({app, path, window: crypto.randomUUID()})),
      headers: {'content-type': 'application/x-www-form-urlencoded'},
    });
  const told = async (cookie: string, app: string) =>
    ((await report(cookie, app)).body.people as Told).map(p => [p.name, p.state, p.document ?? '']).sort();
  // nobody is told nothing and is nowhere
  assert.equal((await report('', 'launcher')).status, 401);
  assert.equal((await report(edit, 'malachite', 'flows.md')).status, 200);
  // on the hub's page whoever is connected is here, with the file they have open
  assert.deepEqual(await told(run, 'launcher'), [['Ada', 'here', 'flows.md']]);
  // in an app that file is elsewhere, and who is on the hub's page has no file
  assert.deepEqual(await told(host, 'malachite'), [
    ['Ada', 'away', 'flows.md'],
    ['Jonas', 'away', ''],
  ]);
  assert.deepEqual(await told(edit, 'launcher'), [
    ['Jonas', 'here', ''],
    ['Mika', 'here', ''],
  ]);
  // and the People tab hears that they are in
  const people = (await ask('/h/b/auth/people', {cookie: host})).body.people as {name: string; here: {app: string}[]}[];
  assert.deepEqual(
    people.find(p => p.name === 'Jonas')!.here.map(p => p.app),
    ['launcher'],
  );
});
