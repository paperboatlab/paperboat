// A hub on a server and two people at other computers (paperboat#591): the host by their link and a guest by an
// invitation, each in a browser in another network namespace (server.ts). Simplicial has all of the results: it plots a
// run, exports it, takes an upload, edits it and saves a kept run. Malachite has some: it plots and exports, and writes
// nothing. No app offers import or an edit of the data in its page yet, so those two are asked as its page would ask
// them. Then what has to be refused.
import {createHash} from 'node:crypto';
import {
  copyFileSync,
  existsSync,
  mkdirSync,
  readdirSync,
  readFileSync,
  readlinkSync,
  rmSync,
  statSync,
  symlinkSync,
  writeFileSync,
} from 'node:fs';
import {once} from 'node:events';
import net, {type AddressInfo} from 'node:net';
import {basename, join} from 'node:path';
import {expect, test, type Page} from '@playwright/test';
import {env, here, needsMachineToItself, root, sh, shot} from './lib.ts';
import {shareHub, type Served} from './server.ts';

test.describe.configure({mode: 'serial'});

const work = join(root, 'work', 'server'),
  lab = join(work, 'Lab'),
  outside = join(work, 'outside');
const NAME = {host: 'Hana', guest: 'Gus'};
let served: Served;
const people = {} as Record<keyof typeof NAME, Page>;

test.beforeAll(async () => {
  needsMachineToItself(); // Simplicial's stations (lib.ts)
  rmSync(work, {recursive: true, force: true});
  mkdirSync(outside, {recursive: true});
  sh(['hub', 'new', 'Lab', '--in', lab]);
  mkdirSync(join(lab, 'runs'), {recursive: true});
  const node = (id: string, type: string, x: number) => ({id, type, params: {}, pos: [x, 0]});
  const flow = {
    paperboat: 1,
    station: {name: 'scratchpad'},
    flow: {nodes: [node('s1', 'sine', 0), node('sc1', 'scope', 240)], edges: [{from: ['s1', 'y'], to: ['sc1', 'a']}]},
    run: {duration: 1},
  };
  writeFileSync(join(lab, 'bench.psf'), `${JSON.stringify(flow, null, 2)}\n`);
  const rows = Array.from({length: 101}, (_, i) => `${i / 10},${(5 * (1 - Math.exp(-i / 20))).toFixed(4)}`);
  writeFileSync(join(work, 'seed.csv'), ['t (s),level (cm)', ...rows, ''].join('\n'));
  sh(['pbr', 'convert', join(work, 'seed.csv'), '--out', join(lab, 'runs/step.pbr')]);
  served = await shareHub(lab);
});

test.afterAll(async () => served?.stop());

/** A browser of one's own on the other computer. */
async function someone() {
  const context = await served.browser.newContext({ignoreHTTPSErrors: true, acceptDownloads: true, viewport: {width: 1280, height: 800}});
  return context.newPage();
}

async function enter(page: Page, link: string, name: string) {
  await page.goto(link);
  await page.getByRole('textbox', {name: 'Your name'}).fill(name);
  await page.getByRole('button', {name: 'Join'}).click();
  await page.waitForURL(served.url);
}

const hubPath = () => new URL(served.url).pathname;
const pbr = (app: 'simplicial' | 'malachite', route: string) => `${hubPath()}${app}/__paperboat/pbr/${route}`;
const q = encodeURIComponent;

/** A request the page makes itself, from its own origin and with its sign-in: text is a CSV, anything else JSON. */
function ask(page: Page, method: string, path: string, body?: string | object, more: Record<string, string> = {}) {
  const headers: Record<string, string> =
    method === 'GET' ? {} : {'content-type': typeof body === 'string' ? 'text/csv' : 'application/json', 'paperboat-pbr': '0', ...more};
  return page.evaluate(
    async ({path, ...init}) => {
      const answer = await fetch(path, init);
      return {status: answer.status, body: await answer.text(), etag: answer.headers.get('etag') ?? ''};
    },
    {path, method, headers, body: body === undefined || typeof body === 'string' ? body : JSON.stringify(body)},
  );
}

/** A request and what has to come of it: the status and, of an error of the service's, its code. */
async function refused(page: Page, status: number, code: string, method: string, path: string, body?: string | object) {
  const answer = await ask(page, method, path, body);
  const got = {request: `${method} ${path}`, status: answer.status, code: JSON.parse(answer.body || '{}').error?.code};
  expect(got, answer.body).toEqual({request: `${method} ${path}`, status, code});
}

