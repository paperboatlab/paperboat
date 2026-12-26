// A remote hub that can't be shown: each cause in its own words with one key that helps, never a network's or a server's
// code on the page; and one that only asks for a sign-in is there, its pill a neutral "sign in" in the list, beside the
// name and in the top bar. The codes are the ones Chromium and the share gateway answer with.
// Then around it: a sign-in asked for the hub being connected, a refused code in words, a hub left before it answered,
// and Apps when only its own request fails.

import {_electron as electron, expect, test, type ElectronApplication, type Page} from '@playwright/test';
import {execFileSync} from 'node:child_process';
import {once} from 'node:events';
import {mkdirSync, readFileSync, writeFileSync} from 'node:fs';
import http from 'node:http';
import https from 'node:https';
import type {AddressInfo} from 'node:net';
import {join} from 'node:path';
import {remoteHubPartition} from '@paperboat/client';
import {gateway} from '../../share/src/gateway.ts';
import {PeopleStore} from '../../share/src/people.ts';
import {closeLauncher, removeHome, tempHome} from './home.ts';

const here = new URL('.', import.meta.url).pathname;
const bin = process.env.PAPERBOAT_BIN || join(here, '../../../build/paperboat');
const home = tempHome('pb-remote-trouble-');
const env = {
  ...process.env,
  PAPERBOAT_BIN: bin,
  PAPERBOAT_HOME: home,
  PAPERBOAT_RUNTIME_DIR: join(home, 'run'),
  PAPERBOAT_DATA_DIR: join(home, 'data'),
  PAPERBOAT_BACKENDS: 'native',
  XDG_DATA_HOME: join(home, 'xdg'),
};

const GENERAL = "Can't reach this hub. Is it shared, and are you on its network?";
const OFFLINE = 'This computer is offline. Connect it to a network, then try again.';
const ADDRESS = "Can't find this hub's address. Check how it is spelled, and your network.";
const CERTIFICATE = "This hub's certificate can't be trusted. Ask whoever shares it.";
const SERVER = "The hub's server answered with an error. Try again, or ask whoever shares it.";
const SIGN_IN = 'Sign in with your developer code to see this hub.';
const CODES = /net::|ERR_[A-Z_]+|HTTP \d|\(\d{3}\)|remote hub (error|unreachable)/;
const PAGES = ['Alt+1', 'Alt+2', 'Alt+3', 'Alt+4', 'Alt+5']; // Apps, Stations, Packages, Runtimes, Console

let app: ElectronApplication;
let page: Page;
let server: ReturnType<typeof gateway>;
let tls: https.Server;
const backends: http.Server[] = [];
let port = 0;
let locked = false; // the share asks for a sign-in again
let breaks: RegExp | null = null; // the requests the server answers with a 500
let holds: RegExp | null = null; // the requests the server leaves unanswered
const code = 'abcde-fghij-klmno-pqrst-uvwxy';
// the share asks `paperboat hub show` for the overview; what else it asks gets an empty answer
const runCli = async (argv: string[]) =>
  argv[0] === 'hub' ? JSON.parse(execFileSync(bin, [...argv, '--json'], {env, timeout: 30_000}).toString()) : [];

const listen = async (s: http.Server | https.Server, at = 0) => {
  s.listen(at, '127.0.0.1');
  await once(s, 'listening');
  return (s.address() as AddressInfo).port;
};
const stop = async (s: http.Server | https.Server) => {
  const closed = once(s, 'close');
  s.close();
  s.closeAllConnections();
  await closed;
};

const dialog = () => page.getByRole('dialog', {name: 'Hubs'});
const line = () => dialog().locator('.remote-trouble');
const row = (name: string) => dialog().locator('.item-row', {hasText: name});
const beside = () => dialog().locator('.detail-name-row').getByRole('status');
const top = () => page.locator('header.bar .pb-hub-pill .pb-hub-pill-status');
const gate = () => page.locator('.remote-gate');
const noCodes = () => expect(page.locator('body')).not.toContainText(CODES);
// a hub on a server can open on its People: what the hub holds is on Overview
const overview = () => dialog().getByRole('tab', {name: 'Overview'}).click();
const openHubs = async () => {
  await page.locator('header.bar .pb-hub-pill').click();
  await expect(dialog()).toBeVisible();
};
const closeHubs = async () => {
  await page.keyboard.press('Escape');
  await expect(dialog()).toHaveCount(0);
};

