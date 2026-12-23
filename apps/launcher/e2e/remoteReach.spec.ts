// What a remote hub's window reaches from this computer (electron/main.ts): the browser only right after a real click
// or key, no other hub, and nothing on this computer but its own hub.

import {_electron as electron, expect, test, type ElectronApplication, type Page} from '@playwright/test';
import type {BrowserWindow} from 'electron';
import {execFileSync} from 'node:child_process';
import {once} from 'node:events';
import {readFileSync} from 'node:fs';
import http from 'node:http';
import type {AddressInfo} from 'node:net';
import {join} from 'node:path';
import {closeLauncher, removeHome, tempHome} from './home.ts';

const here = new URL('.', import.meta.url).pathname;
const bin = process.env.PAPERBOAT_BIN || join(here, '../../../build/paperboat');
const home = tempHome('pb-reach-');
const env = {
  ...process.env,
  PAPERBOAT_BIN: bin,
  PAPERBOAT_HOME: home,
  PAPERBOAT_RUNTIME_DIR: join(home, 'run'),
  PAPERBOAT_BACKENDS: 'native',
};
const args = [join(here, '..'), ...(process.env.CI ? ['--no-sandbox', '--disable-gpu'] : [])];

test.describe.configure({mode: 'serial'});
let app: ElectronApplication;
let launcher: Page;
let w: Page; // a window of the hub srv1
let hub: http.Server;
let other: http.Server; // another service on this computer
let origin = '';
let elsewhere = '';
const asked: string[] = []; // what reached the other service

// the textarea where a click finds it, under the Launcher's strip too
const PAGE =
  '<!doctype html><title>Probe</title><style>textarea{position:fixed;top:80px;left:20px;width:200px;height:100px}</style><textarea></textarea>';

const listen = async (s: http.Server) => {
  s.listen(0, '127.0.0.1');
  await once(s, 'listening');
  return `http://127.0.0.1:${(s.address() as AddressInfo).port}`;
};
const openWindow = async (path: string) => {
  const next = app.waitForEvent('window');
  await launcher.evaluate(
    u => (window as unknown as {paperboat: {openWindow: (u: string, t: string) => void}}).paperboat.openWindow(u, 'Probe'),
    origin + path,
  );
  const opened = await next;
  await opened.waitForLoadState('load');
  return opened;
};
/** What has been sent to the browser or the mail program. */
const left = () => app.evaluate(() => (globalThis as unknown as {left: string[]}).left);
const forget = () => app.evaluate(() => void (globalThis as unknown as {left: string[]}).left.splice(0));
const open = (url: string) => w.evaluate(u => void window.open(u), url);
const go = (url: string) => w.evaluate(u => void (location.href = u), url);
// the mouse and the keys as a person uses them: a locator's click waits for the navigation the Launcher cancelled
const click = () => w.mouse.click(60, 120);
const settle = () => w.waitForTimeout(700);

test.beforeAll(async () => {
  hub = http.createServer((req, res) => {
    if (req.url === '/h/srv1/hop') return void res.writeHead(303, {location: '/h/srv2/app/'}).end();
    res.writeHead(200, {'content-type': 'text/html'}).end(PAGE);
  });
  origin = await listen(hub);
  other = http.createServer((req, res) => {
    asked.push(req.url!);
    res.writeHead(200, {'content-type': 'text/html', 'access-control-allow-origin': '*'}).end(PAGE);
  });
  other.on('upgrade', (req, socket) => {
    asked.push(req.url!);
    socket.destroy();
  });
  elsewhere = await listen(other);
  app = await electron.launch({args, env});
  launcher = await app.firstWindow();
  // no browser is started by a test: what would be is written down
  await app.evaluate(({shell}) => {
    const g = globalThis as unknown as {left: string[]};
    g.left = [];
    shell.openExternal = async url => void g.left.push(url);
  });
  for (const id of ['srv1', 'srv2'])
    await launcher.evaluate(
      url => (window as unknown as {paperboat: {hubRemoteSave: (i: {url: string}) => Promise<unknown>}}).paperboat.hubRemoteSave({url}),
      `${origin}/h/${id}`,
    );
  w = await openWindow('/h/srv1/app/');
});

test.afterAll(async () => {
  await closeLauncher(app);
  try {
    execFileSync(bin, ['daemon', 'stop'], {env, timeout: 15_000});
  } catch {}
  hub?.close();
  other?.close();
  removeHome(home);
});

