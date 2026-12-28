// The whole way of a hub on a server. `paperboat share` puts one there with a real `paperboat share --serve`, and two
// Launchers, the host's and a guest's, come in by their links over https: New hub… makes a hub on the server, its app
// opens, the guest joins by an invitation, and the host takes them out. Only Tailscale and the apps are stood in for.

import {_electron as electron, expect, test, type ElectronApplication, type Page} from '@playwright/test';
import {execFile, execFileSync, spawn, type ChildProcess} from 'node:child_process';
import {once} from 'node:events';
import {copyFileSync, existsSync, mkdirSync, readFileSync, writeFileSync} from 'node:fs';
import http from 'node:http';
import https from 'node:https';
import net, {type AddressInfo} from 'node:net';
import {join} from 'node:path';
import type {Duplex} from 'node:stream';
import {promisify} from 'node:util';
import {installed} from '../../share/test/installed.ts';
import {domain, tailnet} from '../../share/test/tailnet.ts';
import {closeLauncher, removeHome, tempHome} from './home.ts';

const here = new URL('.', import.meta.url).pathname;
const bin = process.env.PAPERBOAT_BIN || join(here, '../../../build/paperboat');
/** The name Tailscale gives the server. */
const at = 'furuta.' + domain;

// Malachite as far as this goes. A folder is the hub its hub.toml says:
const HUB = `import {readFileSync} from 'node:fs';
export const peek = root => {
  try {
    const toml = readFileSync(root + '/.paperboat/hub.toml', 'utf8');
    const said = key => new RegExp('^' + key + ' = "(.*)"$', 'm').exec(toml)?.[1];
    return {id: said('id'), name: said('name')};
  } catch {
    return null;
  }
};
export const exampleAbove = () => undefined;
`;
// and its server, a shared one, knows who may run code and answers only what comes through the gateway
const MALACHITE = `import http from 'node:http';
http.createServer((q, r) => {
  if (!q.headers['x-paperboat-gateway']) return r.writeHead(403, {'x-paperboat-rights': '1'}).end();
  const said = name => decodeURIComponent(q.headers['x-paperboat-' + name] ?? '');
  r.writeHead(200, {'content-type': 'text/html; charset=utf-8'})
    .end('<!doctype html><title>Stand-in</title><p>' + said('hub-name') + ': ' + said('person-name') + ', ' + said('person-role'));
}).listen(Number(process.argv[process.argv.indexOf('--port') + 1]), '127.0.0.1');
`;

/** The folders a computer of its own writes in, and the environment that says so. */
function computer(dir: string) {
  for (const d of ['user', 'config', 'data', 'xdg', 'state']) mkdirSync(join(dir, d), {recursive: true});
  return {
    ...process.env,
    HOME: join(dir, 'user'),
    XDG_DOCUMENTS_DIR: join(dir, 'user/Documents'),
    XDG_CONFIG_HOME: join(dir, 'config'),
    XDG_DATA_HOME: join(dir, 'xdg'),
    XDG_STATE_HOME: join(dir, 'state'),
    PAPERBOAT_BIN: bin,
    PAPERBOAT_DATA_DIR: join(dir, 'data'),
    PAPERBOAT_BACKENDS: 'native',
  };
}

test.describe.configure({mode: 'serial'});

let apps: ReturnType<typeof installed>;
let server: NodeJS.ProcessEnv;
let service: ChildProcess;
/** What the service wrote to its log, and what came to its address: both are said when a test fails. */
let log = '';
const came: string[] = [];
let front: https.Server;
const upgraded = new Set<Duplex>();
/** The two Launchers: their homes, and the app and the window of each. */
const homes: string[] = [];
const launchers: ElectronApplication[] = [];
let host: Page;
let guest: Page;
let guestApp: Page;
/** The host's link, as `paperboat share` printed it. */
let first = '';

const hubs = (page: Page) => page.getByRole('dialog', {name: 'Hubs'});
const inUse = (page: Page) => page.locator('header.bar .pb-hub-pill');
// a row under Server: the list is a listbox, or a grid once a row of it has a key
const onServer = (page: Page, name: string) => hubs(page).locator('[aria-label="Server"] [data-item]').filter({hasText: name});
const openHubs = async (page: Page) => {
  await inUse(page).click();
  await expect(hubs(page)).toBeVisible();
};
const closeHubs = async (page: Page) => {
  await hubs(page).getByRole('button', {name: 'Close', exact: true}).click();
  await expect(hubs(page)).toHaveCount(0);
};

/** A link pasted into Connect to remote hub…, and Join with a name. */
async function comeIn(page: Page, link: string, name: string) {
  await openHubs(page);
  await hubs(page).getByRole('button', {name: 'Connect to remote hub…'}).click();
  const connect = page.getByRole('dialog', {name: 'Connect to remote hub'});
  await connect.getByRole('textbox', {name: 'Remote hub URL'}).fill(link);
  await connect.getByRole('button', {name: 'Connect'}).click();
  const asks = page.locator('.join-dialog');
  await asks.getByRole('textbox', {name: 'Your name'}).fill(name);
  await asks.getByRole('button', {name: 'Join'}).click();
  await expect(asks).toHaveCount(0);
  await closeHubs(page); // it was under the question all along
}