/** A run's preview in Simplicial. */
async function opened(page: Page, path: string) {
  await page.goto(`${served.url}simplicial/?open=:${q(path)}`);
  const run = page.getByRole('dialog', {name: basename(path)});
  await expect(run.getByRole('button', {name: 'More'})).toBeVisible({timeout: 60_000});
  return run;
}

async function csv(page: Page, more: ReturnType<Page['getByRole']>) {
  await more.click();
  const [file] = await Promise.all([page.waitForEvent('download'), page.getByRole('menuitem', {name: 'CSV, all'}).click()]);
  return readFileSync(await file.path(), 'utf8');
}

test('the host comes by their link and a guest by an invitation, both from another computer', async () => {
  people.host = await someone();
  await enter(people.host, served.link, NAME.host);
  const invited = await ask(people.host, 'POST', `${hubPath()}auth/invitations`, {many: false, may: 'edit', days: 1});
  expect(invited.status, invited.body).toBe(200);
  people.guest = await someone();
  await enter(people.guest, JSON.parse(invited.body).link, NAME.guest);

  // this computer's loopback is not theirs
  const near = net.createServer().listen(0, '127.0.0.1');
  await once(near, 'listening');
  try {
    await expect(people.guest.goto(`http://127.0.0.1:${(near.address() as AddressInfo).port}/`)).rejects.toThrow('ERR_CONNECTION_REFUSED');
  } finally {
    near.close();
  }
});

for (const who of ['host', 'guest'] as const)
  test(`Simplicial, all of it: the ${who} plots and exports a run, uploads and edits one, saves a kept one`, async ({}, info) => {
    test.setTimeout(600_000); // a fresh machine's first station is slow to start
    const page = people[who];
    const step = await opened(page, 'runs/step.pbr');
    await expect(step).toContainText('level');
    expect(await csv(page, step.getByRole('button', {name: 'More'}))).toMatch(/^t \(s\),level \(cm\)\n0,0\n/);

    const upload = await ask(
      page,
      'POST',
      pbr('simplicial', `import?as=csv&name=${who}&app=simplicial`),
      't (s),speed (rad/s)\n0,0\n1,60\n2,90\n',
    );
    expect(upload.status, upload.body).toBe(200);
    const {path} = JSON.parse(upload.body) as {path: string};
    const read = await ask(page, 'GET', pbr('simplicial', `manifest?path=${q(path)}`));
    const ops = [{op: 'set_signal', signal: 'speed', unit: 'rpm'}];
    const edit = await ask(page, 'POST', pbr('simplicial', `edit?path=${q(path)}`), {app: 'simplicial', ops}, {'if-match': read.etag});
    expect(edit.status, edit.body).toBe(200);
    expect(JSON.parse(edit.body).mark.by).toMatch(new RegExp(`^${NAME[who]}@`));
    const mine = await opened(page, path);
    await expect(mine).toContainText('speed');
    await expect(mine).toContainText('rpm');
    await expect(mine.getByText('Edited')).toBeVisible();
    await shot(page, info, 'edited');

    await page.goto(`${served.url}simplicial/?open=:bench.psf`);
    await expect(page.locator('.pg-flow .sum').filter({hasText: '1 wire'})).toBeVisible({timeout: 120_000});
    const menu = async (item: RegExp) => {
      await page.getByRole('menubar').getByRole('menuitem', {name: 'Run', exact: true}).click();
      await page.getByRole('menu').getByRole('menuitem', {name: item}).click();
    };
    await menu(/^Run\s*Ctrl/);
    await expect(page.locator('.run-status.status-done')).toBeVisible({timeout: 300_000});
    await menu(/^Save results/);
    const save = page.getByRole('dialog', {name: 'Save results'});
    await save.getByRole('textbox', {name: 'Name'}).fill(`runs/${who}-run.pbr`);
    await save.getByRole('button', {name: 'Save'}).click();
    await expect(page.getByText(`Saved runs/${who}-run.pbr`)).toBeVisible();
    expect(existsSync(join(lab, `runs/${who}-run.pbr`))).toBe(true);
    await expect(await opened(page, `runs/${who}-run.pbr`)).toContainText('sc1.a');
    await shot(page, info, 'saved');
  });

