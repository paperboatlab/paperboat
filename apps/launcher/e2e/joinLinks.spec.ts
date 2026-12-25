// A link of an invitation, followed by the Launcher: handed over as the system hands a link, asked about, joined only
// on Join. A real gateway over https, with a certificate of the test's own that the Launcher is told to take.
import {execFile, execFileSync} from 'node:child_process';
import {once} from 'node:events';
import {mkdirSync, readFileSync, readdirSync, writeFileSync} from 'node:fs';
import http from 'node:http';
import https from 'node:https';
import {createRequire} from 'node:module';
import type {AddressInfo} from 'node:net';
import {join} from 'node:path';
import {promisify} from 'node:util';
import {_electron as electron, expect, test, type ElectronApplication, type Page} from '@playwright/test';
import {gateway, type Hub} from '../../share/src/gateway.ts';
import {PeopleStore} from '../../share/src/people.ts';
import {closeLauncher, removeHome, tempHome} from './home.ts';

const here = new URL('.', import.meta.url).pathname;
const bin = process.env.PAPERBOAT_BIN || join(here, '../../../build/paperboat');
const electronBin = createRequire(import.meta.url)('electron') as unknown as string;
const home = tempHome('pb-join-links-');
const env = {
  ...process.env,
  HOME: join(home, 'h'),
  PAPERBOAT_BIN: bin,
  PAPERBOAT_HOME: home,
  PAPERBOAT_RUNTIME_DIR: join(home, 'run'),
  PAPERBOAT_DATA_DIR: join(home, 'data'),
  PAPERBOAT_BACKENDS: 'native',
  XDG_DATA_HOME: join(home, 'xdg'),
};
const switches = [join(here, '..'), '--ignore-certificate-errors', ...(process.env.CI ? ['--no-sandbox', '--disable-gpu'] : [])];

test.describe.configure({mode: 'serial'});
let app: ElectronApplication;
let page: Page;
let origin = '';
let front: https.Server;
const backends: http.Server[] = [];
const stores: Record<string, PeopleStore> = {};
/** What the Launcher printed, and every code and ticket made: none of these may show up there. */
let printed = '';
const secrets: string[] = [];
const cookies: Record<string, string> = {};

/** A request a page of the gateway makes. */
function ask(path: string, body?: object, cookie = '', method = body ? 'POST' : 'GET') {
  return new Promise<{status: number; cookie: string; body: any}>((resolve, reject) => {
    const text = body ? JSON.stringify(body) : '';
    const req = https.request(origin + path, {
      method,
      rejectUnauthorized: false,
      headers: {
        ...(method === 'GET' ? {} : {origin, 'content-type': 'application/json', 'content-length': Buffer.byteLength(text)}),
        ...(cookie ? {cookie} : {}),
      },
    });
    req.on('error', reject).on('response', res => {
      let got = '';
      res.on('data', d => (got += d));
      res.on('end', () =>
        resolve({
          status: res.statusCode!,
          cookie: res.headers['set-cookie']?.[0]?.split(';')[0] ?? '',
          body: got ? JSON.parse(got) : undefined,
        }),
      );
    });
    req.end(text || undefined);
  });
}

/** An invitation of the host's, and the link that the page's "Open in Paperboat" makes of it. */
async function invitation(hub = 'rig', many = false) {
  const {body} = await ask(`/h/${hub}/auth/invitations`, {many, may: 'edit', days: 7}, cookies[hub]);
  const code = (body.link as string).split('#')[1]!;
  secrets.push(code);
  return {code, page: body.link as string};
}
async function appLink(code: string, name = '') {
  const {body} = await ask('/join/ticket', {code, name});
  expect(body.ticket, 'the gateway gives a ticket for a good link').toBeTruthy();
  secrets.push(body.ticket);
  return `paperboat://join/${new URL(origin).host}#${body.ticket as string}`;
}
/** What the system does with a link while Paperboat runs: a second start with it, which hands it over and ends. */
const start = (...args: string[]) => promisify(execFile)(electronBin, [...switches, ...args], {env, timeout: 30_000});

const asks = () => page.locator('.join-dialog');
const hubs = () => page.getByRole('dialog', {name: 'Hubs'});
const people = async () => (await ask('/h/rig/auth/people', undefined, cookies.rig)).body;

