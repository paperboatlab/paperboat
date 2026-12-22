// What a page in the Launcher's windows gets when it asks the system (electron/permissions.ts). A remote hub's page,
// its sign-in page too, is refused all but writing the clipboard and full screen; keyboard paste still works. A local
// window's page still gets what it asks, and a frame in it that is no app's local page does not.

import {_electron as electron, expect, test, type ElectronApplication, type Page} from '@playwright/test';
import {execFileSync} from 'node:child_process';
import {once} from 'node:events';
import {chmodSync, existsSync, mkdirSync, readFileSync, rmSync, writeFileSync} from 'node:fs';
import http from 'node:http';
import type {AddressInfo} from 'node:net';
import {join} from 'node:path';
import {closeLauncher, removeHome, tempHome} from './home.ts';

const here = new URL('.', import.meta.url).pathname;
const bin = process.env.PAPERBOAT_BIN || join(here, '../../../build/paperboat');
const home = tempHome('pb-perms-');
const opened = join(home, 'opened'); // the addresses another program was started with
const env = {
  ...process.env,
  PAPERBOAT_BIN: bin,
  PAPERBOAT_HOME: home,
  PAPERBOAT_RUNTIME_DIR: join(home, 'run'),
  PAPERBOAT_BACKENDS: 'native',
  XDG_DATA_HOME: join(home, 'xdg-data'),
  XDG_CONFIG_HOME: join(home, 'xdg-config'),
  XDG_CURRENT_DESKTOP: 'X-Generic', // xdg-open reads the two folders above, no desktop's own
};
// a camera and a microphone that are there on any machine, so a refusal is the Launcher's and not "no device"
const args = ['--use-fake-device-for-media-stream', join(here, '..'), ...(process.env.CI ? ['--no-sandbox', '--disable-gpu'] : [])];
// Another program's link type, handled by a script of the test's own: Linux only, where the test can set one up
const links = process.platform === 'linux';

test.describe.configure({mode: 'serial'});
let app: ElectronApplication;
let page: Page; // the Launcher's
let servers: http.Server[] = [];
let origin = '';
let framed = ''; // a page from an address that is no app's local page

// what the page asks as it loads, before anything else has happened in its window
const HTML = `<!doctype html><title>Probe</title>
<script>window.first = navigator.permissions.query({name: 'camera'}).then(p => p.state)</script>
<textarea></textarea>`;

/** Each thing a page can ask for, asked: 'got' or what refused it. */
const ask = () =>
  (async () => {
    const out: Record<string, string> = {};
    const t = async (name: string, f: () => Promise<unknown>) => {
      try {
        const r = await Promise.race([f(), new Promise(done => setTimeout(() => done('no answer'), 5000))]);
        out[name] = typeof r === 'string' ? r : 'got';
      } catch (e) {
        out[name] = (e as Error).name;
      }
    };
    const n = navigator as unknown as Record<string, any>,
      w = window as unknown as Record<string, any>;
    const media = (c: unknown) => navigator.mediaDevices.getUserMedia(c as MediaStreamConstraints);
    await t('camera', () => media({video: true}));
    await t('microphone', () => media({audio: true}));
    await t('screen', () => media({video: {mandatory: {chromeMediaSource: 'desktop'}}}));
    await t('display', () => navigator.mediaDevices.getDisplayMedia({video: true}));
    await t('location', () => new Promise((got, no) => navigator.geolocation.getCurrentPosition(got, e => no({name: `code ${e.code}`}))));
    await t('notifications', () => Notification.requestPermission());
    await t('clipboard text', () => navigator.clipboard.readText());
    await t('clipboard', () => navigator.clipboard.read());
    await t('midi', () => n.requestMIDIAccess({sysex: true}));
    await t('pointer lock', () => document.body.requestPointerLock() as unknown as Promise<void>);
    await t('idle', () => w.IdleDetector.requestPermission());
    await t('screens', () => w.getScreenDetails());
    await t('fonts', async () => ((await w.queryLocalFonts()).length ? 'got' : 'none'));
    await t('wake lock', () => n.wakeLock.request('screen'));
    await t('usb', () => n.usb.requestDevice({filters: []}));
    await t('serial', () => n.serial.requestPort());
    await t('hid', async () => ((await n.hid.requestDevice({filters: []})).length ? 'got' : 'none'));
    return out;
  })();