for (const who of ['host', 'guest'] as const)
  test(`Malachite, some of it: the ${who} plots and exports a run, and writes none`, async ({}, info) => {
    const page = people[who];
    await page.goto(`${served.url}malachite/?open=${q('runs/step.pbr')}`);
    const file = page.locator('.fileview');
    await expect(file).toContainText('a results file in the hub', {timeout: 60_000});
    await expect(file).toContainText('level');
    await shot(page, info);
    expect(await csv(page, file.getByRole('button', {name: 'More'}))).toMatch(/^t \(s\),level \(cm\)\n0,0\n/);
    for (const [route, body] of [
      ['import?as=csv&name=x', 't,x\n0,1\n'],
      ['edit?path=runs%2Fstep.pbr', {app: 'malachite', ops: [{op: 'set_signal', signal: 'level', unit: 'mm'}]}],
      ['subset', {app: 'malachite', source: {path: 'runs/step.pbr'}, to: {path: 'runs/x.pbr'}}],
    ] as const) {
      const answer = await ask(page, 'POST', pbr('malachite', route), body);
      expect(answer.status, `${route}: ${answer.body}`).toBe(403);
    }
  });

const sha = (file: string) => createHash('sha256').update(readFileSync(file)).digest('hex');
const listed = (dir: string) => readdirSync(dir).sort();

test('a guest writes nothing where the hub keeps guests out: its packages, and a hub inside it', async () => {
  mkdirSync(join(lab, 'packages/kit'), {recursive: true});
  mkdirSync(join(lab, 'inner/.paperboat'), {recursive: true});
  writeFileSync(join(lab, 'inner/.paperboat/hub.toml'), 'id = "h_inner0000000000000"\nname = "Inner"\nschema = 3\n');
  for (const folder of ['packages/kit', 'inner']) {
    copyFileSync(join(lab, 'runs/step.pbr'), join(lab, folder, 'a.pbr'));
    const before = {files: listed(join(lab, folder)), run: sha(join(lab, folder, 'a.pbr'))};
    const at = q(`${folder}/a.pbr`);
    for (const [method, route, body] of [
      ['PATCH', `file?path=${at}`, {app: 'simplicial', title: 'mine'}],
      ['POST', `edit?path=${at}`, {app: 'simplicial', ops: [{op: 'set_signal', signal: 'level', unit: 'mm'}]}],
      ['POST', `undo?path=${at}`, {}],
      ['POST', `import?as=csv&app=simplicial&target=${q(`${folder}/b.pbr`)}`, 't,x\n0,1\n'],
      ['POST', 'export?path=runs%2Fstep.pbr&as=csv', {target: {path: `${folder}/c.csv`}}],
      ['POST', 'subset', {app: 'simplicial', source: {path: 'runs/step.pbr'}, to: {path: `${folder}/d.pbr`}}],
      ['POST', 'write', {kind: 'results', path: `${folder}/e.pbr`, manifest: {origin: {app: 'simplicial'}}}],
    ] as const)
      await refused(people.guest, 403, 'refused', method, pbr('simplicial', route), body);
    expect({files: listed(join(lab, folder)), run: sha(join(lab, folder, 'a.pbr'))}).toEqual(before);
  }
});

