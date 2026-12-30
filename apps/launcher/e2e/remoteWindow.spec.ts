// A remote hub's window looks like a local one (electron/remote-preload.ts): no system title bar, the page given the
// window's keys and nothing else, the Launcher's strip for a page that draws none, this computer's theme and size, and
// a question before unsaved work is lost.

import {_electron as electron, expect, test, type ElectronApplication, type Page} from '@playwright/test';
import {execFileSync} from 'node:child_process';
import {once} from 'node:events';
import {writeFileSync} from 'node:fs';
import http from 'node:http';
import type {AddressInfo} from 'node:net';
import {join} from 'node:path';
import {closeLauncher, removeHome, tempHome} from './home.ts';

const here = new URL('.', import.meta.url).pathname;
const bin = process.env.PAPERBOAT_BIN || join(here, '../../../build/paperboat');
const home = tempHome('pb-remote-');
const env = {
  ...process.env,
  PAPERBOAT_BIN: bin,
  PAPERBOAT_HOME: home,
  PAPERBOAT_RUNTIME_DIR: join(home, 'run'),
  PAPERBOAT_BACKENDS: 'native',
};
const args = [join(here, '..'), ...(process.env.CI ? ['--no-sandbox', '--disable-gpu'] : [])];
const settings = (s: object) => writeFileSync(join(home, 'settings.json'), JSON.stringify(s));

test.describe.configure({mode: 'serial'});
let app: ElectronApplication;
let launcher: Page;
let server: http.Server;
let origin = '';

// as the apps lay a page out: the whole window's height, by percentages
const PAGE = (body: string) => `<!doctype html><title>Probe</title>
<style>html, body, main { height: 100%; margin: 0 }</style><main><textarea></textarea></main><script>${body}</script>`;
const PAGES: Record<string, string> = {
  '/h/srv1/bare/': PAGE(''),
  // the kit's WindowKeys on mount
  '/h/srv1/keys/': PAGE('window.stop = window.paperboatWindow.onMaximized(() => {})'),
  '/h/srv1/busy/': PAGE("addEventListener('beforeunload', e => e.preventDefault())"),
  // as the gateway's sign-in page fills the window
  '/h/srv2/auth/sign-in':
    '<!doctype html><title>Probe</title><style>body{margin:0;min-height:100vh;padding:16px;box-sizing:border-box}</style>',
};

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
const strip = (w: Page) => w.locator('paperboat-strip');
/** A key of the strip that closes its own window: the window can be gone while the click is still under way. */
async function closing(w: Page, name: string) {
  const closed = w.waitForEvent('close');
  await strip(w)
    .getByRole('button', {name})
    .click()
    .catch((e: unknown) => {
      if (!String(e).includes('has been closed')) throw e;
    });
  await closed;
}
const keys = (w: Page) =>
  strip(w)
    .locator('button')
    .evaluateAll(all => all.map(b => b.getAttribute('aria-label')));
const zoomOf = async (w: Page) => (await app.browserWindow(w)).evaluate(b => b.webContents.getZoomFactor());
const dark = (w: Page) => w.evaluate(() => matchMedia('(prefers-color-scheme: dark)').matches);
type Controls = {setZoom: (f: number) => void};
const setZoom = (w: Page, f: number) => w.evaluate(f => (window as unknown as {paperboatWindow: Controls}).paperboatWindow.setZoom(f), f);
const windowKeys = process.platform === 'darwin' ? [] : ['Minimize', 'Maximize', 'Close'];

test.beforeAll(async () => {
  settings({theme: 'dark', scale: 1.25});
  server = http.createServer((req, res) => {
    const html = PAGES[req.url ?? ''];
    if (req.url === '/h/srv1/gone/') return void res.destroy();
    res.writeHead(html ? 200 : 404, {'content-type': 'text/html'}).end(html ?? '');
  });
  server.listen(0, '127.0.0.1');
  await once(server, 'listening');
  origin = `http://127.0.0.1:${(server.address() as AddressInfo).port}`;
  // colorScheme: null, or Playwright shows every page light whatever the Launcher says
  app = await electron.launch({args, env, colorScheme: null});
  launcher = await app.firstWindow();
  await launcher.evaluate(
    url => (window as unknown as {paperboat: {hubRemoteSave: (i: {url: string}) => Promise<unknown>}}).paperboat.hubRemoteSave({url}),
    `${origin}/h/srv1`,
  );
});

test.afterAll(async () => {
  await closeLauncher(app);
  try {
    execFileSync(bin, ['daemon', 'stop'], {env, timeout: 15_000});
  } catch {}
  server.close();
  removeHome(home);
});

test("a remote hub's page is given its window's keys and nothing else", async () => {
  const w = await openWindow('/h/srv1/keys/');
  expect(
    await w.evaluate(() => {
      const g = window as unknown as Record<string, object | undefined>;
      return {
        window: Object.keys(g.paperboatWindow!),
        shell: typeof g.paperboatShell,
        cli: typeof g.paperboat,
        node: typeof g.require,
      };
    }),
  ).toEqual({
    // printPdf is safe for a page from another computer: it prints only the page that asks, and only for a person's press
    window: ['platform', 'minimize', 'toggleMaximize', 'close', 'setZoom', 'onMaximized', 'onLeave', 'unsaved', 'printPdf', 'showHubs'],
    shell: 'undefined',
    cli: 'undefined',
    node: 'undefined',
  });
  // a page with keys of its own gets no strip, until it gives them up
  await w.waitForTimeout(3000);
  await expect(strip(w)).toHaveCount(0);
  await w.evaluate(() => (window as unknown as {stop: () => void}).stop());
  await expect(strip(w)).toHaveCount(1);
  await w.close();
});

