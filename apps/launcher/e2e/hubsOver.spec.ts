// The Hubs window over an app's window (electron/hubs-over.ts): the Launcher draws it in a view of its own, only for
// the window's own app and right after a real click or key, with the window's hub active and chosen. What is chosen there
// takes that window to it, once its app says it may be left.

import {_electron as electron, expect, test, type ElectronApplication, type Page} from '@playwright/test';
import {execFileSync} from 'node:child_process';
import {once} from 'node:events';
import {chmodSync, mkdirSync, readFileSync, rmSync, writeFileSync} from 'node:fs';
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
  PAPERBOAT_DATA_DIR: join(home, 'data'),
  PAPERBOAT_BACKENDS: 'native',
  XDG_DATA_HOME: join(home, 'xdg'),
};
const args = [join(here, '..'), ...(process.env.CI ? ['--no-sandbox', '--disable-gpu'] : [])];
const cli = (...argv: string[]) => execFileSync(bin, argv, {env, timeout: 30_000}).toString();
// the CLI the Launcher runs: its `hub list` waits, or fails, while a file says so, `hub history` says what one holds, and the
// words of each `hub list` are kept
const heldCli = join(home, 'held-cli'),
  slowList = join(home, 'list-slow'),
  failList = join(home, 'list-fail'),
  history = join(home, 'history'),
  asked = join(home, 'list-asked');

test.describe.configure({mode: 'serial'});
let app: ElectronApplication;
let launcher: Page;
let server: http.Server;
let origin = '';
let folder = ''; // the hub Furuta Lab's
let bench = ''; // the hub Pendulum Bench's
let answers: Record<string, object> = {}; // what the shared hubs' server answers, by address
const answered: string[] = []; // the addresses it answered

// an app's page with the hub's key: what it says of itself is the folder it is on (a remote hub's page says none)
const PAGE = (on: string) => `<!doctype html><title>Probe</title>
<style>button{position:fixed;top:80px;left:20px;width:120px;height:40px}p{position:fixed;top:140px;left:20px}</style>
<button onclick="window.paperboatWindow.showHubs(${JSON.stringify(on).replace(/"/g, '&quot;')})">Hubs</button>
<p>${on || 'Start'}</p>
<span class="window-keys" style="position:fixed;top:13px;right:41px;width:106px;height:30px"></span>
<script>window.paperboatWindow?.onCloseHub?.(() => fetch('/close', {method: 'POST'}).then(() => location.reload()));</script>`;
const hub = (name: string) => (JSON.parse(cli('hub', 'new', name, '--in', join(home, 'hubs', name), '--json')) as {path: string}).path;
/** A demo app whose server serves the folder it is opened on (on none, its Start page): the page is that folder's. */
function demoApp() {
  const checkout = join(home, 'demo-src'),
    start = join(home, 'start');
  for (const d of [join(home, 'data'), join(checkout, 'bin'), start]) mkdirSync(d, {recursive: true});
  writeFileSync(join(start, 'index.html'), PAGE(''));
  writeFileSync(
    join(home, 'data', 'apps.toml'),
    '[[apps]]\nname = "demo"\nlabel = "Demo"\nrepo = "x/demo"\ndescription = "Demo app"\nruntimes = ["demo@1.0"]\nlaunch = "bin/serve"\nport = 27450\n' +
      // listed, and not installed
      '[[apps]]\nname = "bench"\nlabel = "Bench"\nrepo = "x/bench"\ndescription = "Bench app"\nruntimes = ["demo@1.0"]\nlaunch = "bin/serve"\nport = 27451\n',
  );
  // nothing is kept: one folder's server comes after another's on the same port
  writeFileSync(
    join(checkout, 'bin', 'serve'),
    `#!/usr/bin/env python3
import http.server, sys
start = ${JSON.stringify(start)}
args = sys.argv[1:]
if args[0] == '--port':
    args.insert(0, start)
on = args[0]
class Fresh(http.server.SimpleHTTPRequestHandler):
    def __init__(self, *a):
        super().__init__(*a, directory=on)
    def end_headers(self):
        self.send_header('Cache-Control', 'no-store')
        super().end_headers()
    def do_POST(self):  # its own Close hub: the same server, on no folder
        global on
        on = start
        self.send_response(204)
        self.end_headers()
http.server.ThreadingHTTPServer(('127.0.0.1', int(args[2])), Fresh).serve_forever()
`,
  );
  chmodSync(join(checkout, 'bin', 'serve'), 0o755);
  cli('app', 'install', 'demo', '--from', checkout);
}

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
// a click that closes the view may still be under way when the view's page is gone
const viewGone = (e: unknown) => {
  if (!String(e).includes('has been closed')) throw e;
};
// Escape closes the view as the key goes down: there is no page left for it to come up in
const pressEscape = (page: Page) => page.keyboard.down('Escape').catch(viewGone);
const chosen = () =>
  launcher.evaluate(
    async () => (await (window as unknown as {paperboat: {hubStateGet: () => Promise<{active: unknown}>}}).paperboat.hubStateGet()).active,
  );