test.beforeAll(async () => {
  for (const d of ['h', 'kept']) mkdirSync(join(home, d), {recursive: true});
  const backend = () => {
    const s = http.createServer((_q, r) => void r.end('ok'));
    backends.push(s);
    s.listen(0, '127.0.0.1');
    return once(s, 'listening').then(() => (s.address() as AddressInfo).port);
  };
  const hub = async (id: string, name: string): Promise<Hub> => {
    const root = join(home, id);
    mkdirSync(join(root, '.paperboat'), {recursive: true});
    writeFileSync(join(root, '.paperboat/hub.toml'), `id = "${id}"\nname = "${name}"\nauthor = "Mika"\ncreated = "2026-12-10T00:00:00Z"\n`);
    stores[id] = PeopleStore.open(join(home, 'kept'), id);
    return {
      id,
      name,
      author: 'Mika',
      token: id[0]!.repeat(64),
      runCode: true,
      ports: {malachite: await backend(), simplicial: await backend()},
      people: stores[id],
      launcher: {
        root,
        scrubRoots: [root, home],
        runCli: async argv => JSON.parse(execFileSync(bin, [...argv, '--json'], {env, timeout: 30_000, encoding: 'utf8'}) || 'null'),
      },
    };
  };
  execFileSync(
    'openssl',
    ['req', '-x509', '-newkey', 'rsa:2048', '-nodes', '-days', '1', '-subj', '/CN=127.0.0.1', '-keyout', 'key.pem', '-out', 'cert.pem'],
    {cwd: home, stdio: 'ignore'},
  );
  front = https.createServer({key: readFileSync(join(home, 'key.pem')), cert: readFileSync(join(home, 'cert.pem'))});
  front.listen(0, '127.0.0.1');
  await once(front, 'listening');
  origin = `https://127.0.0.1:${(front.address() as AddressInfo).port}`;
  const server = gateway([await hub('rig', 'Rig Bench'), await hub('lab', 'Furuta Lab')], origin);
  front.on('request', server.listeners('request')[0] as http.RequestListener);

  for (const [id, host] of [
    ['rig', 'Ada'],
    ['lab', 'Mika'],
  ] as const) {
    const code = stores[id]!.hostLink().code;
    secrets.push(code);
    cookies[id] = (await ask('/join', {code, name: host})).cookie;
  }

  app = await electron.launch({args: switches, env});
  app.process().stdout?.on('data', d => (printed += d));
  app.process().stderr?.on('data', d => (printed += d));
  page = await app.firstWindow();
  page.on('console', m => (printed += m.text()));
  await expect(page.locator('header.bar .pb-hub-pill')).toBeVisible();
});

test.afterAll(async () => {
  await closeLauncher(app);
  for (const s of [front, ...backends]) {
    s?.close();
    s?.closeAllConnections();
  }
  try {
    execFileSync(bin, ['daemon', 'stop'], {env, timeout: 30_000, stdio: 'ignore'});
  } catch {}
  removeHome(home);
});

test('a link asks first and joins only on Join; the hub then stands under Server, in use', async () => {
  const {code} = await invitation();
  await start(await appLink(code, 'Tom'));
  await expect(asks()).toBeVisible();
  await expect(asks()).toContainText('Rig Bench');
  await expect(asks()).toContainText('Ada invites you to this hub.');
  await expect(asks()).toContainText(new URL(origin).host);
  await expect(asks().getByRole('textbox', {name: 'Your name'})).toHaveValue('Tom');
  await expect(asks().getByRole('textbox', {name: 'Your name'})).toBeFocused();
  expect((await people()).people).toHaveLength(1);
  await asks().getByRole('textbox', {name: 'Your name'}).fill('Tom B');
  await asks().getByRole('button', {name: 'Join'}).click();
  await expect(asks()).toHaveCount(0);
  expect((await people()).people.map((p: {name: string}) => p.name)).toEqual(['Ada', 'Tom B']);
  await expect(page.locator('header.bar .pb-hub-pill')).toContainText(/Rig Bench\s*·\s*server/);
  await page.locator('header.bar .pb-hub-pill').click();
  await expect(hubs().locator('[aria-label="Server"]')).toContainText('Rig Bench');
  await expect(hubs().getByRole('list', {name: 'People'}).getByRole('listitem')).toContainText(['Ada', 'Tom B you']);
  await page.keyboard.press('Escape');

  // the hub's own store holds its sign-in and no other, and the invitation's is gone
  const saved = (await page.evaluate(() => window.paperboat.hubStateGet())) as {remoteHubs: {id: string}[]};
  const jars = await app.evaluate(
    async ({session}, names) => Promise.all(names.map(n => session.fromPartition(n).cookies.get({}))),
    [`persist:remote-hub-${saved.remoteHubs[0]!.id}`, 'invitation-1'],
  );
  expect(jars[0]!.map(c => c.path).sort()).toEqual(['/h/rig/', '/join']);
  expect(jars[1]).toEqual([]);
});

test('a hub this computer is in opens, and the link stays unused', async () => {
  const {code} = await invitation();
  await page.locator('header.bar .pb-hub-pill').click();
  await hubs().getByRole('button', {name: 'Close hub'}).click();
  await page.keyboard.press('Escape');
  await start(await appLink(code));
  await expect(page.locator('header.bar .pb-hub-pill')).toContainText(/Rig Bench\s*·\s*server/);
  await expect(asks()).toHaveCount(0);
  const {invitations, people: there} = await people();
  expect(invitations.filter((i: {used: number}) => i.used === 0)).toHaveLength(1);
  expect(there).toHaveLength(2);
});

