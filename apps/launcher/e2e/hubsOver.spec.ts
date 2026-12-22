// The Hubs window over an app's window (electron/hubs-over.ts): the Launcher draws it in a view of its own, only for
// the window's own app and right after a real click or key, with the window's hub active and chosen.

import {_electron as electron, expect, test, type ElectronApplication, type Page} from '@playwright/test';
import {execFileSync} from 'node:child_process';
import {once} from 'node:events';
import http from 'node:http';
import type {AddressInfo} from 'node:net';
import {join} from 'node:path';
import {closeLauncher, removeHome, tempHome} from './home.ts';

const here = new URL('.', import.meta.url).pathname;
const bin = process.env.PAPERBOAT_BIN || join(here, '../../../build/paperboat');
const home = tempHome('pb-over-');
const env = {
  ...process.env,
  PAPERBOAT_BIN: bin,
  PAPERBOAT_HOME: home,
  PAPERBOAT_RUNTIME_DIR: join(home, 'run'),
  PAPERBOAT_BACKENDS: 'native',
};
const args = [join(here, '..'), ...(process.env.CI ? ['--no-sandbox', '--disable-gpu'] : [])];
const cli = (...argv: string[]) => execFileSync(bin, argv, {env, timeout: 30_000}).toString();

test.describe.configure({mode: 'serial'});
let app: ElectronApplication;
let launcher: Page;
let server: http.Server;
let origin = '';
let folder = ''; // the hub Furuta Lab's

// an app's page with the hub's key: what it says of itself is the folder it is on (a remote hub's page says none)
const PAGE = () => `<!doctype html><title>Probe</title>
<style>button{position:fixed;top:80px;left:20px;width:120px;height:40px}</style>
<button onclick="window.paperboatWindow.showHubs(${JSON.stringify(folder).replace(/"/g, '&quot;')})">Hubs</button>
<span class="window-keys" style="position:fixed;top:13px;right:41px;width:106px;height:30px"></span>`;

const openWindow = async (path: string) => {
  const next = app.waitForEvent('window');
  await launcher.evaluate(
    u => (window as unknown as {paperboat: {openWindow: (u: string, t: string) => void}}).paperboat.openWindow(u, 'Probe'),
    origin + path,
  );
  const w = await next;
  await w.waitForLoadState('load');
  return w;
};
/** The views over a window, the page's own not counted. */
const views = async (w: Page) => (await app.browserWindow(w)).evaluate(b => b.contentView.children.length);
const over = () => app.windows().find(p => p.url().includes('over='));
const opened = async () => {
  await expect.poll(() => !!over()).toBe(true);
  const page = over()!;
  await page.locator('.hubs-dialog').waitFor();
  return page;
};
const gone = () => expect.poll(() => !!over()).toBe(false);
/** How far from the right edge the view draws the window's keys: where the page under it has its own. */
const keysFromRight = (page: Page) =>
  expect.poll(() => page.evaluate(() => innerWidth - (document.querySelector('.window-keys')?.getBoundingClientRect().right ?? 0)));
const ask = (w: Page) =>
  w.evaluate(() => (window as unknown as {paperboatWindow: {showHubs: (f?: string) => void}}).paperboatWindow.showHubs());
// the mouse as a person uses it
const click = (w: Page) => w.mouse.click(60, 100);
const settle = (w: Page) => w.waitForTimeout(700);
// Escape closes the view as the key goes down: there is no page left for it to come up in
const pressEscape = (page: Page) => page.keyboard.down('Escape');
const chosen = () =>
  launcher.evaluate(
    async () => (await (window as unknown as {paperboat: {hubStateGet: () => Promise<{active: unknown}>}}).paperboat.hubStateGet()).active,
  );

test.beforeAll(async () => {
  folder = (JSON.parse(cli('hub', 'new', 'Furuta Lab', '--in', join(home, 'hubs'), '--json')) as {path: string}).path;
  // what the gateway answers for a shared hub's health and overview, and the pages of a hub and of an app's own server
  const answers: Record<string, object> = {
    '/h/srv1/api/launcher/health': {ok: true},
    '/h/srv1/api/launcher/overview': {
      holds: {notes: 2, runs: 0, models: 1, files: 3, bytes: 65},
      fileTypes: {notes: 2, models: 1, runs: 0, media: 0, others: 0},
      recent: [],
    },
  };
  server = http.createServer((req, res) => {
    const json = answers[req.url ?? ''];
    if (json) return void res.writeHead(200, {'content-type': 'application/json'}).end(JSON.stringify(json));
    res.writeHead(200, {'content-type': 'text/html'}).end(PAGE());
  });
  server.listen(0, '127.0.0.1');
  await once(server, 'listening');
  origin = `http://127.0.0.1:${(server.address() as AddressInfo).port}`;
  app = await electron.launch({args, env});
  launcher = await app.firstWindow();
  await launcher.evaluate(
    url =>
      (window as unknown as {paperboat: {hubRemoteSave: (i: {url: string; name: string}) => Promise<unknown>}}).paperboat.hubRemoteSave({
        url,
        name: 'Pump Study',
      }),
    `${origin}/h/srv1`,
  );
});