test('a page sends a link to the browser only right after a real click or key, one for each', async () => {
  await open('https://example.org/alone');
  await go('https://example.org/alone-too');
  await settle();
  expect(await left()).toEqual([]);
  expect(w.url()).toBe(`${origin}/h/srv1/app/`);

  await click();
  await w.evaluate(() => void (window.open('https://example.org/clicked'), window.open('https://example.org/second')));
  await expect.poll(left).toEqual(['https://example.org/clicked']);
  await forget();
  await w.keyboard.press('a');
  await go('https://example.org/typed');
  await expect.poll(left).toEqual(['https://example.org/typed']);
  await forget();

  await click();
  await w.waitForTimeout(5500); // a click is good for as long as a browser counts it
  await open('https://example.org/late');
  await settle();
  expect(await left()).toEqual([]);
});

test("a window stays on its own hub: another hub of the same server is the browser's", async () => {
  const count = app.windows().length;
  await open('/h/srv2/app/');
  await go('/h/srv2/app/');
  await settle();
  await go('/h/srv1/hop'); // the server sends it to the other hub
  await settle();
  expect(app.windows()).toHaveLength(count);
  expect(w.url()).toBe(`${origin}/h/srv1/app/`);
  expect(await left()).toEqual([]);

  await click();
  await go('/h/srv2/app/');
  await expect.poll(left).toEqual([`${origin}/h/srv2/app/`]);
  expect(w.url()).toBe(`${origin}/h/srv1/app/`);
  await forget();

  // its own hub's pages: a window, and a page
  const next = app.waitForEvent('window');
  await open('/h/srv1/other/');
  await (await next).close();
  await go('/h/srv1/moved/');
  await expect.poll(() => w.url()).toBe(`${origin}/h/srv1/moved/`);
  expect(await left()).toEqual([]);
});

test('a page reaches nothing else on this computer', async () => {
  const tried = await w.evaluate(async url => {
    const load = (el: HTMLImageElement | HTMLIFrameElement, src: string) =>
      new Promise<void>(done => {
        el.onload = el.onerror = () => done();
        setTimeout(done, 2000);
        el.src = src;
        document.body.append(el);
      });
    const socket = new Promise<void>(done => {
      const s = new WebSocket(`${url.replace('http', 'ws')}/socket`);
      s.onopen = s.onerror = () => done();
    });
    const out = {
      fetch: await fetch(`${url}/fetch`).then(
        () => 'got',
        () => 'refused',
      ),
      name: await fetch(`${url.replace('127.0.0.1', 'localhost')}/name`, {mode: 'no-cors'}).then(
        () => 'got',
        () => 'refused',
      ),
      own: await fetch('/h/srv1/own').then(r => (r.ok ? 'got' : 'refused')),
    };
    await Promise.all([socket, load(new Image(), `${url}/image`), load(document.createElement('iframe'), `${url}/frame`)]);
    return out;
  }, elsewhere);
  await settle();
  expect(tried).toEqual({fetch: 'refused', name: 'refused', own: 'got'});
  expect(asked).toEqual([]);
});

test('what a page holds itself still works: a picture written in the address, a file it makes to save', async () => {
  // on the window's own session: the Launcher names a saved hub's, not this test
  await (await app.browserWindow(w)).evaluate((win: BrowserWindow, folder) => {
    const g = globalThis as unknown as {saved: string[]};
    g.saved = [];
    win.webContents.session.on('will-download', (_e, item) => {
      item.setSavePath(`${folder}/${item.getFilename()}`); // no save dialog in a test
      item.once('done', (_done, state) => g.saved.push(`${item.getFilename()} ${state}`));
    });
  }, home);
  const width = await w.evaluate(async () => {
    const picture = new Image();
    picture.src = 'data:image/svg+xml,<svg xmlns="http://www.w3.org/2000/svg" width="7" height="5"/>';
    await picture.decode();
    return picture.naturalWidth;
  });
  expect(width).toBe(7);
  await w.evaluate(() => {
    const href = URL.createObjectURL(new Blob(['kept']));
    Object.assign(document.createElement('a'), {download: 'notes.txt', href}).click();
  });
  await expect.poll(() => app.evaluate(() => (globalThis as unknown as {saved: string[]}).saved)).toEqual(['notes.txt completed']);
  expect(readFileSync(join(home, 'notes.txt'), 'utf8')).toBe('kept');
});