/** A Launcher on a computer of its own, which finds the server's name at the stand-in for Tailscale. */
async function launcher(port: number) {
  const home = tempHome('pb-serve-');
  homes.push(home);
  const app = await electron.launch({
    args: [
      join(here, '..'),
      '--ignore-certificate-errors', // the stand-in's own
      `--host-resolver-rules=MAP ${at} 127.0.0.1:${port}`,
      ...(process.env.CI ? ['--no-sandbox', '--disable-gpu'] : []),
    ],
    env: {...computer(home), PAPERBOAT_HOME: home, PAPERBOAT_RUNTIME_DIR: join(home, 'run')},
  });
  launchers.push(app);
  const page = await app.firstWindow();
  await expect(inUse(page)).toBeVisible();
  return page;
}

/** The hub's Malachite, opened from the Launcher's Apps page. */
async function openMalachite(page: Page) {
  const app = launchers[page === host ? 0 : 1]!;
  const next = app.waitForEvent('window');
  await page.locator('.acard.app-malachite').getByRole('button', {name: 'Open'}).click();
  return next;
}

test.beforeAll(async () => {
  // the server: stand-ins for the installed apps and for Tailscale, no systemd to switch a unit on in, and no containers
  // to wait for (a `podman info` that hangs outlasts the request for the server's runtimes)
  apps = installed('new', {});
  const stand = tailnet(apps.dir);
  for (const none of ['systemctl', 'podman', 'docker'])
    writeFileSync(join(apps.dir, 'tailnet/bin', none), '#!/bin/sh\nexit 1\n', {mode: 0o755});
  writeFileSync(join(apps.home, 'apps/malachite/server/hub.ts'), HUB);
  writeFileSync(join(apps.home, 'apps/malachite/server/main.ts'), MALACHITE);
  for (const app of ['malachite', 'julix', 'simplicial', 'articula']) writeFileSync(join(apps.home, 'apps', app + '.toml'), '');
  server = {...computer(apps.dir), PATH: stand.path, PAPERBOAT_HOME: apps.home, PAPERBOAT_RUNTIME_DIR: apps.run};
  copyFileSync(join(here, '../../../apps.toml'), join(apps.dir, 'data/apps.toml'));
  writeFileSync(join(apps.dir, 'data/indexes.toml'), '');

  // what Tailscale does with a request at its address: https, handed on to the socket `tailscale serve` was given
  execFileSync(
    'openssl',
    ['req', '-x509', '-newkey', 'rsa:2048', '-nodes', '-days', '1', '-subj', '/CN=' + at, '-keyout', 'key.pem', '-out', 'cert.pem'],
    {cwd: apps.dir, stdio: 'ignore'},
  );
  const socket = () => stand.serve().Web?.[at + ':443']?.Handlers['/'].Proxy.slice('unix:'.length);
  const handed = (req: http.IncomingMessage) => ({
    ...req.headers,
    host: 'localhost',
    'x-forwarded-host': req.headers.host,
    'x-forwarded-proto': 'https',
    'x-forwarded-for': '100.64.0.2',
  });
  front = https.createServer({key: readFileSync(join(apps.dir, 'key.pem')), cert: readFileSync(join(apps.dir, 'cert.pem'))}, (req, res) => {
    res.on('close', () => came.push(`${req.method} ${req.url} ${res.headersSent ? res.statusCode : 'no answer'}`));
    const socketPath = socket();
    if (!socketPath) return void res.destroy();
    const on = http.request({socketPath, path: req.url, method: req.method, headers: handed(req), agent: false}, answer => {
      res.writeHead(answer.statusCode!, answer.headers);
      answer.pipe(res);
    });
    on.on('error', () => res.destroy());
    req.pipe(on);
  });
  front.on('upgrade', (req, from, head) => {
    const socketPath = socket();
    if (!socketPath) return void from.destroy();
    const to = net.connect(socketPath, () => {
      const headers = Object.entries(handed(req)).map(([name, value]) => `${name}: ${String(value)}\r\n`);
      to.write(`${req.method} ${req.url} HTTP/1.1\r\n${headers.join('')}\r\n`);
      to.write(head);
      to.pipe(from).pipe(to);
    });
    for (const [end, other] of [
      [from, to],
      [to, from],
    ] as const) {
      upgraded.add(end);
      end.on('error', () => other.destroy()).on('close', () => upgraded.delete(end));
    }
  });
  front.listen(0, '127.0.0.1');
  await once(front, 'listening');
  const {port} = front.address() as AddressInfo;

  // the service as the server's systemd runs it, and the first hub as somebody types it there
  service = spawn(bin, ['share', '--serve'], {env: server, stdio: ['ignore', 'ignore', 'pipe']});
  service.stderr!.on('data', d => (log += d));
  await expect.poll(() => existsSync(join(apps.run, 'share.sock')) || log).toBe(true); // or what it said
  const {stdout} = await promisify(execFile)(bin, ['share', '--name', 'Furuta Lab', '--open', 'tailscale', '--json'], {
    env: server,
    timeout: 60_000,
  });
  const shared = JSON.parse(stdout) as {link: string; service: string};
  expect(shared.service).toBe('terminal');
  first = shared.link;

  host = await launcher(port);
  guest = await launcher(port);
});