test.afterAll(async () => {
  await closeLauncher(app);
  try {
    execFileSync(bin, ['daemon', 'stop'], {env, timeout: 15_000});
  } catch {}
  server?.close();
  removeHome(home);
});

test('a page that asks with no click or key opens nothing', async () => {
  for (const path of ['/h/srv1/app/', '/probe']) {
    const w = await openWindow(path);
    const before = await views(w);
    await ask(w);
    await settle(w);
    expect(await views(w)).toBe(before);
    expect(over()).toBeUndefined();
    await w.close();
  }
});

test("a page that is not the window's own app opens nothing: the sign-in page", async () => {
  const w = await openWindow('/h/srv1/auth/sign-in');
  const before = await views(w);
  await click(w);
  await settle(w);
  expect(await views(w)).toBe(before);
  expect(over()).toBeUndefined();
  await w.close();
});

test("a remote hub's window: its hub is active and chosen, the Launcher's chosen hub stays, Esc goes back", async () => {
  const w = await openWindow('/h/srv1/app/');
  const before = await views(w);
  await click(w);
  const page = await opened();
  expect(await views(w)).toBe(before + 1);
  await expect(page.locator('.detail-name')).toHaveText('Pump Study');
  await expect(page.locator('.detail-name-row [role="status"]')).toHaveText('active');
  await expect(page.locator('[aria-label="Remote hubs"]')).toContainText('active');
  await expect(page.getByRole('button', {name: 'Open in file explorer'})).toHaveCount(0);
  await expect(page.getByRole('button', {name: 'Use this hub'})).toHaveCount(0);
  expect(await chosen()).toEqual({kind: 'none'});
  // the list shows every hub of this computer and the saved ones; the page under it was given none of them
  await expect(page.locator('[aria-label="Local hubs"]')).toContainText('Furuta Lab');
  expect(await w.evaluate(() => document.body.innerText)).not.toContain('Furuta');
  // it floats over the window: the view's page paints no ground of its own, only the dialog and its scrim
  const ground = () =>
    [document.documentElement, document.body, document.getElementById('root')!].map(e => getComputedStyle(e).backgroundColor);
  expect(await page.evaluate(ground)).toEqual(Array(3).fill('rgba(0, 0, 0, 0)'));
  if (process.platform !== 'darwin') await keysFromRight(page).toBe(41); // macOS draws none
  await pressEscape(page);
  await gone();
  expect(await views(w)).toBe(before);
  await w.close();
});

test("a local app window's: the hub in the folder its page says, and the window's keys work over it", async () => {
  const w = await openWindow('/probe');
  await click(w);
  const page = await opened();
  await expect(page.locator('.detail-name')).toHaveText('Furuta Lab');
  await expect(page.locator('.detail-name-row [role="status"]')).toHaveText('active');
  expect(await chosen()).toEqual({kind: 'none'});
  if (process.platform !== 'darwin') {
    await keysFromRight(page).toBe(41);
    const closed = w.waitForEvent('close');
    // pressed as a person presses, down and then up: the view is to be there for both
    await page
      .locator('.window-keys button[aria-label="Close"]')
      .click({delay: 200})
      .catch(() => {}); // the view goes with its window
    await closed;
    await gone();
  }
});

test("an app's Start page, on no folder, opens it too: no hub is the window's", async () => {
  const w = await openWindow('/probe');
  await w.evaluate(() => (window as unknown as {paperboatWindow: {showHubs: () => void}}).paperboatWindow.showHubs()); // no click: nothing
  await settle(w);
  expect(over()).toBeUndefined();
  // the key of a Start page says no folder
  await w.evaluate(() => document.querySelector('button')!.setAttribute('onclick', 'window.paperboatWindow.showHubs()'));
  await click(w);
  const page = await opened();
  await expect(page.locator('.detail-name')).toHaveText('Furuta Lab');
  await expect(page.locator('.detail-name-row [role="status"]')).toHaveCount(0);
  await expect(page.getByRole('button', {name: 'Close hub'})).toHaveCount(0);
  await pressEscape(page);
  await gone();
  await w.close();
});
