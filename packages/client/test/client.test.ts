import '../../../scripts/own-folders.mts';
import assert from 'node:assert/strict';
import {test} from 'node:test';
import {createClient, MAX_JOBS, WATCH_RETRY_MS} from '../src/client.ts';
import {fakeTransport} from '../src/fake.ts';
import {CliError} from '../src/transport.ts';

const help = [{id: 'app.install', name: 'app install', args: '<app>', desc: '', group: 'Apps', app: '', alias: [], tui: false}];
const apps = [{name: 'malachite', label: 'Malachite', description: '', installed: null, sessions: 0, runtimes: [], repo: ''}];

test('refresh fills the lists; a failing one keeps its error', async () => {
  const t = fakeTransport({
    help,
    'app list': apps,
    'session list': () => {
      throw new CliError('boom', 1);
    },
  });
  const c = createClient(t);
  await c.refresh();
  const s = c.getState();
  assert.equal(s.commands[0].id, 'app.install');
  assert.equal(s.apps[0].name, 'malachite');
  assert.equal(s.errors.sessions, 'boom');
  assert.equal(s.runtimes, null); // not asked: it would start paperboatd
  assert.ok(!t.calls.includes('runtime list'));
});

test('refresh: the apps are asked of GitHub again only with `check`, as the Launcher does on open and on Check for update (pb#599)', async () => {
  let newest = '0.5.1';
  const t = fakeTransport({
    help,
    'app list': (argv: string[]) => apps.map(a => ({...a, available: argv.includes('--refresh') ? newest : '0.5.0'})),
    'session list': [],
  });
  const c = createClient(t);
  await c.refresh();
  assert.deepEqual(
    t.calls.filter(x => x.startsWith('app list')),
    ['app list'],
  ); // a poll takes the list the CLI kept
  assert.equal(c.getState().apps[0].available, '0.5.0');
  await c.refresh({check: true});
  assert.deepEqual(
    t.calls.filter(x => x.startsWith('app list')),
    ['app list', 'app list --refresh'],
  );
  assert.equal(c.getState().apps[0].available, '0.5.1');
  newest = '0.5.2'; // published since: a poll still reads the kept list, the next check sees it
  await c.refresh({instances: true});
  assert.equal(c.getState().apps[0].available, '0.5.0');
  await c.refresh({check: true});
  assert.equal(c.getState().apps[0].available, '0.5.2');
});

test("this computer's client shows what is kept and doesn't wait for the network, whose answer comes in later (paperboat#994)", async () => {
  let answer = () => {};
  const listed = (available: string) => apps.map(a => ({...a, available}));
  const t = fakeTransport({
    help,
    // a network that hangs, until the test lets it answer
    'app list': (argv: string[]) => (argv.includes('--kept') ? listed('0.5.0') : new Promise(r => (answer = () => r(listed('0.6.0'))))),
    'session list': [],
  });
  const c = createClient(t, {computer: true});
  await c.refresh();
  assert.equal(c.getState().apps[0].available, '0.5.0');
  assert.deepEqual(
    t.calls.filter(x => x.startsWith('app list')),
    ['app list --kept', 'app list'],
  );
  answer();
  await new Promise(r => setImmediate(r));
  assert.equal(c.getState().apps[0].available, '0.6.0'); // no reload
  await c.refresh({kept: true}); // the Launcher's first, which a check follows: the network isn't asked
  assert.deepEqual(t.calls.filter(x => x.startsWith('app list')).slice(2), ['app list --kept']);
  assert.equal(createClient(t, {computer: true, from: {apps: c.getState().apps}}).getState().apps[0].available, '0.5.0');
});

test('a CLI that does not know `app list --kept` is asked as before', async () => {
  const t = fakeTransport({
    help,
    'app list': (argv: string[]) => {
      if (argv.includes('--kept')) throw new Error("app list doesn't take --kept");
      return apps;
    },
    'session list': [],
  });
  const c = createClient(t, {computer: true});
  await c.refresh({kept: true});
  assert.equal(c.getState().apps.length, apps.length);
  assert.equal(c.getState().errors.apps, undefined);
});

test('run: the CLI words, progress lines, the result, then a refresh', async () => {
  let installed = false;
  const t = fakeTransport({
    help,
    'app list': () => apps.map(a => ({...a, installed: installed ? {version: '0.1.0', from: ''} : null})),
    'session list': [],
    'app install': (_argv: string[], onLine?: (l: string) => void) => {
      onLine?.('pulling julia@1.11…');
      installed = true;
      return {name: 'malachite'};
    },
  });
  const c = createClient(t);
  await c.refresh();
  let seen = 0;
  c.subscribe(() => seen++);
  const job = await c.run('app install malachite');
  assert.equal(job.state, 'done');
  assert.equal(job.command, 'app.install');
  assert.deepEqual(job.output, ['pulling julia@1.11…']);
  assert.deepEqual(job.result, {name: 'malachite'});
  assert.ok(t.calls.includes('app install malachite'));
  assert.deepEqual(c.getState().apps[0].installed, {version: '0.1.0', from: ''});
  assert.ok(seen > 2);
});

