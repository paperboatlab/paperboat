// The Launcher at its smallest window width, 960 CSS px at every text size: the bar's window keys and bell stay in view,
// what gives way first is the channel, then the hub pill, then the words on the keys (the kit's bar fit); nothing in the bar lies over
// anything else, and nothing on a page leaves its card.

import {_electron as electron, expect, test, type ElectronApplication, type Page} from '@playwright/test';
import {execFileSync} from 'node:child_process';
import {createHash} from 'node:crypto';
import {once} from 'node:events';
import {chmodSync, mkdirSync, readFileSync, writeFileSync} from 'node:fs';
import {createServer, type Server} from 'node:http';
import type {AddressInfo} from 'node:net';
import {join} from 'node:path';
import {gateway} from '../../share/src/gateway.ts';
import {PeopleStore} from '../../share/src/people.ts';
import {closeLauncher, removeHome, tempHome} from './home.ts';

const here = new URL('.', import.meta.url).pathname;
const bin = process.env.PAPERBOAT_BIN || join(here, '../../../build/paperboat');
const home = tempHome('pb-narrow-');
const data = join(home, 'data'),
  checkout = join(home, 'bench-src'),
  hub = join(home, 'hub');
const env = {
  ...process.env,
  PAPERBOAT_BIN: bin,
  PAPERBOAT_HOME: home,
  PAPERBOAT_RUNTIME_DIR: join(home, 'run'),
  PAPERBOAT_DATA_DIR: data,
  PAPERBOAT_BACKENDS: 'native',
  XDG_DATA_HOME: join(home, 'xdg'),
  PAPERBOAT_TEST_HTTPS: `file://${join(home, 'web')}`,
};
const cli = (...argv: string[]) => execFileSync(bin, argv, {env, timeout: 30_000}).toString();

test.describe.configure({mode: 'serial'});
let app: ElectronApplication;
let page: Page;

