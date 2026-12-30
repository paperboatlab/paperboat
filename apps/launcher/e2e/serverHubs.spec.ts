// The Hubs window with hubs on a server: two hubs behind a real gateway, one where this Launcher's person is the host and
// one where they are a guest. Each keeps its own session, as after a link.

import {_electron as electron, expect, test, type ElectronApplication, type Page} from '@playwright/test';
import {execFileSync} from 'node:child_process';
import {once} from 'node:events';
import {mkdirSync, writeFileSync} from 'node:fs';
import http from 'node:http';
import type {AddressInfo} from 'node:net';
import {join} from 'node:path';
import {gateway, type Hub} from '../../share/src/gateway.ts';
import {NotMade} from '../../share/src/make.ts';
import {PeopleStore} from '../../share/src/people.ts';
import {closeLauncher, removeHome, tempHome} from './home.ts';
import {windowFits} from './windows.ts';

const here = new URL('.', import.meta.url).pathname;
const bin = process.env.PAPERBOAT_BIN || join(here, '../../../build/paperboat');
const home = tempHome('pb-server-hubs-');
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

test.describe.configure({mode: 'serial'});
let app: ElectronApplication;
let page: Page;
const servers: http.Server[] = [];
let origin = '';
const stores: Record<string, PeopleStore> = {};
/** What New hub… asked the server for: the name and who asked. */
const asked: [string, string][] = [];
/** What the Launcher asked of a hub to change it: method and path, with the right each request came with. */
const changes: string[] = [];

const listen = async (s: http.Server, port = 0) => {
  servers.push(s);
  s.listen(port, '127.0.0.1');
  await once(s, 'listening');
  return (s.address() as AddressInfo).port;
};

/** A request a page of the gateway makes: its cookie comes back as name and value. */
async function ask(path: string, body?: object, cookie = '', method = body ? 'POST' : 'GET') {
  const res = await fetch(origin + path, {
    method,
    headers: {origin, ...(cookie ? {cookie} : {}), ...(method === 'GET' ? {} : {'content-type': 'application/json'})},
    body: body && JSON.stringify(body),
  });
  const set = res.headers.getSetCookie()[0]?.split(';')[0] ?? '';
  return {status: res.status, cookie: set, body: await res.json().catch(() => undefined)};
}
const join_ = async (code: string, name: string) => {
  const {status, cookie} = await ask('/join', {code, name});
  if (status !== 200) throw new Error(`join ${name}: ${status}`);
  return cookie;
};
const invite = async (hub: string, host: string) => {
  const {body} = await ask(`/h/${hub}/auth/invitations`, {many: false, may: 'edit', days: 7}, host);
  return body.link.split('#')[1] as string;
};

/** This Launcher's session of a saved hub, as joining leaves it. */
async function session(hub: string, name: string, cookie: string) {
  const url = `${origin}/h/${hub}`;
  const saved = await page.evaluate(([url, name]) => window.paperboat.hubRemoteSave({url, name}), [url, name]);
  const [key, value] = cookie.split('=');
  await app.evaluate(
    async ({session}, of) => {
      await session.fromPartition(of.partition).cookies.set({url: of.url, name: of.key, value: of.value, path: of.path, httpOnly: true});
    },
    {partition: `persist:remote-hub-${(saved as {id: string}).id}`, url: origin, key, value, path: `/h/${hub}/`},
  );
}

const cookies: Record<string, string> = {};
const hubs = () => page.getByRole('dialog', {name: 'Hubs'});
const row = (name: string) => hubs().getByRole('option', {name: new RegExp(`^${name}`)});
const openHubs = async () => {
  await page.locator('header.bar .pb-hub-pill').click();
  await expect(hubs()).toBeVisible();
};