test('a failed run resolves with the reason and the app to install', async () => {
  const t = fakeTransport({
    help,
    'app list': apps,
    'session list': [],
    run: () => {
      throw new CliError("no command 'run'", 2, {app: 'simplicial'});
    },
  });
  const c = createClient(t);
  const job = await c.run('run pendulum');
  assert.equal(job.state, 'failed');
  assert.equal(job.app, 'simplicial');
  assert.equal(job.command, '');
});

test('watch: events are kept and instances refresh', async () => {
  const t = fakeTransport({'runtime ps': [{id: 'l1', runtime: 'julia@1.11', mode: 'session', state: 'running'}]});
  const c = createClient(t);
  const stop = c.watch();
  t.emit({event: 'lease.acquired', lease: 'l1'});
  await new Promise(r => setTimeout(r, 0));
  assert.equal(c.getState().events.length, 1);
  assert.equal(c.getState().instances[0].id, 'l1');
  stop();
});

test('run as text: the CLI words without --json', async () => {
  const t = fakeTransport({
    help,
    'app list': apps,
    'session list': [],
    about: (_a: string[], _l: unknown, json?: boolean) => (json ? {} : 'paperboat 0.2.0\n'),
  });
  const c = createClient(t);
  assert.equal((await c.run('about', {text: true})).result, 'paperboat 0.2.0\n');
});

test('query: the JSON of a poll, with no job and no refresh after (pb#171)', async () => {
  const t = fakeTransport({help, 'app list': apps, 'session list': [], 'runtime stats': {stats: {cpu_percent: 1}}});
  const c = createClient(t);
  assert.deepEqual(await c.query('runtime stats l1'), {stats: {cpu_percent: 1}});
  assert.deepEqual(t.calls, ['runtime stats l1']);
  assert.equal(c.getState().jobs.length, 0);
  await assert.rejects(c.query('frobnicate'), CliError);
});

test('jobs are capped: the oldest finished go, a running one stays', async () => {
  let release = () => {};
  const t = fakeTransport({help, 'app list': apps, 'session list': [], about: {}, slow: () => new Promise(r => (release = () => r({})))});
  const c = createClient(t);
  const slow = c.run('slow');
  for (let i = 0; i < MAX_JOBS + 10; i++) await c.run('about');
  const jobs = c.getState().jobs;
  assert.equal(jobs.length, MAX_JOBS);
  assert.equal(jobs[0].line, 'slow'); // still running: kept
  release();
  assert.equal((await slow).state, 'done');
});

test('watch: a stream that ends is followed again, later each time it ends with no event between', async t => {
  t.mock.timers.enable({apis: ['setTimeout']});
  const f = fakeTransport({'runtime ps': []});
  const c = createClient(f);
  const stop = c.watch();
  const settle = () => new Promise(r => setImmediate(r));
  const followedAfter = async (ms: number) => {
    // ends the stream; is it followed again ms later, not before?
    const before = f.streams();
    f.endStreams();
    await settle();
    t.mock.timers.tick(ms - 1);
    const early = f.streams() > before - 1;
    t.mock.timers.tick(1);
    return !early && f.streams() === before;
  };
  assert.ok(await followedAfter(WATCH_RETRY_MS));
  assert.ok(await followedAfter(2 * WATCH_RETRY_MS)); // nothing came: twice as long
  assert.ok(await followedAfter(4 * WATCH_RETRY_MS));
  f.emit({event: 'lease.acquired', lease: 'l1'}); // it works again
  assert.equal(c.getState().events.length, 1);
  assert.ok(await followedAfter(WATCH_RETRY_MS));
  stop();
});

test('run: onDone is called as the job ends, before the lists are read again, however long `app list` takes (pb#648)', async () => {
  let release = () => {};
  let slow = false;
  const t = fakeTransport({
    help,
    'app list': () => (slow ? new Promise(r => (release = () => r(apps))) : apps),
    'session list': [],
    'app open': {url: 'http://127.0.0.1:30473/'},
  });
  const c = createClient(t);
  await c.refresh();
  slow = true;
  const seen: string[] = [];
  const run = c.run('app open julix --start --no-open', {onDone: j => seen.push(`${j.state} ${(j.result as {url: string}).url}`)});
  let ended = false;
  void run.then(() => (ended = true));
  await new Promise(r => setTimeout(r, 20));
  assert.deepEqual(seen, ['done http://127.0.0.1:30473/']); // the window can open now
  assert.equal(ended, false); // the lists are still being read
  release();
  assert.equal((await run).state, 'done');
  assert.equal(seen.length, 1);
});