const REFUSED = {
  camera: 'NotAllowedError',
  microphone: 'NotAllowedError',
  screen: 'NotAllowedError',
  display: 'NotAllowedError',
  location: 'code 1',
  notifications: 'denied',
  'clipboard text': 'NotAllowedError',
  clipboard: 'NotAllowedError',
  midi: 'NotAllowedError',
  'pointer lock': 'SecurityError',
  idle: 'denied',
  screens: 'NotAllowedError',
  fonts: 'none',
  'wake lock': 'NotAllowedError',
  usb: 'NotFoundError',
  serial: 'NotFoundError',
  hid: 'none',
};

const serve = async (host: string, html: () => string) => {
  const s = http.createServer((_req, res) => res.writeHead(200, {'content-type': 'text/html'}).end(html()));
  s.listen(0, host);
  await once(s, 'listening');
  servers.push(s);
  return (s.address() as AddressInfo).port;
};

const newWindow = async (open: () => Promise<unknown>) => {
  const next = app.waitForEvent('window');
  await open();
  const w = await next;
  await w.waitForLoadState('load');
  // the pointer lock and full screen want the window in front: without it a refusal would be for that, not the Launcher's
  await (await app.browserWindow(w)).evaluate(b => b.focus());
  await expect.poll(() => w.evaluate(() => document.hasFocus())).toBe(true);
  return w;
};
const openWindow = (url: string) =>
  newWindow(() =>
    page.evaluate(
      u => (window as unknown as {paperboat: {openWindow: (u: string, t: string) => void}}).paperboat.openWindow(u, 'Probe'),
      url,
    ),
  );

const openLink = (w: Page, url: string) =>
  w.evaluate(u => {
    const f = document.createElement('iframe');
    f.src = u;
    document.body.append(f);
  }, url);
const startedWith = () => (existsSync(opened) ? readFileSync(opened, 'utf8') : '');

const clipboard = () => app.evaluate(({clipboard}) => clipboard.readText());
const copy = (text: string) => app.evaluate(({clipboard}, t) => clipboard.writeText(t), text);

/** Writing the clipboard, the keyboard's paste and full screen, which a page has whatever it is. */
async function copiesAndPastes(w: Page) {
  await w.evaluate(() => navigator.clipboard.writeText('copied by the page'));
  expect(await clipboard()).toBe('copied by the page');
  await w.evaluate(async () => {
    const c = new OffscreenCanvas(2, 2);
    c.getContext('2d')!.fillRect(0, 0, 2, 2);
    await navigator.clipboard.write([new ClipboardItem({'image/png': await c.convertToBlob()})]);
  });
  expect(await app.evaluate(({clipboard}) => clipboard.has('image/png'))).toBe(true);
  await copy('pasted with the keyboard');
  await w.locator('textarea').fill('');
  await w.locator('textarea').press('ControlOrMeta+v');
  await expect(w.locator('textarea')).toHaveValue('pasted with the keyboard');
  expect(
    await w.evaluate(async () => {
      await document.body.requestFullscreen();
      const full = !!document.fullscreenElement;
      await document.exitFullscreen();
      return full;
    }),
  ).toBe(true);
}

test.beforeAll(async () => {
  if (links) {
    const handler = join(home, 'handler');
    writeFileSync(handler, `#!/bin/sh\necho "$1" >> '${opened}'\n`);
    chmodSync(handler, 0o755);
    mkdirSync(join(home, 'xdg-data/applications'), {recursive: true});
    mkdirSync(join(home, 'xdg-config'), {recursive: true});
    writeFileSync(
      join(home, 'xdg-data/applications/pbtest.desktop'),
      `[Desktop Entry]\nType=Application\nName=pbtest\nExec=${handler} %u\nMimeType=x-scheme-handler/pbtest;\n`,
    );
    writeFileSync(join(home, 'xdg-config/mimeapps.list'), '[Default Applications]\nx-scheme-handler/pbtest=pbtest.desktop\n');
  }
  const port = await serve('127.0.0.1', () => HTML);
  origin = `http://127.0.0.1:${port}`;
  framed = `http://[::1]:${await serve('::1', () => HTML)}/`; // [::1]: not an address the apps serve on
  app = await electron.launch({args, env});
  page = await app.firstWindow();
  await page.evaluate(
    url => (window as unknown as {paperboat: {hubRemoteSave: (i: {url: string}) => Promise<unknown>}}).paperboat.hubRemoteSave({url}),
    `${origin}/h/srv1`,
  );
});