test.beforeAll(async () => {
  for (const d of [data, join(checkout, 'bin'), hub]) mkdirSync(d, {recursive: true});
  // a runtime nothing here can run: the longest words an app card's chip says ("… · can't run here")
  writeFileSync(
    join(home, 'runtimes/simulator.runtime.toml'),
    'name = "simulator"\nversion = "1.11.9"\nprotocol = "paperboat-runtime/0"\nmodes = ["session", "exec"]\n' +
      '[image]\nref = "example.org/simulator:1.11.9"\ndigest = "sha256:' +
      '0'.repeat(64) +
      '"\n[entry]\nsession = ["sleep", "300"]\n' +
      '[native]\nrequires = "no-such-simulator"\nentry.session = ["sleep", "300"]\n',
  );
  writeFileSync(
    join(data, 'apps.toml'),
    '[[apps]]\nname = "bench"\nlabel = "Bench"\nrepo = "furuta-lab/rotary-pendulum-bench"\ndescription = "Stations of the lab"\n' +
      'runtimes = ["simulator@1.11.9"]\nlaunch = "bin/serve"\nport = 27470\n',
  );
  // an app that brings the Stations page, as Simplicial does
  writeFileSync(
    join(checkout, 'commands.toml'),
    'cli = "bin/stations"\n[[command]]\nid = "station.list"\nname = "station list"\nargs = ""\ndesc = "list"\ngroup = "Stations"\n',
  );
  const station = {name: 'pendulum', source: 'installed', language: 'julia', description: 'the pendulum', dir: home, port: 8765};
  writeFileSync(join(checkout, 'bin/stations'), `#!/bin/sh\necho '${JSON.stringify([station])}'\n`);
  writeFileSync(join(checkout, 'bin/serve'), '#!/bin/sh\nexit 0\n');
  for (const f of ['bin/stations', 'bin/serve']) chmodSync(join(checkout, f), 0o755);
  cli('app', 'install', 'bench', '--from', checkout);
  // a package of an app's, from an index: its head on the Packages page has the widest keys beside its tags
  const top = 'pendulum-0.1.0',
    release = join(home, 'release', top),
    served = join(home, 'web/example.org'),
    index = join(home, 'furuta-lab'),
    version = join(index, 'packages/pendulum');
  for (const d of [join(release, 'bin'), served, join(version, '0.1.0')]) mkdirSync(d, {recursive: true});
  const manifest = 'name = "pendulum"\nlabel = "Pendulum"\ndescription = "A rotary pendulum"\nlaunch = "bin/serve"\nport = 27471\n';
  writeFileSync(join(release, 'app.toml'), manifest);
  writeFileSync(join(release, 'bin/serve'), '#!/bin/sh\nexit 0\n');
  chmodSync(join(release, 'bin/serve'), 0o755);
  execFileSync('tar', ['czf', join(served, `${top}.tar.gz`), '-C', join(home, 'release'), top]);
  const sha = createHash('sha256')
    .update(readFileSync(join(served, `${top}.tar.gz`)))
    .digest('hex');
  writeFileSync(join(index, 'index.toml'), 'paperboat-index = 1\nname = "furuta-lab"\ndescription = "Furuta Lab"\n');
  writeFileSync(join(version, '0.1.0/app.toml'), manifest);
  writeFileSync(
    join(version, '0.1.0.toml'),
    'paperboat-package = 1\n[package]\nname = "pendulum"\nversion = "0.1.0"\ndescription = "The Pendulum app"\n' +
      'license = "MIT"\nrepo = "https://example.org/pendulum"\n[[addon]]\nkind = "app"\nname = "pendulum"\n' +
      `source = { url = "https://example.org/${top}.tar.gz", sha256 = "${sha}" }\n`,
  );
  cli('index', 'add', 'furuta-lab', index);
  cli('app', 'install', 'pendulum');
  // a long hub name: the bar's middle takes its share
  cli('hub', 'new', 'Furuta Lab Rotary Pendulum', '--in', hub);

  app = await electron.launch({args: [join(here, '..'), ...(process.env.CI ? ['--no-sandbox', '--disable-gpu'] : [])], env});
  page = await app.firstWindow();
  await page.locator('header.bar .pb-hub-pill').click();
  const hubs = page.getByRole('dialog', {name: 'Hubs'});
  await hubs.locator('.item-row', {hasText: 'Furuta Lab'}).click();
  await hubs.getByRole('button', {name: 'Use this hub'}).click();
  await expect(page.locator('header.bar .pb-hub-pill')).toContainText('Furuta Lab');
  await page.keyboard.press('Escape');
  await expect(hubs).toHaveCount(0);
});

// a remote hub, served as `paperboat hub share` serves one, with nothing in it; locked, its developer code is gone
const code = 'abcde-fghij-klmno-pqrst-uvwxy';
let share: ReturnType<typeof gateway> | undefined,
  locked = false,
  port = 0;
const serve = async () => {
  if (!port) {
    const probe: Server = createServer().listen(0, '127.0.0.1');
    await once(probe, 'listening');
    port = (probe.address() as AddressInfo).port;
    probe.close();
    await once(probe, 'close');
  }
  const root = join(home, 'remote-hub');
  mkdirSync(join(root, '.paperboat'), {recursive: true});
  writeFileSync(
    join(root, '.paperboat/hub.toml'),
    'id = "srv1"\nname = "Balance Bench"\nauthor = "Ada"\ncreated = "2026-12-10T00:00:00Z"\nkeep = "1y"\n',
  );
  share = gateway(
    [
      {
        id: 'srv1',
        name: 'Balance Bench',
        token: 'z'.repeat(64),
        ports: {malachite: 1, simplicial: 2}, // no app of its is opened here
        readCode: () => (locked ? null : code),
        people: PeopleStore.open(join(home, 'gateway'), 'srv1'),
        launcher: {
          root,
          scrubRoots: [root, home],
          runCli: async argv => {
            const line = argv.join(' ');
            if (line === 'runtime list') return {runtimes: [], errors: [], backends: []};
            if (line.startsWith('package status')) return {packages: [], loose: [], waiting: [], kinds: [], inheritUser: false};
            if (line.startsWith('hub show')) return JSON.parse(cli('hub', 'show', root, '--json'));
            return [];
          },
        },
      },
    ],
    `http://127.0.0.1:${port}`,
  );
  share.listen(port, '127.0.0.1');
  await once(share, 'listening');
};
const unserve = () => {
  share?.closeAllConnections();
  share?.close();
  share = undefined;
};