test('no path and no link leads a guest out of the hub', async () => {
  copyFileSync(join(lab, 'runs/step.pbr'), join(outside, 'secret.pbr'));
  symlinkSync('../../outside/secret.pbr', join(lab, 'runs/link.pbr'));
  symlinkSync('../outside', join(lab, 'door'));
  const secret = sha(join(outside, 'secret.pbr')),
    runs = listed(join(lab, 'runs'));
  const at = (route: string) => pbr('simplicial', route);
  const no = (method: string, route: string, body?: string | object) => refused(people.guest, 400, 'path', method, at(route), body);
  // A folder's events are read over a socket, whose close code says how it was refused (4000 and the status). A release
  // from before that takes no socket (1006): it is asked by a plain request.
  const noEvents = async (route: string) => {
    const code = await people.guest.evaluate(
      path =>
        new Promise<number>(done => {
          const socket = new WebSocket(path);
          socket.onmessage = () => {
            done(1000);
            socket.close();
          };
          socket.onclose = e => done(e.code);
        }),
      at(route),
    );
    if (code === 1006) return no('GET', route);
    expect(code, route).toBe(4400);
  };
  const ops = [{op: 'set_signal', signal: 'level', unit: 'mm'}];
  for (const out of [
    '../outside/secret.pbr',
    'runs/../../outside/secret.pbr',
    join(outside, 'secret.pbr'),
    'runs\\..\\..\\outside\\secret.pbr',
    'runs/link.pbr', // a link to a file
    'door/secret.pbr', // and one to a folder
  ]) {
    const p = q(out);
    for (const route of [
      'head?path=',
      'manifest?path=',
      'parts?path=',
      'results/signals?path=',
      'export?as=csv&path=',
      'compare?a=runs%2Fstep.pbr&b=',
    ])
      await no('GET', route + p);
    await no('PATCH', `file?path=${p}`, {app: 'simplicial', title: 'mine'});
    await no('POST', `edit?path=${p}`, {app: 'simplicial', ops});
    await no('POST', `undo?path=${p}`, {});
    await no('POST', 'subset', {app: 'simplicial', source: {path: out}, to: {path: 'runs/taken.pbr'}});
    await no('POST', `import?as=csv&app=simplicial&target=runs%2Ftaken.pbr&from=${p}`);
  }
  for (const out of ['../outside/made.pbr', join(outside, 'made.pbr'), 'runs/link.pbr', 'door/made.pbr']) {
    await no('POST', `import?as=csv&app=simplicial&target=${q(out)}`, 't,x\n0,1\n');
    await no('POST', 'export?path=runs%2Fstep.pbr&as=csv', {target: {path: out}});
    await no('POST', 'subset', {app: 'simplicial', source: {path: 'runs/step.pbr'}, to: {path: out, over: true}});
    await no('POST', 'write', {kind: 'results', path: out, manifest: {origin: {app: 'simplicial'}}});
  }
  for (const dir of ['..', '../outside', 'door']) {
    await no('GET', `find?dir=${q(dir)}`);
    await noEvents(`events?dir=${q(dir)}`);
    await no('POST', `import?as=csv&app=simplicial&name=x&dir=${q(dir)}`, 't,x\n0,1\n');
  }
  // the listing leaves the links out, and the page names no folder and no other app's kept runs
  const found = await ask(people.guest, 'GET', at(`find?deep=true&root=${q('spool:julix')}`));
  expect(found.status, found.body).toBe(200);
  expect((JSON.parse(found.body) as {files: {path: string}[]}).files.map(f => f.path).filter(p => /link|door/.test(p))).toEqual([]);
  for (const [method, route, body] of [
    ['GET', 'roots', undefined],
    ['POST', 'roots', {dir: '/', write: true}],
    ['DELETE', 'roots/r1', {}],
    ['POST', 'subset', {app: 'simplicial', source: {spool: 'julix', run: 'x'}, to: {path: 'runs/taken.pbr'}}],
  ] as const)
    await refused(people.guest, 403, 'refused', method, at(route), body);

  expect(listed(outside)).toEqual(['secret.pbr']);
  expect(sha(join(outside, 'secret.pbr'))).toBe(secret);
  expect(listed(join(lab, 'runs'))).toEqual(runs);
});