test('a link that lets nobody in says which, and Cancel joins nothing', async () => {
  const lab = await invitation('lab');
  const link = await appLink(lab.code);
  await ask('/join', {code: lab.code, name: 'Nia'});
  await start(link);
  await expect(asks()).toContainText('This link has been used. It worked once.');
  await expect(asks()).toContainText('Ask Mika for a new one.');
  await expect(asks().getByRole('button', {name: 'Join'})).toHaveCount(0);
  await asks().getByRole('button', {name: 'Cancel'}).click();
  await start(`paperboat://join/${new URL(origin).host}#AAAAAAAAAAAAAAAAAAAAAA`);
  await expect(asks()).toContainText('This link no longer works.');
  await expect(asks()).toContainText("Press Open in Paperboat on the invitation's page again.");
  await asks().getByRole('button', {name: 'Cancel'}).click();
  await expect(asks()).toHaveCount(0);
});

test("an invitation's own address in the field of Connect… opens the same window", async () => {
  const other = await invitation('lab');
  await page.locator('header.bar .pb-hub-pill').click();
  await hubs().getByRole('button', {name: 'Connect to remote hub…'}).click();
  const connect = page.getByRole('dialog', {name: 'Connect to remote hub'});
  await connect.getByRole('textbox', {name: 'Remote hub URL'}).fill(other.page);
  await connect.getByRole('button', {name: 'Connect'}).click();
  await expect(connect).toHaveCount(0);
  await expect(asks()).toContainText('Mika invites you to this hub.');
  await asks().getByRole('button', {name: 'Cancel'}).click();
  await expect(asks()).toHaveCount(0);
  expect((await ask('/h/lab/auth/people', undefined, cookies.lab)).body.people).toHaveLength(2);
});

test('an argument beside a link opens nothing: no page, no file, no program', async () => {
  const {code} = await invitation('lab');
  const before = app.windows().length;
  await start(await appLink(code), '--open', 'http://127.0.0.1:1/', '--page', 'console', '/tmp/no-such.pbr');
  await expect(asks()).toContainText('Furuta Lab');
  expect(app.windows()).toHaveLength(before);
  await expect(page.locator('.toast')).toHaveCount(0);
  await expect(page.getByRole('region', {name: 'Console'})).toHaveCount(0);
  await asks().getByRole('button', {name: 'Cancel'}).click();
});

test('closing the window that asks is Cancel: the next window asks nothing', async () => {
  const {code} = await invitation('lab');
  await start(await appLink(code));
  await expect(asks()).toContainText('Furuta Lab');
  // an app's window keeps Paperboat running while the Launcher's is closed
  const at = `http://127.0.0.1:${(backends[0]!.address() as AddressInfo).port}/`;
  const opening = app.waitForEvent('window');
  await app.evaluate(({app}, to) => app.emit('second-instance', {}, [], '/', {argv: ['electron', '--open', to, '--title', 'Dev']}), at);
  const other = await opening;
  await (await app.browserWindow(page)).evaluate(w => w.close());
  await expect.poll(() => app.windows()).toHaveLength(1);
  const next = app.waitForEvent('window');
  await start();
  page = await next;
  await expect(page.locator('header.bar .pb-hub-pill')).toBeVisible();
  expect(await page.evaluate(() => window.paperboat.invitationCurrent())).toBeNull();
  await other.close();
});

test('no code and no ticket is printed, kept in a file, or handed to another process', async () => {
  const has = (text: string) => secrets.filter(s => s && text.includes(s));
  expect(has(printed)).toEqual([]);
  // everything under the Launcher's home: its state, its stores, its logs
  const files = readdirSync(join(home, 'launcher'), {recursive: true, withFileTypes: true}).filter(e => e.isFile());
  for (const f of files) expect(has(readFileSync(join(f.parentPath, f.name), 'latin1')), f.name).toEqual([]);
  // the running processes: none has one in its arguments or its environment
  for (const pid of readdirSync('/proc').filter(p => /^\d+$/.test(p))) {
    for (const what of ['cmdline', 'environ']) {
      let text = '';
      try {
        text = readFileSync(`/proc/${pid}/${what}`, 'latin1');
      } catch {
        continue; // gone, or another user's
      }
      expect(has(text), `${pid} ${what}`).toEqual([]);
    }
  }
});

test('a start with a link asks too', async () => {
  const {code} = await invitation('lab');
  await closeLauncher(app);
  const link = await appLink(code, 'Nia');
  app = await electron.launch({args: [...switches, link], env});
  page = await app.firstWindow();
  await expect(asks()).toContainText('Furuta Lab');
  await asks().getByRole('button', {name: 'Cancel'}).click();
});