test.afterAll(async () => {
  await closeLauncher(app);
  unserve();
  try {
    cli('daemon', 'stop');
  } catch {}
  removeHome(home);
});

// the window itself, as a person resizes it
const size = async (width: number) => {
  await app.evaluate(({BrowserWindow}, w) => BrowserWindow.getAllWindows()[0].setContentSize(w, 800), width);
  await page.waitForFunction(w => innerWidth === w, width);
};
const open = async (name: string) => {
  const item = page.getByRole('navigation', {name: 'Launcher pages'}).getByRole('button', {name, exact: true});
  await item.click();
  await expect(item).toHaveAttribute('aria-current', 'page');
};

// the bar's parts, the window keys among them: any out of the bar, and any two lying over each other
const barFaults = () =>
  page.evaluate(() => {
    const bar = document.querySelector('header.bar')!;
    const edges = bar.getBoundingClientRect();
    const parts = [
      ...bar.querySelectorAll('.launcher-logo, .pb-hub-pill, .bend .tag, .bend .key, .bend .pill, .bend .well-part'),
      ...document.querySelectorAll('.window-keys'),
    ].filter(e => e.checkVisibility() && e.getBoundingClientRect().width > 1);
    const name = (e: Element) => e.getAttribute('aria-label') || e.textContent?.trim() || String(e.getAttribute('class'));
    const faults: string[] = [];
    parts.forEach((e, i) => {
      const a = e.getBoundingClientRect();
      if (a.left < edges.left - 0.5 || a.right > edges.right + 0.5) faults.push(`${name(e)}: out of the bar`);
      for (const f of parts.slice(i + 1)) {
        const b = f.getBoundingClientRect();
        if (Math.min(a.right, b.right) - Math.max(a.left, b.left) > 1 && Math.min(a.bottom, b.bottom) - Math.max(a.top, b.top) > 1)
          faults.push(`${name(e)} over ${name(f)}`);
      }
    });
    return faults;
  });

// what on the page sticks out of its card or panel (a box that scrolls or clips keeps its own inside)
const pageFaults = () =>
  page.evaluate(() => {
    const faults: string[] = [];
    for (const card of document.querySelectorAll('.pages .acard, .pages .panel, .pages .detail-card')) {
      const edges = card.getBoundingClientRect();
      for (const e of card.querySelectorAll('*')) {
        if (!e.checkVisibility() || e.parentElement?.closest('svg')) continue;
        let clipped = false;
        for (let a = e.parentElement; a && a !== card; a = a.parentElement) if (getComputedStyle(a).overflowX !== 'visible') clipped = true;
        const r = e.getBoundingClientRect();
        if (!clipped && r.width > 1 && (r.left < edges.left - 0.5 || r.right > edges.right + 0.5))
          faults.push(`${e.textContent?.trim().slice(0, 60) || e.getAttribute('class')}: out of ${card.getAttribute('class')}`);
      }
    }
    // a head's tags: whole, and no key over them
    for (const head of document.querySelectorAll('.pages .detail-head, .pages .pp-head'))
      for (const tag of head.querySelectorAll('.tag')) {
        const a = tag.getBoundingClientRect();
        if (tag.scrollWidth > tag.clientWidth) faults.push(`${tag.textContent}: cut`);
        for (const key of head.querySelectorAll('.key')) {
          const b = key.getBoundingClientRect();
          if (Math.min(a.right, b.right) - Math.max(a.left, b.left) > 1 && Math.min(a.bottom, b.bottom) - Math.max(a.top, b.top) > 1)
            faults.push(`${key.textContent} over ${tag.textContent}`);
        }
      }
    for (const s of document.querySelectorAll('.pages .scroll'))
      if (s.scrollWidth > s.clientWidth) faults.push(`${s.getAttribute('class')}: scrolls sideways`);
    return faults;
  });