async function connect(url: string, name: string, withCode = '') {
  await dialog().getByRole('button', {name: 'Connect to remote hub…'}).click();
  const conn = page.getByRole('dialog', {name: 'Connect to remote hub'});
  await conn.getByRole('textbox', {name: 'Remote hub URL'}).fill(url);
  await conn.getByRole('textbox', {name: 'Label (optional)'}).fill(name);
  if (withCode) {
    await expect(conn.getByLabel('Developer code (optional)')).toHaveAttribute('type', 'password');
    await conn.getByLabel('Developer code (optional)').fill(withCode);
    await conn.getByRole('textbox', {name: 'Your name'}).fill('Ada');
  }
  await conn.getByRole('button', {name: 'Connect'}).click();
  await expect(conn).toHaveCount(0);
}

// the Hubs view says `words` once, in place of the two cards, with its one key
async function says(words: string, key: 'Try again' | 'Sign in…') {
  await expect(line()).toContainText(words);
  await expect(dialog().getByText(words)).toHaveCount(1);
  await expect(line().getByRole('button')).toHaveText(key);
  await expect(dialog().getByRole('button', {name: key})).toHaveCount(1);
  await expect(dialog().getByRole('region', {name: 'File types'})).toHaveCount(0);
  await expect(dialog().getByRole('region', {name: 'Recent modifications'})).toHaveCount(0);
  await noCodes();
}

// every page of the hub waits at the same gate, in the same words
async function gated(words: string, key: 'Try again' | 'Sign in…') {
  for (const alt of PAGES) {
    await page.keyboard.press(alt);
    await expect(gate()).toContainText(words);
    await expect(gate().getByRole('button', {name: key})).toBeVisible();
    await noCodes();
  }
  await page.keyboard.press('Alt+1');
}

test.beforeAll(async () => {
  const root = join(home, 'served');
  mkdirSync(join(root, '.paperboat'), {recursive: true});
  mkdirSync(join(root, 'notes'));
  writeFileSync(join(root, '.paperboat/hub.toml'), 'id = "srv1"\nname = "Shared Lab"\nauthor = "Ada"\ncreated = "2026-12-10T00:00:00Z"\n');
  writeFileSync(join(root, 'notes/readme.md'), '# Shared Lab\n');

  // the share's apps, a port each as the gateway asks
  const backend = () => {
    const s = http.createServer((_q, r) => void r.end('ok'));
    backends.push(s);
    return listen(s);
  };
  const hub = async (id: string, name: string) => ({
    id,
    name,
    token: 'z'.repeat(64),
    ports: {malachite: await backend(), simplicial: await backend()},
    readCode: () => (locked ? null : code),
    people: PeopleStore.open(join(home, 'gateway'), id),
    launcher: {root, scrubRoots: [root, home], runCli},
  });
  const probe = http.createServer();
  port = await listen(probe);
  await stop(probe);
  server = gateway([await hub('srv1', 'Shared Lab'), await hub('srv2', 'Second Lab')], `http://127.0.0.1:${port}`);
  // a front on the real gateway that can answer 500, as a server whose own parts fail does, or not answer at all
  const [serve] = server.listeners('request') as http.RequestListener[];
  server.removeAllListeners('request');
  server.on('request', (req, res) => {
    if (holds?.test(req.url ?? '')) return;
    if (breaks?.test(req.url ?? '')) return void res.writeHead(500).end();
    serve!(req, res);
  });
  await listen(server, port);

  // a certificate of the test's own, which nothing trusts
  execFileSync(
    'openssl',
    ['req', '-x509', '-newkey', 'rsa:2048', '-nodes', '-days', '1', '-subj', '/CN=127.0.0.1', '-keyout', 'key.pem', '-out', 'cert.pem'],
    {
      cwd: home,
      stdio: 'ignore',
    },
  );
  tls = https.createServer(
    {key: readFileSync(join(home, 'key.pem')), cert: readFileSync(join(home, 'cert.pem'))},
    (_q, r) => void r.end('ok'),
  );
  await listen(tls);

  app = await electron.launch({args: [join(here, '..'), ...(process.env.CI ? ['--no-sandbox', '--disable-gpu'] : [])], env});
  page = await app.firstWindow();
  await openHubs();
  await connect(`http://127.0.0.1:${port}/h/srv1`, 'Shared Lab', code);
  await expect(beside()).toHaveText('available');
  await expect(dialog().getByRole('region', {name: 'File types'})).toBeVisible();
  await closeHubs();
});

test.afterAll(async () => {
  await closeLauncher(app);
  for (const s of [server, tls, ...backends]) if (s?.listening) await stop(s);
  try {
    execFileSync(bin, ['daemon', 'stop'], {env, timeout: 30_000, stdio: 'ignore'});
  } catch {}
  removeHome(home);
});