test.beforeAll(async () => {
  folder = hub('Furuta Lab');
  bench = hub('Pendulum Bench');
  for (const on of [folder, bench]) writeFileSync(join(on, 'index.html'), PAGE(on));
  demoApp();
  // what the gateway answers for a shared hub's health and overview, and the pages of a hub and of an app's own server
  const shared = (id: string, apps: object[]) => ({
    [`/h/${id}/api/launcher/health`]: {ok: true},
    [`/h/${id}/api/launcher/overview`]: {
      holds: {notes: 2, runs: 0, models: 1, files: 3, bytes: 65},
      fileTypes: {notes: 2, models: 1, runs: 0, media: 0, others: 0},
      recent: [],
    },
    [`/h/${id}/api/launcher/apps`]: {apps},
  });
  const person = (id: string, name: string, role: string) => ({id, name, color: 1, role, may: 'edit', here: [], seen: '', via: 'app'});
  answers = {
    ...shared('srv1', [{name: 'demo', label: 'Demo', launchUrl: '/h/srv1/demo/'}]),
    ...shared('srv2', [{name: 'demo', label: 'Demo'}]), // it has the app, and does not serve it
    '/h/srv1/auth/people': {me: 'p2', people: [person('p1', 'Ada', 'host'), person('p2', 'Tom', 'guest')]},
  };
  server = http.createServer((req, res) => {
    const json = answers[req.url ?? ''];
    if (json) {
      answered.push(req.url!);
      return void res.writeHead(200, {'content-type': 'application/json'}).end(JSON.stringify(json));
    }
    // a remote hub's page says no folder of this computer
    res.writeHead(200, {'content-type': 'text/html'}).end(PAGE(req.url?.startsWith('/h/') ? '' : folder));
  });
  server.listen(0, '127.0.0.1');
  await once(server, 'listening');
  origin = `http://127.0.0.1:${(server.address() as AddressInfo).port}`;
  writeFileSync(
    heldCli,
    `#!/bin/sh\n[ "$1_$2" = hub_history ] && [ -e '${history}' ] && exec cat '${history}'\nif [ "$1_$2" = hub_list ]; then\n  echo "$*" >> '${asked}'\n  n=0; while [ -e '${slowList}' ] && [ $n -lt 600 ]; do sleep 0.1; n=$((n+1)); done\n  [ -e '${failList}' ] && { echo 'the disk does not answer' >&2; exit 1; }\nfi\nexec '${bin}' "$@"\n`,
  );
  chmodSync(heldCli, 0o755);
  app = await electron.launch({args, env: {...env, PAPERBOAT_BIN: heldCli}});
  launcher = await app.firstWindow();
  for (const [id, name] of [
    ['srv1', 'Pump Study'],
    ['srv2', 'Shaker Table'],
  ])
    await launcher.evaluate(
      hub =>
        (window as unknown as {paperboat: {hubRemoteSave: (i: {url: string; name: string}) => Promise<unknown>}}).paperboat.hubRemoteSave(
          hub,
        ),
      {url: `${origin}/h/${id}`, name: name!},
    );
});