test('the bar at the smallest width: its parts apart, the window keys and the bell in view', async () => {
  await size(960);
  for (const name of ['Apps', 'Stations', 'Packages', 'Runtimes', 'Console']) {
    await open(name);
    await expect.poll(barFaults, `${name}: the bar`).toEqual([]);
    await expect(page.locator('header.bar .notes-anchor .key'), `${name}: the bell`).toBeInViewport({ratio: 1});
    if (process.platform !== 'darwin')
      await expect(page.getByRole('group', {name: 'Window'}), `${name}: the window keys`).toBeInViewport({ratio: 1});
  }
  // the channel and version button fits whole; a key keeps its name with its words gone
  await open('Apps');
  await expect(page.locator('header.bar')).not.toHaveAttribute('data-fit');
  await expect(page.locator('header.bar .launcher-channel')).toBeVisible();
  await expect(page.locator('header.bar .launcher-check .bar-label')).toBeVisible();
  // Packages puts no keys in the bar: its + is at the end of its own tabs
  await open('Packages');
  await expect(page.getByRole('button', {name: 'Add a package'})).toBeVisible();
});

test('the bar in a wide window keeps the version and the words on its keys', async () => {
  await size(1440);
  for (const name of ['Apps', 'Packages']) {
    await open(name);
    await expect(page.locator('header.bar'), `${name}: nothing folded`).not.toHaveAttribute('data-fit');
    await expect.poll(barFaults, `${name}: the bar`).toEqual([]);
  }
  await open('Apps');
  await expect(page.locator('.launcher-channel')).toBeVisible();
  await expect(page.locator('.launcher-check')).toBeVisible();
});

test('every page at the smallest width: nothing leaves its card', async () => {
  for (const width of [960, 1100]) {
    await size(width);
    for (const name of ['Apps', 'Stations', 'Packages', 'Runtimes', 'Console']) {
      await open(name);
      if (name === 'Apps') await expect(page.locator('.acard.app-bench .af .tag')).toHaveText("simulator 1.11.9 · can't run here");
      if (name === 'Packages') await page.locator('.pp-row', {hasText: 'pendulum'}).click();
      await expect.poll(pageFaults, `${name} at ${width} px`).toEqual([]);
    }
  }
});

test("a small window: the Console's completions open inside the page, and the chosen one is in view", async () => {
  await app.evaluate(({BrowserWindow}) => {
    const win = BrowserWindow.getAllWindows()[0];
    win.setMinimumSize(1, 1);
    win.setContentSize(480, 400);
  });
  await page.waitForFunction(() => innerWidth === 480 && innerHeight === 400);
  await open('Console');
  await page.locator('.console-prompt input').fill('app ');
  const list = page.locator('.complete');
  await expect(list.locator('[aria-selected="true"]')).toHaveText(/^app list/);
  const outside = () =>
    list.evaluate(e => {
      const card = e.closest('.panel, .bay')!.getBoundingClientRect(),
        box = e.getBoundingClientRect(),
        chosen = e.querySelector('[aria-selected="true"]')!.getBoundingClientRect();
      const out = (a: DOMRect, b: DOMRect) =>
        a.left < b.left - 0.5 || a.right > b.right + 0.5 || a.top < b.top - 0.5 || a.bottom > b.bottom + 0.5;
      return [out(box, card) && 'the list', out(chosen, box) && 'the chosen one'].filter(Boolean);
    });
  expect(await outside()).toEqual([]);
  await page.keyboard.press('ArrowUp'); // round to the last
  await expect(list.locator('[role="option"]').last()).toHaveAttribute('aria-selected', 'true');
  await expect.poll(outside).toEqual([]);
  await page.locator('.console-prompt input').fill('');
  await app.evaluate(({BrowserWindow}) => BrowserWindow.getAllWindows()[0].setMinimumSize(960, 600));
});