test("a hub whose server is gone says it can't be reached, once, and Try again brings it back", async () => {
  await stop(server);
  await openHubs();
  await says(GENERAL, 'Try again');
  await expect(line().locator('[title]')).toHaveAttribute('title', 'net::ERR_CONNECTION_REFUSED');
  await expect(line().getByRole('status')).toHaveAccessibleName('');
  await expect(beside()).toHaveText('unavailable');
  await expect(row('Shared Lab').locator('.pill')).toHaveText('unavailable');
  await expect(top()).toContainText('unavailable');
  await closeHubs();
  await gated(GENERAL, 'Try again');

  await listen(server, port);
  await gate().getByRole('button', {name: 'Try again'}).click();
  await expect(gate()).toHaveCount(0);
  await openHubs();
  await overview();
  await expect(dialog().getByRole('region', {name: 'File types'})).toBeVisible();
  await expect(line()).toHaveCount(0);
  await closeHubs();
});

test('offline, the words say so', async () => {
  const state = (await page.evaluate(() => window.paperboat.hubStateGet())) as {remoteHubs: {id: string}[]};
  // Electron's network emulation doesn't reach the main process's fetch: that fetch answers as Chromium does offline
  const offline = (on: boolean) =>
    app.evaluate(
      ({session}, [name, on]) => {
        const part = session.fromPartition(name as string) as unknown as {fetch?: () => Promise<never>};
        if (on) part.fetch = () => Promise.reject(new Error('net::ERR_INTERNET_DISCONNECTED'));
        else delete part.fetch;
      },
      [remoteHubPartition(state.remoteHubs[0]!.id), on] as const,
    );
  await offline(true);
  await openHubs();
  await says(OFFLINE, 'Try again');
  await offline(false);
  await line().getByRole('button', {name: 'Try again'}).click();
  await overview();
  await expect(dialog().getByRole('region', {name: 'File types'})).toBeVisible();
  await closeHubs();
});

test('a server that answers with an error has its own words, at the gate and in the view', async () => {
  breaks = /\/api\/launcher\//;
  await openHubs();
  await says(SERVER, 'Try again');
  await expect(line().locator('[title]')).toHaveAttribute('title', 'HTTP 500');
  await closeHubs();
  await gated(SERVER, 'Try again');
  breaks = null;
  await gate().getByRole('button', {name: 'Try again'}).click();
  await expect(gate()).toHaveCount(0);
});

test("a page's own request the server fails is in the same words, the hub still there", async () => {
  await openHubs();
  await dialog().getByRole('button', {name: 'Close hub'}).click();
  breaks = /\/api\/launcher\/(overview|stations|packages|runtimes)/;
  await dialog().getByRole('button', {name: 'Use this hub'}).click();
  await says(SERVER, 'Try again');
  await expect(beside()).toHaveText('available');
  await closeHubs();
  for (const alt of ['Alt+2', 'Alt+3', 'Alt+4']) {
    await page.keyboard.press(alt);
    await expect(page.locator('main.pages').getByText(SERVER)).toBeVisible();
    await noCodes();
  }
  breaks = null;
});

test('a hub that only asks for a sign-in shows a neutral "sign in", one line and the Sign in key', async () => {
  locked = true;
  await page.keyboard.press('Alt+1');
  await openHubs();
  await says(SIGN_IN, 'Sign in…');
  const muted = await page.evaluate(() => {
    const probe = document.body.appendChild(document.createElement('i'));
    probe.style.color = 'var(--text-muted)';
    const color = getComputedStyle(probe).color;
    probe.remove();
    return color;
  });
  for (const pill of [beside(), row('Shared Lab').locator('.pill')]) {
    await expect(pill).toHaveText('sign in');
    await expect(pill).toHaveCSS('color', muted);
  }
  await expect(top()).toHaveText('sign in');
  await expect(top()).toHaveCSS('color', muted);
  await expect(page.locator('header.bar .pb-hub-pill')).toHaveAttribute('aria-label', /Shared Lab · .* · sign in$/);
  await expect(page.locator('body')).not.toContainText('unavailable');
  await closeHubs();
  await gated(SIGN_IN, 'Sign in…');
  await expect(gate().getByRole('button', {name: 'Try again'})).toHaveCount(0);
  await gate().getByRole('button', {name: 'Close hub'}).click();
  locked = false;
});

test('an address that is not found and a certificate that is not trusted say which', async () => {
  await openHubs();
  await connect('https://no-such-hub.invalid/h/far', 'Far Lab');
  await says(ADDRESS, 'Try again');
  // from a hub that can't be reached to another: the dialog closes on it, with no "aborted" of the check left behind
  await connect(`https://127.0.0.1:${(tls.address() as AddressInfo).port}/h/self`, 'Self Signed Lab');
  await says(CERTIFICATE, 'Try again');
  await closeHubs();
});