test.afterAll(async () => {
  for (const app of launchers) await closeLauncher(app);
  if (service && service.exitCode === null && service.signalCode === null) {
    service.kill();
    await once(service, 'exit');
  }
  front?.close();
  front?.closeAllConnections();
  for (const end of upgraded) end.destroy();
  // each computer's daemon, with that computer's environment and no other: without one this would be yours
  for (const env of [server, ...homes.map(h => ({...computer(h), PAPERBOAT_HOME: h, PAPERBOAT_RUNTIME_DIR: join(h, 'run')}))]) {
    if (!env) continue;
    try {
      execFileSync(bin, ['daemon', 'stop'], {env, timeout: 30_000, stdio: 'ignore'});
    } catch {}
  }
  apps?.remove();
  for (const home of homes) removeHome(home);
});

test.afterEach(({}, info) => {
  if (info.status !== info.expectedStatus) console.log(`The service:\n${log}\nAsked of it:\n${came.slice(-60).join('\n')}`);
});

test('the host comes in by the link `paperboat share` printed', async () => {
  expect(first).toContain(`https://${at}/join#`);
  await comeIn(host, first, 'Mika');
  await expect(inUse(host)).toContainText(/Furuta Lab\s*·\s*server/);
});

test('New hub… makes a hub on the server, and it opens', async () => {
  await openHubs(host);
  await hubs(host).getByRole('button', {name: 'New hub…'}).click();
  const dialog = host.getByRole('dialog', {name: 'New hub'});
  await dialog.getByRole('textbox', {name: 'Name'}).fill('Tank study');
  await expect(dialog.getByRole('radio', {name: 'Server'})).toBeChecked();
  await dialog.getByRole('button', {name: 'Make'}).click();
  await expect(onServer(host, 'Tank study')).toHaveAttribute('aria-selected', 'true', {timeout: 60_000});
  await expect(onServer(host, 'Tank study')).toContainText('1 person');
  // a folder on the server, in the list of what it shares
  expect(existsSync(join(apps.dir, 'user/Hubs/Tank study/.paperboat'))).toBe(true);
  const listed = JSON.parse(readFileSync(join(apps.home, 'shared/hubs.json'), 'utf8')) as {hubs: {folder: string}[]};
  expect(listed.hubs.map(h => h.folder.split('/').pop())).toEqual(['Furuta Lab', 'Tank study']);

  await hubs(host).getByRole('button', {name: 'Use this hub'}).click();
  await expect(inUse(host)).toContainText(/Tank study\s*·\s*server/);
  await closeHubs(host);
  const hostApp = await openMalachite(host);
  await expect(hostApp.getByText('Tank study: Mika, host')).toBeVisible();
  await hostApp.close();
});

test('a guest joins it by an invitation and opens its app', async () => {
  await openHubs(host);
  await onServer(host, 'Tank study').click();
  await hubs(host).getByRole('button', {name: 'Invite…'}).click();
  const invitation = host.getByRole('dialog', {name: 'Invitation'});
  const link = invitation.locator('.pb-invite-link code');
  await expect(link).toContainText(`https://${at}/join#`);
  await comeIn(guest, (await link.textContent())!, 'Tom');
  await expect(invitation).toContainText('Tom has joined with it.');
  await invitation.getByRole('button', {name: 'Done'}).click();
  await closeHubs(host);

  await expect(inUse(guest)).toContainText(/Tank study\s*·\s*server/);
  guestApp = await openMalachite(guest);
  await expect(guestApp.getByText('Tank study: Tom, guest')).toBeVisible();
});

test('the host takes the guest out, who is told and gets nothing more', async () => {
  await openHubs(host);
  await onServer(host, 'Tank study').click();
  await hubs(host)
    .getByRole('tab', {name: /^People/})
    .click();
  const people = hubs(host).getByRole('list', {name: 'People'});
  await expect(people.getByRole('listitem')).toContainText(['Mika you', 'Tom']);
  await people.getByRole('button', {name: 'Tom: more'}).click();
  await host.getByRole('menuitem', {name: 'Remove…'}).click();
  await host.getByRole('dialog', {name: 'Remove Tom'}).getByRole('button', {name: 'Remove', exact: true}).click();
  await expect(people.getByRole('listitem')).toHaveCount(1);
  await closeHubs(host);

  await guestApp.reload();
  await expect(guestApp.locator('body')).toContainText('Mika has taken you out of this hub.');
  await openHubs(guest);
  await expect(hubs(guest).getByText('Mika has taken you out of this hub.')).toBeVisible();
});