test('the bar with a remote hub at 1440, 1124 and 960 px: available, unavailable and sign in', async () => {
  await serve();
  await size(1440);
  await page.locator('header.bar .pb-hub-pill').click();
  const hubs = page.getByRole('dialog', {name: 'Hubs'});
  await hubs.getByRole('button', {name: 'Connect to remote hub…'}).click();
  const connect = page.getByRole('dialog', {name: 'Connect to remote hub'});
  await connect.getByRole('textbox', {name: 'Remote hub URL'}).fill(`http://127.0.0.1:${port}/h/srv1`);
  await connect.getByRole('textbox', {name: 'Label (optional)'}).fill('Balance Bench');
  await connect.getByLabel('Developer code (optional)').fill(code);
  await connect.getByRole('textbox', {name: 'Your name'}).fill('Ada');
  await connect.getByRole('button', {name: 'Connect'}).click();
  await expect(connect).toHaveCount(0);
  await page.keyboard.press('Escape');
  await expect(hubs).toHaveCount(0);

  const fits = async (status: string) => {
    for (const width of [1440, 1124, 960]) {
      await size(width);
      await open('Apps');
      await expect(page.locator('header.bar .pb-hub-pill'), `${status} at ${width} px`).toContainText(status);
      await expect(page.locator('header.bar .launcher-check'), `${status} at ${width} px`).toBeVisible();
      await expect.poll(barFaults, `${status} at ${width} px: the bar`).toEqual([]);
      expect(await page.evaluate(() => document.documentElement.scrollWidth - innerWidth), `${status} at ${width} px`).toBe(0);
    }
  };
  await fits('server'); // reached: its pill says nothing beside that
  unserve();
  await page.reload();
  await fits('unavailable');
  locked = true;
  await serve();
  await page.reload();
  await fits('sign in');
});

// last, as it sets the page's size apart from the window's, whose least width is 960: with no room the channel goes
// first, then the hub pill's address and the end of its name, then the version keeps its icon alone
test('the bar with no room: the channel folds, then the hub pill, then the version shows its icon alone', async () => {
  await open('Apps');
  const version = page.locator('header.bar .launcher-check'),
    pill = page.locator('header.bar .pb-hub-pill'),
    channel = page.locator('header.bar .launcher-channel');
  await expect(channel).toBeVisible(); // there once the daemon has said it: a bar without it folds the pill first
  await page.setViewportSize({width: 780, height: 700});
  await expect(channel).toBeHidden();
  await expect.poll(async () => (await version.boundingBox())!.width).toBeGreaterThan(60);
  await expect.poll(barFaults, 'the bar at 780 px').toEqual([]);
  // down to the first width where the pill has folded: the version still has its words
  let width = 780;
  const fit = () => page.locator('header.bar').getAttribute('data-fit');
  while (width > 600 && (await fit()) === 'fold1') {
    width -= 10;
    await page.setViewportSize({width, height: 700});
    await page.evaluate(() => new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r))));
  }
  expect(await fit(), `the pill's fold comes next, at ${width} px`).toBe('fold1 fold2');
  await expect(pill.locator('.pb-hub-pill-address')).toBeHidden();
  await expect(pill.locator('.pb-hub-pill-name')).toBeVisible();
  await expect(pill.locator('.pb-hub-pill-status')).toContainText('sign in');
  expect((await version.boundingBox())!.width).toBeGreaterThan(60);
  await expect.poll(barFaults, `the bar at ${width} px`).toEqual([]);
  await page.setViewportSize({width: 600, height: 700});
  await expect(page.locator('header.bar')).toHaveAttribute('data-fit', /(^| )icons( |$)/);
  await expect.poll(async () => (await version.boundingBox())!.width).toBe(30);
});