test.afterAll(async () => {
  for (const f of [slowList, failList]) rmSync(f, {force: true});
  await closeLauncher(app);
  for (const argv of [
    ['app', 'stop', 'demo'],
    ['daemon', 'stop'],
  ])
    try {
      execFileSync(bin, argv, {env, timeout: 15_000});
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
  await expect.poll(() => views(w)).toBe(before + 1); // over the window once it has drawn
  await expect(page.locator('.detail-name')).toHaveText('Pump Study');
  await expect(page.locator('.detail-name-row [role="status"]')).toHaveText('active');
  await expect(page.locator('[aria-label="Server"]')).toContainText('active');
  // as in the Launcher's own window: who is in a hub on a server
  await expect(page.getByRole('tab', {name: /^People/})).toHaveAttribute('aria-selected', 'true');
  await expect(page.getByRole('list', {name: 'People'}).getByRole('listitem')).toContainText(['Ada', 'Tom you']);
  await expect(page.getByRole('button', {name: 'Reveal folder'})).toHaveCount(0);
  await expect(page.getByRole('button', {name: 'Use this hub'})).toHaveCount(0);
  expect(await chosen()).toEqual({kind: 'none'});
  // the list shows every hub of this computer and the saved ones; the page under it was given none of them
  await expect(page.locator('[aria-label="This computer"]')).toContainText('Furuta Lab');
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
  writeFileSync(history, JSON.stringify([{id: 'v1', time: '2026-12-13T02:15:00Z', what: 'Saved', author: 'robin'}]));
  const w = await openWindow('/probe');
  await click(w);
  const page = await opened();
  await expect(page.locator('.detail-name')).toHaveText('Furuta Lab');
  await expect(page.locator('.detail-name-row [role="status"]')).toHaveText('active');
  await expect(page.locator('dl.facts2')).toContainText('1 version · kept');
  rmSync(history);
  expect(await chosen()).toEqual({kind: 'none'});
  if (process.platform !== 'darwin') {
    await keysFromRight(page).toBe(41);
    const closed = w.waitForEvent('close');
    // pressed as a person presses, down and then up: the view is to be there for both
    await page.locator('.window-keys button[aria-label="Close"]').click({delay: 200}).catch(viewGone); // the view goes with its window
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

// ── what is chosen there takes the window to it ──

type Asked = {paperboatWindow: {onLeave: (ask: (go: () => void) => void) => void}; asked?: number; go?: () => void};
/** A window of the demo app on a hub, as the Launcher opens one: its call waits until the server of a window just closed
 *  has stopped, where the command line would hand back that server's address. */
const openHub = async (on: string, name: string) => {
  type Call = (argv: string[], json: boolean, line: () => void) => Promise<{value: {url: string}; error?: string}>;
  const {value, error} = await launcher.evaluate(
    argv => (window as unknown as {paperboat: {call: Call}}).paperboat.call(argv, true, () => {}),
    ['app', 'open', 'demo', on, '--no-open'],
  );
  expect(error).toBeUndefined();
  const next = app.waitForEvent('window');
  await launcher.evaluate(
    ([u, t]) => (window as unknown as {paperboat: {openWindow: (u: string, t: string) => void}}).paperboat.openWindow(u!, t!),
    [value.url, `Demo · ${name}`],
  );
  const w = await next;
  await w.waitForLoadState('load');
  return w;
};
const row = (page: Page, list: 'Local' | 'Remote', name: string) =>
  page.locator(`[aria-label="${list === 'Local' ? 'This computer' : 'Server'}"] [data-item]`, {hasText: name});
const use = async (w: Page, list: 'Local' | 'Remote', name: string) => {
  await click(w);
  const page = await opened();
  await row(page, list, name).click();
  await page.getByRole('button', {name: 'Use this hub'}).click().catch(viewGone);
};
const shell = (w: Page) => w.evaluate(() => typeof (window as unknown as {paperboatShell?: unknown}).paperboatShell);
/** The window opened since `before` whose page is at such an address. Not by the 'window' event's filter: the event can
 *  come before the new window's page has its address, and none follows. */
const openedSince = async (before: Page[], at: (url: string) => boolean) => {
  const find = () => app.windows().find(w => !before.includes(w) && at(w.url()));
  await expect.poll(() => !!find(), {timeout: 30_000}).toBe(true);
  return find()!;
};

test('a window goes to the hub chosen only once its app says it may be left, and the Launcher keeps its own', async () => {
  const w = await openHub(folder, 'Furuta Lab');
  await w.evaluate(() => {
    const o = window as unknown as Asked;
    o.asked = 0;
    o.paperboatWindow.onLeave(go => {
      o.asked!++;
      o.go = go;
    });
  });
  await use(w, 'Local', 'Pendulum Bench');
  await gone(); // the app's question is not to lie under the view
  await expect.poll(() => w.evaluate(() => (window as unknown as Asked).asked)).toBe(1);
  await settle(w);
  await expect(w.locator('p')).toHaveText(folder);
  await w.evaluate(() => (window as unknown as Asked).go!());
  await expect(w.locator('p')).toHaveText(bench); // the same window, the same app
  expect(await chosen()).toEqual({kind: 'none'});
  await w.close();
});

test("Close hub on a folder of this computer is the app's own: its page is asked, and the window stays", async () => {
  const w = await openHub(folder, 'Furuta Lab');
  const url = w.url();
  await click(w);
  await (await opened()).getByRole('button', {name: 'Close hub'}).click().catch(viewGone); // nothing to ask the CLI: it goes at once
  await gone();
  await expect(w.locator('p')).toHaveText('Start');
  expect(w.url()).toBe(url);
  // the CLI still counts that server as the folder's: choosing the hub again starts it there again
  await use(w, 'Local', 'Furuta Lab');
  await expect(w.locator('p')).toHaveText(folder);
  // and so it does after another hub in between
  await click(w);
  await (await opened()).getByRole('button', {name: 'Close hub'}).click().catch(viewGone);
  await expect(w.locator('p')).toHaveText('Start');
  await use(w, 'Local', 'Pendulum Bench');
  await expect(w.locator('p')).toHaveText(bench);
  await use(w, 'Local', 'Furuta Lab');
  await expect(w.locator('p')).toHaveText(folder);
  await w.close();
});

test('a double click or Enter on a row is its "Use this hub"', async () => {
  const w = await openHub(bench, 'Pendulum Bench');
  await click(w);
  await row(await opened(), 'Local', 'Furuta Lab').dblclick();
  await gone();
  await expect(w.locator('p')).toHaveText(folder);
  await click(w);
  const page = await opened();
  await row(page, 'Local', 'Pendulum Bench').focus();
  await page.keyboard.down('Enter').catch(viewGone); // as above: the view goes
  await gone();
  await expect(w.locator('p')).toHaveText(bench);
  await w.close();
});

test("to a remote hub and back from one: a new window takes the old one's place, with that page's door only", async () => {
  const w = await openHub(folder, 'Furuta Lab');
  expect(await shell(w)).toBe('object');
  let before = app.windows();
  const left = w.waitForEvent('close');
  await use(w, 'Remote', 'Pump Study');
  const remote = await openedSince(before, url => url.includes('/h/srv1/'));
  await left;
  expect(remote.url()).toBe(`${origin}/h/srv1/demo/`);
  await remote.waitForLoadState('load');
  expect(await shell(remote)).toBe('undefined');
  // Close hub, with the app not running here: its Start page
  cli('app', 'stop', 'demo');
  before = app.windows();
  const closed = remote.waitForEvent('close');
  await click(remote);
  await (await opened()).getByRole('button', {name: 'Close hub'}).click().catch(viewGone);
  const start = await openedSince(before, url => url.startsWith('http') && !url.includes('/h/srv1/'));
  await closed;
  await expect(start.locator('p')).toHaveText('Start');
  expect(await shell(start)).toBe('object');
  await start.close();
});

test("every list of hubs the Launcher asks for reads no hub's files", async () => {
  const w = await openHub(bench, 'Pendulum Bench');
  rmSync(asked, {force: true});
  await use(w, 'Local', 'Furuta Lab');
  await expect(w.locator('p')).toHaveText(folder);
  const lists = readFileSync(asked, 'utf8').trim().split('\n');
  expect(lists.length).toBeGreaterThanOrEqual(3); // the view's, and the switch's two
  for (const line of lists) expect(line).toContain('--no-counts');
  await w.close();
});

test('an app this computer lacks is installed first: no "Use this hub", and nothing closes', async () => {
  const w = await openWindow('/h/srv1/bench/');
  await click(w);
  const page = await opened();
  await row(page, 'Local', 'Furuta Lab').click();
  await expect(page.getByRole('button', {name: 'Install Bench'})).toBeVisible();
  await expect(page.getByRole('button', {name: 'Use this hub'})).toHaveCount(0);
  await row(page, 'Local', 'Furuta Lab').dblclick();
  await settle(w);
  expect(over()).toBeDefined();
  await pressEscape(page);
  await gone();
  await w.close();
});

test('a name no app list has, as a remote page can make one up: not installed, no key to install it, the name not said', async () => {
  const w = await openWindow('/h/srv1/Sign-in-again/');
  await click(w);
  const page = await opened();
  await row(page, 'Local', 'Furuta Lab').click();
  await expect(page.getByText('this app is not installed on this computer')).toBeVisible();
  await expect(page.getByRole('button', {name: 'Use this hub'})).toBeDisabled();
  await expect(page.getByRole('button', {name: /^Install/})).toHaveCount(0);
  await expect(page.locator('body')).not.toContainText('Sign-in-again');
  await row(page, 'Local', 'Furuta Lab').dblclick();
  await settle(w);
  expect(over()).toBeDefined();
  await pressEscape(page);
  await gone();
  await w.close();
});

test('a slow "hub list": the dialog is drawn at once and Escape closes it; the window\'s hub is marked when it answers', async () => {
  const w = await openHub(folder, 'Furuta Lab');
  writeFileSync(slowList, '');
  await click(w);
  let page = await opened();
  await expect(page.getByText('reading the hubs')).toBeVisible();
  await expect(page.locator('[aria-label="Server"]')).toContainText('Pump Study');
  await expect(page.locator('.detail-name')).toHaveCount(0); // none is shown as chosen meanwhile
  await pressEscape(page);
  await gone();
  await click(w);
  page = await opened();
  await expect(page.getByText('reading the hubs')).toBeVisible();
  rmSync(slowList);
  await expect(page.locator('.detail-name')).toHaveText('Furuta Lab');
  await expect(page.locator('.detail-name-row [role="status"]')).toHaveText('active');
  await expect(page.getByText('reading the hubs')).toHaveCount(0);
  await pressEscape(page);
  await gone();
  await w.close();
});

test("a remote hub pressed as this computer's hubs come in above it is the one chosen, though its row moves", async () => {
  const w = await openHub(folder, 'Furuta Lab');
  writeFileSync(slowList, '');
  await click(w);
  const page = await opened();
  await row(page, 'Remote', 'Shaker Table').hover();
  await page.mouse.down();
  rmSync(slowList);
  await expect(row(page, 'Local', 'Furuta Lab')).toBeVisible();
  await page.mouse.up();
  await expect(page.locator('.detail-name')).toHaveText('Shaker Table');
  await pressEscape(page);
  await gone();
  await w.close();
});

test('a failing "hub list" is said in the dialog: the remote hubs are still there, and Escape closes it', async () => {
  const w = await openHub(folder, 'Furuta Lab');
  writeFileSync(failList, '');
  await click(w);
  const page = await opened();
  await expect(page.getByText("Couldn't read the hubs: the disk does not answer")).toBeVisible();
  await row(page, 'Remote', 'Pump Study').click();
  await expect(page.getByRole('button', {name: 'Use this hub'})).toBeEnabled();
  await pressEscape(page);
  await gone();
  rmSync(failList);
  await w.close();
});

test('a page of the view that cannot load leaves nothing over the window, and the next click opens it', async () => {
  const w = await openHub(folder, 'Furuta Lab');
  const before = await views(w);
  await app.evaluate(({app, session}) => {
    session.defaultSession.webRequest.onBeforeRequest((d, done) => done({cancel: d.url.includes('over=')}));
    app.once('web-contents-created', (_e, page) => page.once('destroyed', () => ((globalThis as {viewGone?: boolean}).viewGone = true)));
  });
  await click(w);
  // until the view that failed is gone, a click is still that view's, and opens no other
  await expect.poll(() => app.evaluate(() => (globalThis as {viewGone?: boolean}).viewGone)).toBe(true);
  expect(await views(w)).toBe(before);
  expect(over()).toBeUndefined();
  await app.evaluate(({session}) => session.defaultSession.webRequest.onBeforeRequest(null));
  await click(w);
  await opened();
  await expect.poll(() => views(w)).toBe(before + 1);
  await w.close();
});

test('a shared hub that does not serve the app says so, its key greyed', async () => {
  const w = await openHub(folder, 'Furuta Lab');
  await click(w);
  const page = await opened();
  await row(page, 'Remote', 'Shaker Table').click();
  await expect(page.locator('.detail-name')).toHaveText('Shaker Table');
  await expect(page.getByText("Demo isn't shared on this hub")).toBeVisible();
  await expect(page.getByRole('button', {name: 'Use this hub'})).toBeDisabled();
  await row(page, 'Remote', 'Pump Study').click();
  await expect(page.getByRole('button', {name: 'Use this hub'})).toBeEnabled();
  await pressEscape(page);
  await gone();
  await w.close();
});

test('a shared hub whose server could not read its apps is not said to lack this one', async () => {
  const list = '/h/srv2/api/launcher/apps';
  const was = answers[list]!;
  answers[list] = {apps: []}; // a server up to 0.15 answers this when its `app list` fails
  const w = await openHub(folder, 'Furuta Lab');
  await click(w);
  const page = await opened();
  answered.length = 0;
  await row(page, 'Remote', 'Shaker Table').click();
  await expect.poll(() => answered.includes(list)).toBe(true);
  await settle(page); // the answer changes nothing in the window: there is nothing to wait for
  await expect(page.getByRole('button', {name: 'Use this hub'})).toBeEnabled();
  await expect(page.getByText("Demo isn't shared on this hub")).toHaveCount(0);
  answers[list] = was;
  await pressEscape(page);
  await gone();
  await w.close();
});

test("the window's hub moved: the window reopens on the new folder", async () => {
  const to = join(home, 'moved');
  mkdirSync(to);
  await app.evaluate(({dialog}, dir) => {
    dialog.showOpenDialog = (async () => ({canceled: false, filePaths: [dir]})) as unknown as typeof dialog.showOpenDialog;
  }, to);
  const w = await openHub(bench, 'Pendulum Bench');
  const was = w.url();
  await click(w);
  const page = await opened();
  await page.getByRole('tab', {name: 'Settings'}).click();
  await page.getByRole('button', {name: 'Move…'}).click();
  await gone();
  await expect.poll(() => w.url()).not.toBe(was);
  const sessions = JSON.parse(cli('session', 'list', '--json')) as {project: string; url: string}[];
  expect(sessions.find(x => w.url().startsWith(x.url))?.project).toBe(join(to, 'Pendulum Bench'));
  await w.close();
});

test("the window's hub taken off the list: the window stays on its files, and the view says so", async () => {
  const w = await openHub(folder, 'Furuta Lab');
  const was = w.url();
  await click(w);
  const page = await opened();
  await page.getByRole('tab', {name: 'Settings'}).click();
  await page.getByRole('button', {name: 'Remove from the list'}).click();
  // the dialog comes once the command line has said what goes: by its name, never the last one there is
  await page
    .getByRole('dialog', {name: /off the list/})
    .getByRole('button', {name: 'Remove from the list'})
    .click();
  await expect(page.getByText('Furuta Lab is off the list; its files stay in')).toBeVisible();
  expect(w.url()).toBe(was);
  await pressEscape(page);
  await gone();
  await w.close();
});