test("a page that draws no window keys gets the Launcher's, above it", async () => {
  const w = await openWindow('/h/srv1/bare/');
  await expect(strip(w)).toHaveCount(1);
  expect(await keys(w)).toEqual(windowKeys);
  expect(
    await w.evaluate(() => {
      const main = document.querySelector('main')!.getBoundingClientRect(),
        bar = document.querySelector('paperboat-strip')!.getBoundingClientRect();
      return {below: main.top - bar.bottom, past: Math.round(main.bottom - innerHeight)};
    }),
  ).toEqual({below: 0, past: 0});
  // keys that come late (an app's bar still loading) take the strip's place, and give the page back its height
  await w.evaluate(() =>
    (window as unknown as {paperboatWindow: {onMaximized: (f: () => void) => () => void}}).paperboatWindow.onMaximized(() => {}),
  );
  await expect(strip(w)).toHaveCount(0);
  expect(await w.evaluate(() => document.querySelector('main')!.getBoundingClientRect().top)).toBe(0);
  await w.reload();
  await expect(strip(w)).toHaveCount(1);
  if (process.platform === 'darwin') return void (await w.close());
  await closing(w, 'Close');
});

test('the sign-in page has Cancel beside the keys', async () => {
  const next = app.waitForEvent('window');
  await launcher.evaluate(url => {
    void (window as unknown as {paperboat: {hubRemoteSignIn: (u: string) => Promise<boolean>}}).paperboat.hubRemoteSignIn(url);
  }, `${origin}/h/srv2`);
  const w = await next;
  await expect(strip(w)).toHaveCount(1);
  expect(await keys(w)).toEqual(['Cancel', ...windowKeys]);
  // no scroll bar for the strip
  expect(await w.evaluate(() => document.scrollingElement!.scrollHeight - innerHeight)).toBeLessThanOrEqual(0);
  await closing(w, 'Cancel');
});

test("a page that fails to load still has the window's keys", async () => {
  const w = await openWindow('/h/srv1/bare/');
  await w.evaluate(() => void (location.href = '/h/srv1/gone/'));
  await expect.poll(() => w.url()).not.toContain('/bare/');
  await expect(strip(w)).toHaveCount(1);
  await w.close();
});

test("the window has this computer's theme and size, a size the page asks for over them", async () => {
  const w = await openWindow('/h/srv1/keys/');
  await expect.poll(() => zoomOf(w)).toBeCloseTo(1.25);
  expect(await dark(w)).toBe(true);
  await setZoom(w, 0.75); // chosen in the page's Settings
  await expect.poll(() => zoomOf(w)).toBeCloseTo(0.75);
  await setZoom(w, 1); // its Default
  await expect.poll(() => zoomOf(w)).toBeCloseTo(1.25);
  settings({theme: 'light', scale: 0.75});
  await expect.poll(() => zoomOf(w)).toBeCloseTo(0.75);
  await expect.poll(() => dark(w)).toBe(false);
  settings({});
  await expect.poll(() => zoomOf(w)).toBeCloseTo(1);
  await w.close();
});

test('closing a window with unsaved work asks', async () => {
  const w = await openWindow('/h/srv1/busy/');
  const answer = (n: number) =>
    app.evaluate(({dialog}, n) => {
      const g = globalThis as {asked?: string};
      dialog.showMessageBoxSync = ((_w: unknown, o: {message: string}) => ((g.asked = o.message), n)) as typeof dialog.showMessageBoxSync;
    }, n);
  const asked = () => app.evaluate(() => (globalThis as {asked?: string}).asked);
  const close = async () => (await app.browserWindow(w)).evaluate(b => b.close());
  await w.locator('textarea').click(); // Chromium asks only after the person has done something in the page
  await answer(0); // Keep open
  await close();
  await expect.poll(asked).toBe('Probe is still working');
  await w.waitForTimeout(500);
  expect(w.isClosed()).toBe(false);
  // a close that comes while it asks (the window manager's, a quit) is turned down: let through, Keep open lost the
  // window all the same (#711; only a real window manager's close, which no test here sends, shows the loss itself)
  await app.evaluate(({dialog}) => {
    const g = globalThis as {turnedDown?: boolean};
    dialog.showMessageBoxSync = ((b: Electron.BrowserWindow) => {
      b.once('close', e => (g.turnedDown = e.defaultPrevented));
      b.close();
      return 0;
    }) as unknown as typeof dialog.showMessageBoxSync;
  });
  await close();
  await expect.poll(() => app.evaluate(() => (globalThis as {turnedDown?: boolean}).turnedDown)).toBe(true);
  expect(w.isClosed()).toBe(false);
  await answer(1); // Close anyway: a close after the answer is not turned down
  const closed = w.waitForEvent('close');
  await close();
  await closed;
});