test('the sign-in window opens for the hub being connected, not for the one in use before', async () => {
  const at = `http://127.0.0.1:${port}`;
  await openHubs();
  await dialog().getByRole('button', {name: 'Close hub'}).click(); // whichever hub the test before left
  await connect(`${at}/h/srv1`, 'Shared Lab', code); // the one in use before: it asks for nothing now
  await expect(beside()).toHaveText('available');
  const opened = app.waitForEvent('window', {timeout: 30_000});
  await dialog().getByRole('button', {name: 'Connect to remote hub…'}).click();
  const conn = page.getByRole('dialog', {name: 'Connect to remote hub'});
  await conn.getByRole('textbox', {name: 'Remote hub URL'}).fill(`${at}/h/srv2`);
  await conn.getByRole('textbox', {name: 'Label (optional)'}).fill('Second Lab');
  await conn.getByRole('button', {name: 'Connect'}).click();
  const signIn = await opened;
  await expect.poll(() => signIn.url()).toContain('/h/srv2/auth/sign-in');
  // the window Playwright gave, not one looked up by its address: the main process can have that address a moment after
  // Playwright does, and a look in between closes nothing
  await (await app.browserWindow(signIn)).evaluate(w => w.close());
  await expect(conn).toHaveCount(0);
  await says(SIGN_IN, 'Sign in…');
  await closeHubs();
});

test('a hub left before it answered has no mark again, not "connecting" for good', async () => {
  await openHubs();
  await connect(`http://127.0.0.1:${port}/h/srv2`, 'Second Lab', code); // in use, so the other row goes by its own probe
  holds = /\/h\/srv1\/api\/launcher\/overview/;
  await row('Shared Lab').click();
  await expect(row('Shared Lab').locator('.pill')).toHaveText('connecting');
  await row('Second Lab').click();
  await expect(row('Shared Lab').locator('.pill')).toHaveCount(0);
  holds = null;
  await closeHubs();
});

test('Apps says so when only its own request fails, in the words of the other pages', async () => {
  await openHubs();
  await connect(`http://127.0.0.1:${port}/h/srv1`, 'Shared Lab', code);
  await dialog().getByRole('button', {name: 'Close hub'}).click();
  breaks = /\/api\/launcher\/apps/;
  await dialog().getByRole('button', {name: 'Use this hub'}).click();
  await expect(beside()).toHaveText('available');
  await closeHubs();
  await page.keyboard.press('Alt+1');
  await expect(page.locator('main.pages').getByText(SERVER)).toBeVisible();
  await expect(page.locator('main.pages .agrid')).toHaveCount(0);
  await noCodes();
  breaks = null;
});

test('a wrong developer code is said in words, with no number', async () => {
  await openHubs();
  await connect(`http://127.0.0.1:${port}/h/srv2`, 'Second Lab', 'wrong-wrong-wrong-wrong-wrong');
  const toast = page.locator('.toast').filter({hasText: "Couldn't open Second Lab"});
  await expect(toast).toContainText("That code isn't right. Check it and try again.");
  await expect(toast).not.toContainText(/401|Sign-in failed/);
  await closeHubs();
});

// Shared Lab in use and available, whichever hub the test before left
async function useSharedLab() {
  await openHubs();
  await dialog().getByRole('button', {name: 'Close hub'}).click();
  await connect(`http://127.0.0.1:${port}/h/srv1`, 'Shared Lab', code);
  await expect(beside()).toHaveText('available');
}

test('connecting again to the hub in use, by its address, checks it again', async () => {
  const again = () => connect(`http://127.0.0.1:${port}/h/srv1`, 'Shared Lab');
  await useSharedLab();
  breaks = /\/api\/launcher\//;
  await again();
  await says(SERVER, 'Try again');
  await expect(beside()).toHaveText('unavailable');
  breaks = null;
  await again();
  await expect(beside()).toHaveText('available');
  await overview();
  await expect(dialog().getByRole('region', {name: 'File types'})).toBeVisible();
  await closeHubs();
});

test('connecting again to the hub in use, from the recent list, checks it again', async () => {
  // with the Hubs view shut, so the check seen is the connect's own
  const again = async () => {
    const pill = page.locator('header.bar .pb-hub-pill');
    await pill.hover();
    await page.mouse.move(10, 400);
    await pill.hover();
    await page
      .getByRole('region', {name: 'Recently connected hubs'})
      .getByRole('button', {name: /Shared Lab/})
      .click();
  };
  await useSharedLab();
  await closeHubs();
  await page.keyboard.press('Alt+1');
  breaks = /\/api\/launcher\//;
  await again();
  await expect(top()).toContainText('unavailable');
  await expect(gate()).toContainText(SERVER);
  breaks = null;
  await again();
  await expect(page.locator('header.bar .pb-hub-pill')).toHaveClass(/status-available/); // and says nothing beside that
  await expect(top()).toHaveCount(0);
  await expect(gate()).toHaveCount(0);
});