/** Every route the service's contract names. */
function routes() {
  const api = readFileSync(join(here, '../docs/pbr/api.md'), 'utf8');
  const named = [...api.matchAll(/`(GET|POST|PUT|PATCH|DELETE) ([a-z][a-z/{}]*)/g)].map(m => `${m[1]} ${m[2].replace('{id}', 'w1')}`);
  return [...new Set(named)];
}

/** A page of the hub's origin that no server sent. The pages it sends somebody it turns away let no script ask, and an
 *  app's open page leaves when its person is taken out. */
async function quiet(page: Page) {
  await page.route(`${served.origin}/quiet`, r => r.fulfill({contentType: 'text/html', body: '<title>quiet</title>'}));
  await page.goto(`${served.origin}/quiet`);
  return page;
}

/** Where a page of the hub asks for results: under each app, and under the hub itself. */
const mounts = () => [`${hubPath()}simplicial/`, `${hubPath()}malachite/`, hubPath()];

/** What the page is answered for every route at each mount: those whose status is none of `wanted`. */
async function unlike(page: Page, wanted: number[], at: string[]) {
  const asked = at.flatMap(mount =>
    routes().map(route => [route.split(' ')[0], `${mount}__paperboat/pbr/${route.split(' ')[1]}?path=runs/step.pbr`]),
  );
  const got = await page.evaluate(
    asked =>
      Promise.all(
        asked.map(async ([method, path]) => {
          const read = method === 'GET';
          const answer = await fetch(path, {
            method,
            headers: read ? {} : {'content-type': 'application/json', 'paperboat-pbr': '0'},
            body: read ? undefined : '{}',
          });
          await answer.body?.cancel();
          return {request: `${method} ${path}`, status: answer.status};
        }),
      ),
    asked,
  );
  expect(got.length).toBe(asked.length);
  return got.filter(a => !wanted.includes(a.status));
}

test('no results route answers without a sign-in, or to a guest the host took out', async () => {
  for (const known of ['GET hello', 'POST roots', 'GET results/thin', 'PUT write/w1/part', 'PATCH file', 'POST import', 'GET events'])
    expect(routes()).toContain(known);
  const stranger = await quiet(await someone());
  // under the hub they are asked to sign in (401, and 403 from a Paperboat released before that: these journeys walk
  // the released one too); outside it there is nothing to sign in to
  const signIn = [401, 403];
  expect(await unlike(stranger, signIn, mounts()), 'with no sign-in').toEqual([]);
  expect(await unlike(stranger, [403], ['/']), 'with no sign-in, outside the hub').toEqual([]);
  const [real] = await people.guest.context().cookies();
  await stranger.context().addCookies([{...real, value: '0'.repeat(real.value.length)}]);
  expect(await unlike(stranger, signIn, mounts()), 'with a cookie nobody was given').toEqual([]);
  expect(await unlike(stranger, [403], ['/']), 'with a cookie nobody was given, outside the hub').toEqual([]);
  await stranger.context().close();

  const taken = await quiet(await people.guest.context().newPage());
  await people.guest.close();
  const list = await ask(people.host, 'GET', `${hubPath()}auth/people`);
  const guest = (JSON.parse(list.body) as {people: {id: string; role: string}[]}).people.find(p => p.role === 'guest');
  expect((await ask(people.host, 'DELETE', `${hubPath()}auth/people/${guest?.id}`, {})).status).toBe(204);
  const runs = listed(join(lab, 'runs'));
  expect(await unlike(taken, [401], mounts()), 'after the host took the guest out').toEqual([]);
  expect(listed(join(lab, 'runs'))).toEqual(runs);
});

/** The inodes of the sockets a process holds. */
function sockets(pid: string | number) {
  return readdirSync(`/proc/${pid}/fd`).flatMap(fd => {
    try {
      return readlinkSync(`/proc/${pid}/fd/${fd}`).match(/^socket:\[(\d+)\]$/)?.[1] ?? [];
    } catch {
      return []; // closed meanwhile
    }
  });
}

/** Its sockets of a network: IPv4 and IPv6, TCP, UDP and raw. */
function network(pid: string | number) {
  const mine = new Set(sockets(pid));
  return ['tcp', 'tcp6', 'udp', 'udp6', 'raw', 'raw6'].flatMap(table =>
    readFileSync(`/proc/${pid}/net/${table}`, 'utf8')
      .split('\n')
      .slice(1)
      .filter(line => mine.has(line.trim().split(/\s+/)[9])),
  );
}

test('the results service listens on no network port, and its socket is its user’s alone', async () => {
  const socket = join(env.PAPERBOAT_RUNTIME_DIR, 'pbr.sock');
  expect(statSync(socket).mode & 0o777, 'another user of the server reaches no root').toBe(0o600);
  // Num RefCount Protocol Flags Type St Inode Path; the listening one has __SO_ACCEPTCON
  const inode = readFileSync('/proc/net/unix', 'utf8')
    .split('\n')
    .map(line => line.trim().split(/\s+/))
    .find(column => column[7] === socket && column[3] === '00010000')?.[6];
  const holders = readdirSync('/proc').filter(pid => {
    if (!/^\d+$/.test(pid)) return false;
    try {
      return sockets(pid).includes(inode ?? '');
    } catch {
      return false; // another user's, or gone
    }
  });
  expect(holders, `who listens on ${socket}`).toHaveLength(1);
  expect(network(holders[0])).toEqual([]);

  const near = net.createServer().listen(0, '127.0.0.1'); // and it would see one
  await once(near, 'listening');
  expect(network(process.pid)).not.toEqual([]);
  near.close();
});