test.beforeAll(async () => {
  for (const d of ['h', 'kept']) mkdirSync(join(home, d), {recursive: true});
  execFileSync(bin, ['hub', 'new', 'Pump Study', '--in', join(home, 'pump')], {env, timeout: 30_000});
  const backend = () => listen(http.createServer((_q, r) => void r.end('ok')));
  const hub = async (id: string, name: string): Promise<Hub> => {
    const root = join(home, id);
    mkdirSync(join(root, '.paperboat'), {recursive: true});
    writeFileSync(join(root, '.paperboat/hub.toml'), `id = "${id}"\nname = "${name}"\nauthor = "Mika"\ncreated = "2026-12-10T00:00:00Z"\n`);
    stores[id] = PeopleStore.open(join(home, 'kept'), id);
    return {
      id,
      name,
      author: 'Mika',
      token: id[0].repeat(64),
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
  const free = http.createServer().listen(0, '127.0.0.1');
  await once(free, 'listening');
  const {port} = free.address() as AddressInfo;
  free.close();
  await once(free, 'close');
  origin = `http://127.0.0.1:${port}`;
  // what `paperboat share --serve` does for New hub…, without a folder in ~/Hubs: a hub more, with the asker its host
  const server = gateway([await hub('rig', 'Rig Bench'), await hub('lab', 'Furuta Lab')], origin, {
    make: async (name, maker) => {
      asked.push([name, maker]);
      if (name === 'Rig Bench') throw new NotMade(409, 'There is already something at ~/Hubs/Rig Bench on the server. Pick another name.');
      const made = await hub('tank', name);
      server.add(made);
      made.people!.makeHost(maker);
      return {id: made.id, name, url: `${origin}/h/${made.id}/`, code: made.people!.hostLink(60_000).code};
    },
  });
  server.on('request', req => {
    if (req.method !== 'GET' && req.method !== 'HEAD' && /Electron\//.test(req.headers['user-agent'] ?? ''))
      changes.push(`${req.method} ${req.url}`);
  });
  await listen(server, port);

  // Rig Bench: this person is the host, and Tom a guest
  cookies.rig = await join_(stores.rig.hostLink().code, 'Mika');
  cookies.tom = await join_(await invite('rig', cookies.rig), 'Tom');
  // Furuta Lab: Ada is the host, this person a guest
  cookies.ada = await join_(stores.lab.hostLink().code, 'Ada');
  cookies.lab = await join_(await invite('lab', cookies.ada), 'Nia');

  app = await electron.launch({args: [join(here, '..'), ...(process.env.CI ? ['--no-sandbox', '--disable-gpu'] : [])], env});
  page = await app.firstWindow();
  await expect(page.locator('header.bar .pb-hub-pill')).toBeVisible();
  await session('rig', 'Rig Bench', cookies.rig);
  await session('lab', 'Furuta Lab', cookies.lab);
  await page.reload();
  await openHubs();
});

test.afterAll(async () => {
  await closeLauncher(app);
  for (const s of servers.filter(s => s.listening)) {
    s.close();
    s.closeAllConnections();
  }
  try {
    execFileSync(bin, ['daemon', 'stop'], {env, timeout: 30_000, stdio: 'ignore'});
  } catch {}
  removeHome(home);
});

test('the list is in two groups, and a hub on a server says how many people it has', async () => {
  await expect(hubs().locator('.item-group')).toHaveText(['This computer', 'Server']);
  await expect(hubs().getByRole('listbox', {name: 'This computer'}).getByRole('option')).toContainText(['Pump Study']);
  await expect(row('Rig Bench')).toContainText('2 people');
  await expect(row('Furuta Lab')).toContainText('2 people');
});

test('the host sees who is there, invites, changes what a guest may do and takes them out', async () => {
  await row('Rig Bench').click();
  await expect(hubs().locator('dt', {hasText: /^On$/})).toBeVisible();
  await hubs()
    .getByRole('tab', {name: /^People/})
    .click();
  const people = hubs().getByRole('list', {name: 'People'});
  await expect(people.getByRole('listitem')).toContainText(['Mika you', 'Tom']);

  await hubs().getByRole('button', {name: 'Invite…'}).click();
  const invitation = page.getByRole('dialog', {name: 'Invitation'});
  await expect(invitation).toContainText(`${origin}/join#`);
  await expect(invitation.getByRole('img', {name: 'The link as a QR code'})).toBeVisible();
  await expect.poll(() => stores.rig.invitations().length).toBe(1);
  await invitation.getByRole('button', {name: 'Done'}).click();
  // neither copied nor used: the window takes it back
  await expect.poll(() => stores.rig.invitations().length).toBe(0);

  const tom = () => stores.rig.people().find(p => p.name === 'Tom');
  await people.getByRole('button', {name: 'Tom may'}).click();
  await page.getByRole('menuitemcheckbox', {name: 'Edit and run code'}).click();
  await expect.poll(() => tom()?.may).toBe('run');

  await people.getByRole('button', {name: 'Tom: more'}).click();
  await page.getByRole('menuitem', {name: 'Remove…'}).click();
  await page.getByRole('dialog', {name: 'Remove Tom'}).getByRole('button', {name: 'Remove', exact: true}).click();
  await expect(people.getByRole('listitem')).toContainText(['Mika you']);
  await expect(people.getByRole('listitem')).toHaveCount(1);
  expect(tom()).toBeUndefined();
  await expect(row('Rig Bench')).toContainText('1 person');
  await expect(page.locator('.toast').filter({hasText: /Couldn't/})).toHaveCount(0);
});

test('a guest sees who is there and changes nothing', async () => {
  changes.length = 0;
  await row('Furuta Lab').click();
  // the other row keeps what its People last showed
  await expect(row('Rig Bench')).toContainText('1 person');
  await hubs()
    .getByRole('tab', {name: /^People/})
    .click();
  const people = hubs().getByRole('list', {name: 'People'});
  await expect(people.getByRole('listitem')).toContainText(['Ada', 'Nia you']);
  await expect(hubs().getByRole('button', {name: 'Invite…'})).toHaveCount(0);
  await expect(people.getByRole('button')).toHaveCount(0);
  await expect(hubs().getByRole('list', {name: 'Invitations'})).toHaveCount(0);
  expect(changes).toEqual([]);
});

test('somebody taken out reads the two sentences in the hub’s place, and takes it off the list', async () => {
  const nia = stores.lab.people().find(p => p.name === 'Nia')!;
  expect((await ask(`/h/lab/auth/people/${nia.id}`, undefined, cookies.ada, 'DELETE')).status).toBe(204);
  await expect(hubs().getByText('Ada has taken you out of this hub.')).toBeVisible();
  await expect(hubs().getByText('To come back, ask for a new invitation.')).toBeVisible();
  await expect(hubs().getByRole('tab', {name: /^People/})).toHaveCount(0);
  await expect(hubs().getByRole('button', {name: 'Use this hub'})).toHaveCount(0);
  await hubs().getByRole('button', {name: 'Remove from the list'}).click();
  await expect(row('Furuta Lab')).toHaveCount(0);
  await expect(row('Rig Bench')).toBeVisible();
});

test('New hub… makes one on the server this person is a host on, and its host needs no link', async () => {
  const dialog = page.getByRole('dialog', {name: 'New hub'});
  const make = async (name: string) => {
    await hubs().getByRole('button', {name: 'New hub…'}).click();
    await dialog.getByRole('textbox', {name: 'Name'}).fill(name);
    await dialog.getByRole('button', {name: 'Make'}).click();
    await expect(dialog).toHaveCount(0);
  };
  await hubs().getByRole('button', {name: 'New hub…'}).click();
  const on = dialog.getByRole('radiogroup', {name: 'On'});
  await expect(on.getByRole('radio')).toHaveText(['This computer', 'Server']);
  await expect(on.getByRole('radio', {name: 'Server'})).toBeChecked();
  await windowFits(app, page);
  await expect(dialog.getByRole('button', {name: 'Make'})).toBeDisabled();
  await expect(dialog.locator('code')).toHaveText('~/Hubs/Pump Study');
  await on.getByRole('radio', {name: 'This computer'}).click();
  await expect(dialog.locator('code')).toHaveText('~/Documents/paperboat/Pump Study');
  await dialog.getByRole('button', {name: /^Cancel/}).click();

  await make('Rig Bench');
  await expect(page.locator('.toast').filter({hasText: 'Rig Bench wasn’t made'})).toContainText('Pick another name.');

  await make('Tank study');
  const group = hubs().getByRole('listbox', {name: 'Server'});
  await expect(group.getByRole('option', {name: /^Tank study/})).toHaveAttribute('aria-selected', 'true');
  await expect(row('Tank study')).toContainText('1 person');
  expect(asked).toEqual([
    ['Rig Bench', 'Mika'],
    ['Tank study', 'Mika'],
  ]);
  expect(stores.tank.people().map(p => [p.name, p.role])).toEqual([['Mika', 'host']]);
  // the hub in use stays: none was
  await expect(hubs().getByRole('button', {name: 'Use this hub'})).toBeVisible();
});