test.afterAll(async () => {
  await closeLauncher(app);
  try {
    execFileSync(bin, ['daemon', 'stop'], {env, timeout: 15_000});
  } catch {}
  for (const s of servers) s.close();
  servers = [];
  removeHome(home);
});

test("a remote hub's page is refused what it asks, and can still copy and paste", async () => {
  await copy('another program copied this');
  const w = await openWindow(`${origin}/h/srv1/malachite/`);
  expect(await w.evaluate(() => (window as unknown as {first: Promise<string>}).first)).toBe('denied');
  expect(await w.evaluate(ask)).toEqual(REFUSED);
  if (links) {
    await openLink(w, 'pbtest:remote');
    await w.waitForTimeout(2000);
    expect(startedWith()).toBe('');
  }
  await copiesAndPastes(w);
  await w.close();
});

test("a remote hub's sign-in page is refused too", async () => {
  const w = await newWindow(() =>
    page.evaluate(url => {
      void (window as unknown as {paperboat: {hubRemoteSignIn: (u: string) => Promise<boolean>}}).paperboat.hubRemoteSignIn(url);
    }, `${origin}/h/srv2`),
  );
  expect(w.url()).toContain('/h/srv2/auth/sign-in');
  expect(await w.evaluate(() => (window as unknown as {first: Promise<string>}).first)).toBe('denied');
  expect(await w.evaluate(ask)).toEqual(REFUSED);
  await w.close();
});

test("a local window's page still gets what it asks, a frame from elsewhere in it does not", async () => {
  rmSync(opened, {force: true});
  await copy('another program copied this');
  const w = await openWindow(`${origin}/local`);
  expect(await w.evaluate(() => (window as unknown as {first: Promise<string>}).first)).toBe('granted');
  expect(await w.evaluate(() => navigator.clipboard.readText())).toBe('another program copied this');
  await w.evaluate(async () => {
    for (const t of (await navigator.mediaDevices.getUserMedia({video: true})).getTracks()) t.stop();
  });
  if (links) {
    await openLink(w, 'pbtest:local');
    await expect.poll(startedWith).toBe('pbtest:local\n'); // the handler does run: the refusal above was one
  }
  await w.evaluate(
    src =>
      new Promise<void>(done => {
        const f = document.createElement('iframe');
        f.allow = 'camera *; microphone *; geolocation *; clipboard-read *; clipboard-write *; display-capture *';
        f.onload = () => done();
        f.src = src;
        document.body.append(f);
      }),
    framed,
  );
  const frame = w.frames().find(f => f.url() === framed)!;
  expect(
    await frame.evaluate(async () => {
      const refused = async (f: () => Promise<unknown>) =>
        f().then(
          () => 'got',
          (e: Error) => e.name,
        );
      return {
        camera: await refused(() => navigator.mediaDevices.getUserMedia({video: true})),
        screen: await refused(() =>
          navigator.mediaDevices.getUserMedia({video: {mandatory: {chromeMediaSource: 'desktop'}}} as unknown as MediaStreamConstraints),
        ),
        notifications: await Notification.requestPermission(),
      };
    }),
  ).toEqual({camera: 'NotAllowedError', screen: 'NotAllowedError', notifications: 'denied'});
  if (links) {
    await frame.evaluate(() => {
      const f = document.createElement('iframe');
      f.src = 'pbtest:frame';
      document.body.append(f);
    });
    await w.waitForTimeout(2000);
    expect(startedWith()).toBe('pbtest:local\n'); // the page's own only, not the frame's
  }
  await copiesAndPastes(w);
  await w.close();
});
