// Wave 2 E2E: Hub-scoped Paperboat Launcher UI redesign
// - Sidebar Hub removal (`Alt 1..5`, Apps / Stations / Packages / Runtimes / Console)
// - Centered top-bar Hub pill (`connect` / `<name> · local` / `<name> · <host> | <status>`) + hover recent hubs
// - `--hubs` flag & Hub Manager modal (`dialogOpen()` blocks `Alt 1..5`)
// - Its list: icon keys under their full names, the arrows, and the slim bar it folds to in a narrow window
// - Hub Overview (#732: Location + `Reveal folder` + 5-category pie chart + Recent modifications) in light/dark & wide/narrow
// - Missing folder guard + rapid hub switch race guard
// - Hub-scoped Apps, Stations (file-wise `.pst` CRUD), Packages, Runtimes, Console + remote zero-silent-fallback

import {_electron as electron, expect, test, type ElectronApplication, type Page} from '@playwright/test';
import {execFileSync, spawn} from 'node:child_process';
import {once} from 'node:events';
import {chmodSync, existsSync, mkdirSync, readdirSync, realpathSync, renameSync, rmSync, writeFileSync} from 'node:fs';
import http from 'node:http';
import {createRequire} from 'node:module';
import type {AddressInfo} from 'node:net';
import {join} from 'node:path';
import {gateway} from '../../share/src/gateway.ts';
import {PeopleStore} from '../../share/src/people.ts';
import {closeLauncher, removeHome, tempHome} from './home.ts';
import {windowFits} from './windows.ts';

const here = new URL('.', import.meta.url).pathname;
const bin = process.env.PAPERBOAT_BIN || join(here, '../../../build/paperboat');
const shotsDir = join(here, '../test-results/hub-scoped');
const home = tempHome('pb-hub-scoped-');
const data = join(home, 'data');
const checkout = join(home, 'demo-src');
const hubA = join(home, 'hub-a');
const hubB = join(home, 'hub-b');
const slowDir = join(home, 'slow');
const heldBin = join(home, 'pb');
const env = {
  ...process.env,
  PAPERBOAT_BIN: heldBin,
  PAPERBOAT_HOME: home,
  PAPERBOAT_RUNTIME_DIR: join(home, 'run'),
  PAPERBOAT_DATA_DIR: data,
  PAPERBOAT_BACKENDS: 'native',
  XDG_DATA_HOME: join(home, 'xdg'),
};
const args = (...more: string[]) => [join(here, '..'), ...(process.env.CI ? ['--no-sandbox', '--disable-gpu'] : []), ...more];

const cli = (...argv: string[]) => execFileSync(bin, argv, {env: {...env, PAPERBOAT_BIN: bin}, timeout: 30_000}).toString();
const shot = (p: Page, name: string) => p.screenshot({path: join(shotsDir, `${name}.png`)});
const slow = (command: string, seconds: number | null) => {
  const file = join(slowDir, command.replace(/ /g, '_'));
  if (seconds === null) rmSync(file, {force: true});
  else writeFileSync(file, String(seconds));
};

test.describe.configure({mode: 'serial'});
let app: ElectronApplication;
let page: Page;
let shareServer: ReturnType<typeof gateway>;
const backendServers: http.Server[] = [];
let remoteUrl = '';
const shareCode = 'abcde-fghij-klmno-pqrst-uvwxy';
let remoteAuthLocked = false;
let listUnread = false; // the server can't say what a guest may be told
let remoteHubRoot = '';

test.beforeAll(async () => {
  mkdirSync(shotsDir, {recursive: true});
  for (const d of [
    data,
    join(checkout, 'bin'),
    slowDir,
    join(hubA, 'notes'),
    join(hubA, 'runs', 'r1'),
    join(hubA, 'stations'),
    join(hubB, 'notes'),
  ]) {
    mkdirSync(d, {recursive: true});
  }

  mkdirSync(join(home, 'cache/releases'), {recursive: true});
  writeFileSync(join(home, 'cache/releases/x_demo.ask'), JSON.stringify({limit: true, retry: Math.floor(Date.now() / 1000) + 1800}));

  // Wrapper CLI allowing `slow('hub show', ...)` for race-guard testing.
  writeFileSync(heldBin, `#!/bin/sh\nf="${slowDir}/$1_$2"; [ -e "$f" ] && sleep "$(cat "$f")"\nexec "${bin}" "$@"\n`);
  chmodSync(heldBin, 0o755);

  // Demo app serving its project arg (so `app open demo <hub> --no-open` records the hub as session.project).
  writeFileSync(
    join(data, 'apps.toml'),
    '[[apps]]\nname = "demo"\nlabel = "Demo"\nrepo = "x/demo"\ndescription = "Demo app"\nruntimes = ["demo@1.0"]\nlaunch = "bin/serve"\nport = 27430\n',
  );
  writeFileSync(
    join(checkout, 'bin/serve'),
    '#!/bin/sh\n[ "$1" = --port ] && set -- "' + hubA + '" "$@"\nexec python3 -m http.server "$3" --bind 127.0.0.1 --directory "$1"\n',
  );
  chmodSync(join(checkout, 'bin/serve'), 0o755);
  cli('app', 'install', 'demo', '--from', checkout);

  // Create two local hubs (`Pump Study` and `Thermal Lab`) with rich 5-category files (#732).
  cli('hub', 'new', 'Pump Study', '--in', hubA);
  writeFileSync(join(hubA, 'notes', 'intro.md'), '# Pump Study\nOverview notes.\n');
  writeFileSync(join(hubA, 'notes', 'results.md'), '# Results\nLatest run.\n');
  writeFileSync(join(hubA, 'model.psf'), '{}');
  writeFileSync(join(hubA, 'stations', 'pump.pst'), '{"station":"pump"}');
  writeFileSync(join(hubA, 'runs', 'r1', 'summary.md'), 'runs category wins over notes');
  writeFileSync(join(hubA, 'diagram.diagram.svg'), '<svg xmlns="http://www.w3.org/2000/svg" width="10" height="10"/>');
  writeFileSync(join(hubA, 'notes', 'script.jl'), 'println(1)');

  cli('hub', 'new', 'Thermal Lab', '--in', hubB);
  writeFileSync(join(hubB, 'notes', 'thermal.md'), '# Thermal Lab\n');
  writeFileSync(join(hubB, 'thermal.mo'), 'model Thermal end Thermal;');

  // Install a user-scope runtime package / package fixture for the Packages page.
  const labIdx = join(home, 'lab-index');
  const commit = `${'0123456789abcdef'.repeat(2)}01234567`;
  mkdirSync(join(labIdx, 'packages', 'userkit'), {recursive: true});
  writeFileSync(join(labIdx, 'index.toml'), 'paperboat-index = 1\nname = "lab"\ndescription = "E2E index"\n');
  writeFileSync(
    join(labIdx, 'packages', 'userkit', '1.0.0.toml'),
    `paperboat-package = 1\n[package]\nname = "userkit"\nversion = "1.0.0"\ndescription = "User kit"\nlicense = "MIT"\n` +
      `[[addon]]\nkind = "nobody-takes"\nname = "userkit"\nsource = { git = "https://example.invalid/userkit.git", tag = "v1.0.0", commit = "${commit}" }\n`,
  );
  cli('index', 'add', 'lab', labIdx);
  cli('package', 'install', 'userkit');

  // Start a real `apps/share` gateway for remote hub testing.
  remoteHubRoot = join(home, 'remote-srv');
  mkdirSync(join(remoteHubRoot, '.paperboat'), {recursive: true});
  mkdirSync(join(remoteHubRoot, 'notes'), {recursive: true});
  mkdirSync(join(remoteHubRoot, 'stations'), {recursive: true});
  writeFileSync(
    join(remoteHubRoot, '.paperboat', 'hub.toml'),
    'id = "srv1"\nname = "Shared Lab"\nauthor = "Ada"\ncreated = "2026-12-10T00:00:00Z"\nkeep = "1y"\n',
  );
  writeFileSync(join(remoteHubRoot, 'notes', 'readme.md'), '# Shared Lab\n');
  writeFileSync(join(remoteHubRoot, 'stations', 'remote-rig.pst'), '{"station":"remote-rig"}');
  writeFileSync(join(remoteHubRoot, 'flow.psf'), '{}');

  const startBackend = async (label: string) => {
    const s = http.createServer((_req, res) => {
      res.writeHead(200, {'content-type': 'text/html'}).end(`<title>${label} remote</title><h1>${label}</h1>`);
    });
    s.listen(0, '127.0.0.1');
    await once(s, 'listening');
    backendServers.push(s);
    return (s.address() as AddressInfo).port;
  };
  const probe = http.createServer().listen(0, '127.0.0.1');
  await once(probe, 'listening');
  const sharePort = (probe.address() as AddressInfo).port;
  probe.close();
  await once(probe, 'close');
  const origin = `http://127.0.0.1:${sharePort}`;
  remoteUrl = `${origin}/h/srv1`;

  shareServer = gateway(
    [
      {
        id: 'srv1',
        name: 'Shared Lab',
        token: 'z'.repeat(64),
        ports: {malachite: await startBackend('Malachite'), simplicial: await startBackend('Simplicial')},
        readCode: () => (remoteAuthLocked ? null : shareCode),
        people: PeopleStore.open(join(home, 'gateway'), 'srv1'),
        launcher: {
          root: remoteHubRoot,
          scrubRoots: [remoteHubRoot, home],
          runCli: async argv => {
            const key = argv.join(' ');
            if (key === `list --guest ${remoteHubRoot}`) {
              if (listUnread) throw Error('timed out');
              const row = (id: string, more: object) => ({
                id,
                kind: id.split(':')[0],
                label: id,
                installed: true,
                ...more,
              });
              return [
                row('app:malachite', {}),
                row('app:simplicial', {}),
                row('runtime:julia', {}),
                row('package:srvpkg', {package: 'srvpkg'}),
                row('app:julix', {label: 'Julix', installed: false}), // Paperboat has it, the server doesn't share it
                row('package:tank-tools', {label: 'Tank tools', package: 'tank-tools', installed: false}),
              ];
            }
            if (key === 'app list') {
              return [
                {
                  name: 'malachite',
                  label: 'Malachite',
                  description: 'Hub notebook app',
                  installed: {version: '0.10.0', from: ''},
                  sessions: 1,
                  runtimes: ['julia@1.11'],
                  repo: 'paperboatlab/malachite',
                },
                {
                  name: 'simplicial',
                  label: 'Simplicial',
                  description: 'Flow and station studio',
                  installed: {version: '0.10.0', from: ''},
                  sessions: 0,
                  runtimes: ['python@3.12'],
                  repo: 'paperboatlab/simplicial',
                },
              ];
            }
            if (key === 'session list') {
              return [
                {
                  id: 'malachite-1',
                  app: 'malachite',
                  project: remoteHubRoot,
                  port: 1,
                  pid: 1,
                  url: '',
                  log: '',
                  started: Math.floor(Date.now() / 1000),
                },
              ];
            }
            if (key === 'station list') {
              return [
                {
                  name: 'oscillator',
                  source: 'builtin',
                  dir: '/opt/simplicial/osc',
                  language: 'cpp',
                  port: 51301,
                  description: 'Built-in oscillator',
                },
              ];
            }
            if (key.startsWith('package status')) {
              return {
                packages: [
                  {
                    name: 'srvpkg',
                    version: '2.0.0',
                    source: 'hub',
                    installed: '2026-12-10',
                    dependencies: {},
                    addons: [],
                    description: 'Server hub package',
                  },
                  {name: 'hosts-own', version: '1.0.0', source: '/srv/hosts-own', installed: '2026-12-10', dependencies: {}, addons: []},
                ],
                loose: [],
                waiting: [],
                kinds: [],
              };
            }
            if (key === 'runtime list') {
              return {
                runtimes: [{name: 'julia', version: '1.11.0', modes: ['session'], backends: {native: {usable: true, ready: true}}}],
                errors: [],
                backends: [{name: 'native', available: true, detail: 'server host', rootless: false, selinux: false}],
              };
            }
            if (key.startsWith('runtime ps')) {
              return [
                {
                  id: 'srv-lease-1',
                  runtime: 'julia@1.11',
                  mode: 'session',
                  owner: 'malachite:1',
                  backend: 'native',
                  state: 'running',
                  error: '',
                  project: remoteHubRoot,
                  uptime_s: 120,
                  idle_s: 0,
                },
              ];
            }
            if (key.startsWith('hub show')) {
              return JSON.parse(cli('hub', 'show', remoteHubRoot, '--json'));
            }
            return {ok: true, argv};
          },
        },
      },
    ],
    origin,
  );
  shareServer.listen(sharePort, '127.0.0.1');
  await once(shareServer, 'listening');

  app = await electron.launch({args: args(), env});
  page = await app.firstWindow();
  await page.setViewportSize({width: 1440, height: 900});
});

test.afterAll(async () => {
  await closeLauncher(app);
  try {
    shareServer?.closeAllConnections();
    shareServer?.close();
  } catch {}
  for (const s of backendServers) {
    try {
      s.closeAllConnections();
      s.close();
    } catch {}
  }
  for (const argv of [
    ['session', 'stop', '--all'],
    ['daemon', 'stop'],
  ]) {
    try {
      cli(...argv);
    } catch {}
  }
  removeHome(home);
});

test('sidebar has no Hubs button and top-bar Hub pill is centered in disconnected state', async () => {
  const rail = page.getByRole('navigation', {name: 'Launcher pages'});
  await expect(rail.getByRole('button', {name: 'Hubs'})).toHaveCount(0);
  await expect(rail.getByRole('button', {name: 'Apps', exact: true})).toBeVisible();
  await expect(rail.getByRole('button', {name: 'Packages', exact: true})).toBeVisible();
  await expect(rail.getByRole('button', {name: 'Runtimes', exact: true})).toBeVisible();
  await expect(rail.getByRole('button', {name: 'Console', exact: true})).toBeVisible();

  const pill = page.locator('header.bar .pb-hub-pill');
  await expect(pill).toBeVisible();
  await expect(pill).toContainText('connect');
  // Horizontally centered in header.bar:
  const offCentre = async () => {
    const box = await pill.boundingBox();
    const barBox = await page.locator('header.bar').boundingBox();
    return Math.abs(box!.x + box!.width / 2 - (barBox!.x + barBox!.width / 2));
  };
  expect(await offCentre()).toBeLessThan(8);
  // on a Mac the bar starts after the system's window buttons: the pill is still in the window's middle, the logo past them
  const own = await page.evaluate(() => document.documentElement.dataset.window);
  await page.evaluate(() => (document.documentElement.dataset.window = 'darwin'));
  await expect.poll(offCentre).toBeLessThan(8);
  expect((await page.locator('header.bar .launcher-logo').boundingBox())!.x).toBeGreaterThanOrEqual(80);
  await page.evaluate(w => (document.documentElement.dataset.window = w), own!);
  await shot(page, '01-topbar-disconnected');
});

test('Hub Manager opens from pill and --hubs, shows #732 Overview in light & dark themes (wide & narrow)', async () => {
  // Open via pill click: `dialogOpen()` blocks Alt+1..5 while open.
  await page.locator('header.bar .pb-hub-pill').click();
  const dialog = page.getByRole('dialog', {name: 'Hubs'});
  await expect(dialog).toBeVisible();

  await page.keyboard.press('Alt+3');
  await expect(page.getByRole('button', {name: 'Apps', exact: true})).toHaveAttribute('aria-current', 'page');

  // Verify Hub Overview (#732): Location, Reveal folder, pie chart, recent modifications.
  await expect(dialog.locator('.item-row', {hasText: 'Pump Study'})).toBeVisible();
  await dialog.locator('.item-row', {hasText: 'Pump Study'}).click();
  await expect(dialog.locator('.detail-card-head b', {hasText: 'Location'})).toBeVisible();
  await expect(dialog.getByText('Where it lives')).toHaveCount(0);
  await expect(dialog.getByRole('button', {name: 'Reveal folder'})).toBeVisible();
  await expect(dialog.getByRole('button', {name: 'Open in Malachite'})).toHaveCount(0); // hubs belong to Paperboat, not to an app

  // Verify `Reveal folder` calls shell.openPath with canonical hub path (never reveal).
  await app.evaluate(({shell}) => {
    const g = globalThis as {openedFolders?: string[]; revealed?: string[]};
    g.openedFolders = [];
    g.revealed = [];
    shell.openPath = (async (p: string) => (g.openedFolders!.push(p), '')) as typeof shell.openPath;
    shell.showItemInFolder = ((p: string) => void g.revealed!.push(p)) as typeof shell.showItemInFolder;
  });
  await dialog.getByRole('button', {name: 'Reveal folder'}).click();
  await expect.poll(() => app.evaluate(() => (globalThis as {openedFolders?: string[]}).openedFolders)).toEqual([hubA]);
  expect(await app.evaluate(() => (globalThis as {revealed?: string[]}).revealed)).toEqual([]);

  // Location holds the hub's size and format: no strip of counts, no tags under the name
  const facts = dialog.locator('.facts2').first();
  await expect(facts).toContainText(/On disk\s*\d/);
  await expect(facts.locator('dt', {hasText: 'Format'})).toHaveAttribute('title', "The layout of the hub's folder");
  await expect(dialog.locator('.pb-hub-stats')).toHaveCount(0);
  await expect(dialog.locator('.detail-head .detail-tags')).toHaveText('');
  await expect(dialog.getByText(/^\d+ hubs$/).first()).toBeVisible();

  // Verify HubOverview pie chart & 5-category legend + newest-first recent modifications.
  const overview = dialog.locator('.pb-hub-overview');
  await expect(overview.getByRole('region', {name: 'File types'})).toBeVisible();
  await expect(overview.locator('.pb-hub-legend-item')).toHaveCount(5);
  await expect(overview.locator('.pb-hub-pie path, .pb-hub-pie circle').first()).toBeVisible();
  await expect(overview.getByRole('region', {name: 'Recent modifications'})).toContainText('summary.md');

  // Light wide screenshot:
  await shot(page, '05-hub-overview-light-wide');

  // Light narrow screenshot (verifies 1-column stacking):
  await page.setViewportSize({width: 700, height: 820});
  await dialog.locator('.pb-hub-overview').scrollIntoViewIfNeeded();
  await shot(page, '07-hub-overview-light-narrow');

  // Switch to Dark theme via Settings (first close Hubs, switch theme, reopen via --hubs second-instance!):
  await page.setViewportSize({width: 1440, height: 900});
  await page.keyboard.press('Escape');
  await expect(dialog).toHaveCount(0);

  await page.keyboard.press('ControlOrMeta+,');
  const settings = page.getByRole('dialog', {name: 'Settings'});
  await settings.getByRole('radio', {name: 'Dark'}).click();
  await expect(page.locator('html')).toHaveAttribute('data-theme', 'dark');
  await page.keyboard.press('Escape');

  // Second instance with `--hubs` opens Hub Manager automatically:
  const code = await new Promise<number | null>(done =>
    spawn(createRequire(import.meta.url)('electron') as string, args('--hubs'), {env, stdio: 'ignore'}).on('exit', done),
  );
  expect(code).toBe(0);
  await expect(dialog).toBeVisible();
  await dialog.locator('.item-row', {hasText: 'Pump Study'}).click();
  await expect(dialog.locator('.pb-hub-overview .pb-hub-legend-item')).toHaveCount(5);

  await shot(page, '06-hub-overview-dark-wide');
  await page.setViewportSize({width: 700, height: 820});
  await dialog.locator('.pb-hub-overview').scrollIntoViewIfNeeded();
  await shot(page, '08-hub-overview-dark-narrow');

  // Restore light theme & wide viewport:
  await page.setViewportSize({width: 1440, height: 900});
  await page.keyboard.press('Escape');
  await page.keyboard.press('ControlOrMeta+,');
  await settings.getByRole('radio', {name: 'System'}).click();
  await page.keyboard.press('Escape');
});

test('rapid hub switching race guard: delayed Hub A response never overwrites Hub B', async () => {
  await page.locator('header.bar .pb-hub-pill').click();
  const dialog = page.getByRole('dialog', {name: 'Hubs'});
  await dialog.locator('.item-row', {hasText: 'Thermal Lab'}).click();
  await expect(dialog.locator('.detail-name')).toHaveText('Thermal Lab');
  await expect(dialog.locator('.pb-hub-overview')).toContainText('thermal.mo');

  // Slow down `hub show` for Pump Study, click Pump Study, then immediately switch back to Thermal Lab.
  slow('hub show', 2);
  await dialog.locator('.item-row', {hasText: 'Pump Study'}).click();
  await dialog.locator('.item-row', {hasText: 'Thermal Lab'}).click();
  await page.waitForTimeout(2400);
  slow('hub show', null);

  await expect(dialog.locator('.detail-name')).toHaveText('Thermal Lab');
  await expect(dialog.locator('.pb-hub-overview')).toContainText('thermal.mo');
  await expect(dialog.locator('.pb-hub-overview')).not.toContainText('summary.md');
  await page.keyboard.press('Escape');
});

test('the Hubs list: its keys are icons under their full names, the first has the focus, the arrows choose a hub', async () => {
  const pill = page.locator('header.bar .pb-hub-pill');
  await pill.click();
  const dialog = page.getByRole('dialog', {name: 'Hubs'});
  const list = dialog.getByRole('region', {name: 'Hubs', exact: true});
  await expect(list.getByRole('button', {name: 'New hub…'})).toBeFocused();
  for (const name of ['New hub…', 'Add a hub folder…', 'Connect to remote hub…']) {
    const key = list.getByRole('button', {name, exact: true});
    await expect(key).toHaveAttribute('title', name);
    await expect(key).toHaveText('');
  }

  await list.locator('.item-row', {hasText: 'Pump Study'}).click();
  await expect(dialog.locator('.detail-name')).toHaveText('Pump Study');
  await page.keyboard.press('ArrowDown');
  await expect(dialog.locator('.detail-name')).toHaveText('Thermal Lab');
  await expect(list.locator('.item-row', {hasText: 'Thermal Lab'})).toBeFocused();
  await page.keyboard.press('ArrowUp');
  await expect(dialog.locator('.detail-name')).toHaveText('Pump Study');
  await page.keyboard.press('Escape');
  await expect(dialog).toHaveCount(0);
  await expect(pill).toBeFocused();
});

test('a narrow window folds the hub list to a slim bar, which opens it over the view', async () => {
  const pill = page.locator('header.bar .pb-hub-pill');
  await pill.click();
  const dialog = page.getByRole('dialog', {name: 'Hubs'});
  const view = dialog.locator('.bay > .panel');
  const newHub = dialog.getByRole('button', {name: 'New hub…'});
  const slim = dialog.locator('.panel-slim'); // "Show Hubs", as the folded panel's own key is while it fades out
  const width = async () => (await view.boundingBox())!.width;

  // the view keeps 420 px beside the list; a window without that room folds the list. Measure the hub's own view: until
  // `hub list` answers, `.bay > .panel` is the "Select a hub" panel, which the view then replaces
  await expect(dialog.locator('.detail-name')).toBeVisible();
  await page.setViewportSize({width: 792, height: 820});
  await expect(newHub).toBeVisible();
  await expect.poll(width).toBe(420);
  await page.setViewportSize({width: 780, height: 820});
  await expect(slim).toBeVisible();
  await expect(slim).toHaveAccessibleName('Show Hubs');
  await expect(newHub).toBeHidden();
  await expect.poll(width).toBe(682); // the slim bar in the list's place: the view takes the rest, once it has slid

  // the bar opens the list over the view, which keeps its width; Escape folds it again and leaves the window open
  await slim.click();
  await expect(newHub).toBeVisible();
  expect(await width()).toBe(682);
  await shot(page, '09-hubs-list-over-view');
  await page.keyboard.press('Escape');
  await expect(newHub).toBeHidden();
  await expect(dialog).toBeVisible();
  await expect(slim).toBeFocused();

  // choosing a hub leaves the list open; a click in the view folds it
  await page.keyboard.press('Enter');
  await dialog.locator('.item-row', {hasText: 'Thermal Lab'}).click();
  await expect(dialog.locator('.detail-name')).toHaveText('Thermal Lab');
  await expect(newHub).toBeVisible();
  const box = (await view.boundingBox())!;
  await page.mouse.click(box.x + box.width - 30, box.y + box.height / 2);
  await expect(newHub).toBeHidden();

  // in a wide window it is docked, and its own key hides it
  await page.setViewportSize({width: 1440, height: 900});
  await dialog.getByRole('button', {name: 'Hide Hubs'}).click();
  await expect(newHub).toBeHidden();
  await slim.click();
  await expect(newHub).toBeVisible();
  await page.keyboard.press('Escape');
  await expect(dialog).toHaveCount(0);

  // opened in a narrow window, the bar has the focus
  await page.setViewportSize({width: 700, height: 820});
  await pill.click();
  await expect(slim).toBeFocused();
  await page.keyboard.press('Escape');
  await expect(dialog).toHaveCount(0);
  await page.setViewportSize({width: 1440, height: 900});
});

test('folding and docking the hub list keeps what is typed in the view, and a rename half written', async () => {
  const pill = page.locator('header.bar .pb-hub-pill');
  await pill.click();
  const dialog = page.getByRole('dialog', {name: 'Hubs'});
  const newHub = dialog.getByRole('button', {name: 'New hub…'});
  const narrow = async () => {
    await page.setViewportSize({width: 780, height: 820});
    await expect(newHub).toBeHidden();
  };
  const wide = async () => {
    await page.setViewportSize({width: 1440, height: 900});
    await expect(newHub).toBeVisible();
  };
  await dialog.locator('.item-row', {hasText: 'Pump Study'}).click();
  await expect(dialog.locator('.detail-name')).toHaveText('Pump Study');

  await dialog.getByRole('tab', {name: /History/}).click();
  const filter = dialog.getByRole('textbox', {name: 'Only this file or folder'});
  await filter.fill('notes/intro');
  const view = (await dialog.locator('.bay > .panel').elementHandle())!;
  for (const resize of [narrow, wide]) {
    await resize();
    await expect(filter).toHaveValue('notes/intro');
    await expect(filter).toBeFocused();
    expect(await view.evaluate(el => el.isConnected)).toBe(true); // the same element: nothing was mounted again
  }

  await dialog.getByRole('tab', {name: 'Settings'}).click();
  await dialog.getByRole('button', {name: 'Rename', exact: true}).click();
  const rename = page.getByRole('dialog', {name: 'Rename the hub'});
  const name = rename.getByRole('textbox', {name: 'Name'});
  await name.fill('Pump Stu');
  await windowFits(app, page);
  for (const resize of [narrow, wide]) {
    await resize();
    await expect(name).toHaveValue('Pump Stu');
    await expect(name).toBeFocused();
  }
  await page.keyboard.press('Escape');
  await expect(rename).toHaveCount(0);
  await page.keyboard.press('Escape');
  await expect(dialog).toHaveCount(0);
});

test('activating local hubs populates top-bar pill, Recently connected hubs peek, and scopes all 5 pages', async () => {
  await page.locator('header.bar .pb-hub-pill').click();
  const dialog = page.getByRole('dialog', {name: 'Hubs'});

  // Activate Thermal Lab first, then Pump Study so recent hubs has both!
  await dialog.locator('.item-row', {hasText: 'Thermal Lab'}).click();
  await dialog.getByRole('button', {name: 'Use this hub'}).click();
  await expect(page.locator('header.bar .pb-hub-pill')).toContainText(/Thermal Lab\s*·\s*local/);

  await dialog.locator('.item-row', {hasText: 'Pump Study'}).click();
  await dialog.getByRole('button', {name: 'Use this hub'}).click();
  await expect(page.locator('header.bar .pb-hub-pill')).toContainText(/Pump Study\s*·\s*local/);
  // the status of the hub in use stands beside its name, never among the tags
  await expect(dialog.locator('.detail-name-row').getByRole('status')).toHaveText('active');
  await expect(dialog.locator('.detail-tags').getByRole('status')).toHaveCount(0);

  await page.keyboard.press('Escape');
  await expect(dialog).toHaveCount(0);
  // GitHub at its limit: the bell says it once, not again for each hub taken into use
  await expect(page.locator('.acard.app-demo')).toBeVisible();
  await page.getByRole('button', {name: /^Notifications/}).click();
  await expect(page.getByRole('dialog', {name: 'Notifications'}).locator('li', {hasText: 'New app releases not checked'})).toHaveCount(1);
  await page.keyboard.press('Escape');
  await page.mouse.move(10, 400);
  await page.locator('header.bar .pb-hub-pill').evaluate(el => (el as HTMLElement).blur());
  await expect(page.locator('header.bar .pb-hub-peek')).toHaveCount(0);
  await shot(page, '02-topbar-local');

  // Hover top-bar Hub pill -> Recently connected hubs popover (explicitly hubs, NOT apps!).
  const pill = page.locator('header.bar .pb-hub-pill');
  await pill.hover();
  const peek = page.getByRole('region', {name: 'Recently connected hubs'});
  await expect(peek).toBeVisible();
  await expect(peek).toContainText('Recently connected hubs');
  await expect(peek).toContainText('Thermal Lab');
  await expect(peek).toContainText('Pump Study');
  await shot(page, '03-topbar-recent-peek');

  // Clicking Thermal Lab in peek switches to Thermal Lab, then switch back to Pump Study via peek.
  await peek.getByRole('button', {name: /Thermal Lab/}).click();
  await expect(pill).toContainText(/Thermal Lab\s*·\s*local/);
  await pill.hover();
  await expect(peek).toBeVisible();
  await peek.getByRole('button', {name: /Pump Study/}).click();
  await expect(pill).toContainText(/Pump Study\s*·\s*local/);

  // Escape dismisses peek cleanly (with focus in the pill or the peek: the kit leaves the key to the page otherwise).
  await pill.hover();
  await expect(peek).toBeVisible();
  await pill.focus();
  await page.keyboard.press('Escape');
  await expect(peek).toHaveCount(0);

  // 1. Apps page: Open launches Demo on `hubA`, and sessions filter to `hubA`.
  await page.keyboard.press('Alt+1');
  await expect(page.locator('.phead')).toHaveCount(0); // the hub's name stands in the top bar
  // waited for before the click: on a slow computer the window is there before the click has returned
  const opening = app.waitForEvent('window');
  await page.locator('.acard.app-demo').getByRole('button', {name: 'Open'}).click();
  const appWin = await opening;
  // its row has no folder while a hub is open: every session listed is in that hub
  await expect(page.locator('.detail-card', {hasText: 'Active sessions'}).locator('tbody tr')).toHaveCount(1);
  await expect(page.locator('.detail-card', {hasText: 'Active sessions'}).locator('tbody b')).toHaveText('Demo');
  const open = JSON.parse(cli('session', 'list', '--json')) as {project: string}[];
  expect(open.map(s => realpathSync(s.project))).toContain(realpathSync(hubA));
  await appWin.close();

  // 2. Stations page: shows Pump Study's `.pst` (`pump`) + rename/delete `.pst` file-wise.
  await page.keyboard.press('Alt+2');
  const stationsList = page.getByRole('region', {name: 'Stations'});
  await expect(stationsList).toContainText('pump');
  // Reveal folder opens the folder a station file is in, with openPath: showItemInFolder can take 25 s on a cold Linux
  await stationsList.getByRole('option', {name: /pump/}).click();
  await app.evaluate(({shell}) => {
    const g = globalThis as {openedFolders?: string[]; revealed?: string[]};
    g.openedFolders = [];
    g.revealed = [];
    shell.openPath = (async (p: string) => (g.openedFolders!.push(p), '')) as typeof shell.openPath;
    shell.showItemInFolder = ((p: string) => void g.revealed!.push(p)) as typeof shell.showItemInFolder;
  });
  await page.getByRole('button', {name: 'Reveal folder'}).click();
  await expect(page.getByRole('button', {name: 'Reveal folder'})).toBeDisabled(); // the key shows it was pressed
  await expect.poll(() => app.evaluate(() => (globalThis as {openedFolders?: string[]}).openedFolders)).toEqual([join(hubA, 'stations')]);
  expect(await app.evaluate(() => (globalThis as {revealed?: string[]}).revealed)).toEqual([]);
  await expect(page.getByRole('button', {name: 'Reveal folder'})).toBeEnabled();
  // no key makes a station (`paperboat new` does): one put in the hub is listed on the next look
  await expect(page.getByRole('button', {name: /New station/})).toHaveCount(0);
  writeFileSync(join(hubA, 'stations', 'valve.pst'), '{"station":"valve"}');
  await page.keyboard.press('Alt+1');
  await page.keyboard.press('Alt+2');
  await stationsList.getByRole('option', {name: /valve/}).click();
  // its kind is on its name, and it has no About card: its name and its file say it all
  await expect(page.locator('.bay .panel:not(.running) .detail-card-head b')).toHaveText(['Location']); // above it: Running
  await page.locator('.bay .detail-name').hover();
  // its language is on its name; that it is the hub's own, its group already says
  await expect(page.locator('.bay').getByRole('tooltip')).toHaveText('Simplicial .pst');
  await page.getByRole('button', {name: 'Rename…'}).click();
  const renDlg = page.getByRole('dialog', {name: 'Rename station'});
  await renDlg.getByRole('textbox', {name: 'New station path'}).fill('stations/valve-v2.pst');
  await windowFits(app, page);
  await renDlg.getByRole('button', {name: 'Rename'}).click();
  await expect(stationsList).toContainText('valve-v2');
  expect(existsSync(join(hubA, 'stations', 'valve-v2.pst'))).toBe(true);
  expect(existsSync(join(hubA, 'stations', 'valve.pst'))).toBe(false);

  await page.getByRole('button', {name: 'Move to trash…'}).click();
  const delDlg = page.getByRole('dialog', {name: /Move stations\/valve-v2\.pst to the trash/});
  await windowFits(app, page);
  await delDlg.getByRole('button', {name: 'Move to trash'}).click();
  await expect(stationsList).not.toContainText('valve-v2');
  expect(existsSync(join(hubA, 'stations', 'valve-v2.pst'))).toBe(false);
  const trash = join(hubA, '.paperboat', 'trash');
  expect(readdirSync(trash).map(id => existsSync(join(trash, id, 'stations', 'valve-v2.pst')))).toEqual([true]);

  // 3. Packages page: no bar of its own (the hub's name stands in the top bar); what is installed for the user is listed.
  await page.keyboard.press('Alt+3');
  await expect(page.locator('.packages-page')).not.toContainText('Pump Study');
  await expect(page.getByRole('tab', {name: /Waiting/})).toHaveCount(0); // what waits counts nowhere
  await expect(page.locator('.pp-row', {hasText: 'userkit'})).toBeVisible();

  // 4. Runtimes page: its list has no head of its own (the hub's name stands in the top bar).
  await page.keyboard.press('Alt+4');
  await expect(page.getByRole('region', {name: 'Runtimes'}).locator('.item-row').first()).toBeVisible();
  await expect(page.locator('.phead')).toHaveCount(0);

  // 5. Console page: no head of its own (the hub's name stands in the top bar), and commands run in the hub.
  await page.keyboard.press('Alt+5');
  await expect(page.locator('.console .screen')).toBeVisible();
  await expect(page.locator('.console .phead')).toHaveCount(0);
  const cmdInput = page.getByRole('textbox', {name: 'Command'});
  await cmdInput.fill('package status --json');
  await cmdInput.press('Enter');
  await expect(page.locator('.transcript .entry').last()).toContainText('userkit');
  await expect(page.locator('.transcript .entry').last()).toContainText('Pump Study');
});

test('missing local folder flags the hub and the top-bar pill', async () => {
  const movedA = `${hubA}-moved`;
  renameSync(hubA, movedA);
  try {
    // the hub in use, picked again from the recent list, is looked at again
    const pill = page.locator('header.bar .pb-hub-pill');
    await pill.hover();
    await page.mouse.move(10, 400);
    await pill.hover();
    await page
      .getByRole('region', {name: 'Recently connected hubs'})
      .getByRole('button', {name: /Pump Study/})
      .click();
    await expect(pill.locator('.pb-hub-pill-status.is-missing')).toHaveText("can't find the folder");
    await page.locator('header.bar .pb-hub-pill').click();
    const dialog = page.getByRole('dialog', {name: 'Hubs'});
    await dialog.locator('.item-row', {hasText: /Pump Study|hub-a/}).click();
    await expect(dialog).toContainText("Can't find the folder");
    await expect(dialog.getByRole('button', {name: 'Find folder…'})).toBeVisible();
    await page.keyboard.press('Escape');
    const missingPill = page.locator('header.bar .pb-hub-pill.is-missing');
    await expect(missingPill).toBeVisible();
    await expect(missingPill.locator('.pb-hub-pill-status.is-missing')).toHaveText("can't find the folder");
    // what changes packages or add-ons is the hub's or yours by the hub in use: with its folder gone it isn't run as yours
    for (const argv of [
      ['package', 'remove', 'nothing'],
      ['addon', 'remove', 'demo', 'nothing'],
    ]) {
      const r = await page.evaluate(a => (window as any).paperboat.call(a, false, () => {}), argv);
      expect(r, argv.join(' ')).toMatchObject({ok: false, error: expect.stringContaining('point it at where it is now')});
    }
  } finally {
    renameSync(movedA, hubA);
  }
});

test('remote hub connection, top-bar divider + status, isolated window launch, and zero silent fallback', async () => {
  await page.locator('header.bar .pb-hub-pill').click();
  const dialog = page.getByRole('dialog', {name: 'Hubs'});
  await windowFits(app, page); // the Hubs window
  await dialog.getByRole('button', {name: 'Connect to remote hub…'}).click();

  const conn = page.getByRole('dialog', {name: 'Connect to remote hub'});
  await conn.getByRole('textbox', {name: 'Remote hub URL'}).fill(remoteUrl);
  await windowFits(app, page);
  await conn.getByRole('textbox', {name: 'Label (optional)'}).fill('Shared Lab');
  await conn.getByLabel('Developer code (optional)').fill(shareCode);
  await conn.getByRole('textbox', {name: 'Your name'}).fill('Ada');
  listUnread = true; // at first the server can't read what it has
  await conn.getByRole('button', {name: 'Connect'}).click();
  await expect(conn).toHaveCount(0);

  // Top-bar Hub pill shows `<name> · server`; a hub that is reached says nothing beside that.
  const pill = page.locator('header.bar .pb-hub-pill');
  await expect(pill).toContainText(/Shared Lab\s*·\s*server/);
  await expect(pill).toHaveClass(/status-available/);
  await expect(pill.locator('.pb-hub-pill-status')).toHaveCount(0);
  // a remote hub's status stands beside its name too
  await expect(dialog.locator('.detail-name-row').getByRole('status')).toHaveText('available');
  await expect(dialog.locator('.detail-tags').getByRole('status')).toHaveCount(0);

  await page.keyboard.press('Escape');
  await page.mouse.move(10, 400);
  await pill.evaluate(el => (el as HTMLElement).blur());
  await expect(page.locator('header.bar .pb-hub-peek')).toHaveCount(0);
  await shot(page, '04-topbar-remote');

  // Apps page shows server apps (`Malachite`, `Simplicial`), NOT local `Demo`.
  await page.keyboard.press('Alt+1');
  await expect(page.locator('.agrid')).toContainText('Malachite');
  await expect(page.locator('.agrid')).not.toContainText('A demo app');

  // Opening Malachite opens isolated remote partition window!
  const remoteOpening = app.waitForEvent('window');
  await page.locator('.acard.app-malachite').getByRole('button', {name: 'Open'}).click();
  const remoteWin = await remoteOpening;
  await expect(remoteWin).toHaveTitle('Malachite remote');
  await remoteWin.close();

  // Stations page shows remote built-in + remote `.pst` station (`remote-rig`).
  await page.keyboard.press('Alt+2');
  await expect(page.getByRole('region', {name: 'Stations'})).toContainText('remote-rig');
  // a built-in station of the server's: no folder of its own to name, and no address on the server's loopback
  await page.getByRole('region', {name: 'Stations'}).locator('.item-row', {hasText: 'oscillator'}).click();
  await expect(page.locator('.bay .detail-name')).toHaveText('oscillator');
  await expect(page.locator('.bay')).not.toContainText(/builtin:|ws:\/\/|Location/);
  // a station that has no address there keeps its key, greyed with why
  const inSimplicial = page.locator('.bay').getByRole('button', {name: 'Open in Simplicial'});
  await expect(inSimplicial).toBeDisabled();
  await expect(inSimplicial).toHaveAttribute('title', /on the computer that has the hub/);

  // The server couldn't read what it has: the Packages page says that, not that there are none. The next look asks again.
  await page.keyboard.press('Alt+3');
  await expect(page.getByRole('region', {name: 'Packages'})).toContainText('The server could not read what it has');
  await expect(page.getByRole('region', {name: 'Packages'})).not.toContainText('No packages yet');
  listUnread = false;
  await page.keyboard.press('Alt+2');

  // Packages page shows remote `srvpkg` read-only.
  await page.keyboard.press('Alt+3');
  await expect(page.locator('.packages-page').getByText(/read-only/i)).toHaveText('Remote hub packages (read-only)'); // said once
  await expect(page.getByRole('button', {name: 'Add a package'})).toHaveCount(0);
  await expect(page.getByRole('listbox', {name: 'Packages'})).toContainText('srvpkg');
  await expect(page.getByRole('listbox', {name: 'Packages'})).not.toContainText('hosts-own'); // the host's, not the hub's
  // nothing is added from here, and the page says where it is
  await page.getByRole('tab', {name: /^Available/}).click();
  await expect(page.locator('.packages-page')).toContainText('Install them on the computer that has this hub');
  await page.getByRole('tab', {name: /^Installed/}).click();

  // Ctrl K lists what the server shares and nothing to install, nor anything of this computer's (Demo, the package userkit)
  await page.keyboard.press('ControlOrMeta+k');
  const found = page.locator('.search-row');
  await page.locator('.search input').fill('malachite');
  await expect(found.first()).toContainText('app:malachite');
  await expect(page.locator('.search-help')).not.toContainText('install');
  for (const other of ['julix', 'tank tools', 'demo', 'userkit']) {
    await page.locator('.search input').fill(other);
    await expect(page.locator('.search-group').getByText('Not installed', {exact: true})).toHaveCount(0);
    await expect(found.filter({hasText: new RegExp(`^${other}`, 'i')}), other).toHaveCount(0);
  }
  await page.locator('.search input').fill('malachite');
  const fromSearch = app.waitForEvent('window');
  await found.first().click();
  const searched = await fromSearch;
  await expect(searched).toHaveTitle('Malachite remote');
  await searched.close();

  // Runtimes page shows remote lease `srv-lease-1`.
  await page.keyboard.press('Alt+4');
  await expect(page.locator('table.held')).toContainText('malachite');
  await expect(page.locator('.held .owner small')).toHaveText('2 min'); // a hub is in use: no folder under the app
  await expect(page.locator('.backends')).toContainText('Where the server runs them');

  // Console page runs allowlisted remote command and blocks disallowed command.
  await page.keyboard.press('Alt+5');
  await expect(page.locator('.console .phead')).toHaveText('Only commands that read work here');
  const cmdInput = page.getByRole('textbox', {name: 'Command'});
  await cmdInput.fill('hub show');
  await cmdInput.press('Enter');
  await expect(page.locator('.transcript .entry').last()).toContainText('Shared Lab');

  await cmdInput.fill('app install evil');
  await cmdInput.press('Enter');
  await expect(page.locator('.transcript .entry').last()).toContainText('command is not allowed on a remote hub');

  // Zero silent fallback: lock/stop remote server -> RemoteGate blocks page and never displays local machine data!
  remoteAuthLocked = true;
  await page.keyboard.press('Alt+1');
  // Trigger health check by clicking pill -> unavailable state reflected in RemoteGate.
  await pill.click();
  await dialog.locator('.item-row', {hasText: 'Shared Lab'}).click();
  await page.keyboard.press('Escape');
  await expect(page.locator('.remote-gate')).toContainText('Sign in with your developer code to see this hub.');
  await expect(page.locator('.agrid')).toHaveCount(0);

  // Close hub returns cleanly to local machine scope.
  await page.getByRole('button', {name: 'Close hub'}).click();
  await expect(pill).toContainText('connect');
});

test('the hub in use follows what the Hub Manager does to it: renamed, then taken off the list', async () => {
  cli('hub', 'new', 'Scratch Lab', '--in', join(home, 'hub-scratch'));
  const pill = page.locator('header.bar .pb-hub-pill');
  await pill.click();
  const dialog = page.getByRole('dialog', {name: 'Hubs'});
  await dialog.locator('.item-row', {hasText: 'Scratch Lab'}).click();
  await dialog.getByRole('button', {name: 'Use this hub'}).click();
  await expect(pill).toContainText(/Scratch Lab\s*·\s*local/);

  // renamed: what is scoped to the hub names it as it is now, not as it was
  await dialog.getByRole('tab', {name: 'Settings'}).click();
  await dialog.getByRole('button', {name: 'Rename', exact: true}).click();
  const ask = page.getByRole('dialog', {name: 'Rename the hub'});
  await ask.getByRole('textbox', {name: 'Name'}).fill('Scratch Lab 2');
  await ask.getByRole('button', {name: 'Rename'}).click();
  await expect(pill).toContainText(/Scratch Lab 2\s*·\s*local/);

  // taken off the list: no hub is in use, never one that is not on the list
  await dialog.getByRole('button', {name: 'Remove from the list'}).click();
  await page
    .getByRole('dialog', {name: /off the list/})
    .getByRole('button', {name: 'Remove from the list'})
    .click();
  await expect(pill).toContainText('connect');
  expect(cli('hub', 'list', '--json')).not.toContain('Scratch Lab');
  await page.keyboard.press('Escape');
  await expect(dialog).toHaveCount(0);
});

test('a registered folder with no hub settings says it is not a hub, never that its folder is missing', async () => {
  const old = join(home, 'hub-old-name');
  const {id} = JSON.parse(cli('hub', 'new', 'Old Lab', '--in', old, '--json')) as {id: string};
  renameSync(join(old, '.paperboat'), join(old, '.malachite')); // a hub made before the settings moved
  const pill = page.locator('header.bar .pb-hub-pill');
  await pill.click();
  const dialog = page.getByRole('dialog', {name: 'Hubs'});
  const row = dialog.locator('.item-row', {hasText: 'Old Lab'}); // the name it had, kept with the list
  await expect(row).toContainText("isn't a hub");
  await expect(row).not.toContainText("can't find");
  await row.click();
  await expect(dialog.locator('.detail-card-head', {hasText: "isn't a hub"})).toBeVisible();
  await expect(dialog).not.toContainText("Can't find the folder");
  await expect(dialog).not.toContainText("can't find the folder");
  await expect(dialog.getByRole('button', {name: 'Use this hub'})).toBeDisabled();
  await shot(page, '06-not-a-hub');
  await dialog.getByRole('button', {name: 'Remove from the list'}).click();
  await page
    .getByRole('dialog', {name: /off the list/})
    .getByRole('button', {name: 'Remove from the list'})
    .click();
  await expect(row).toHaveCount(0);
  expect(cli('hub', 'list', '--json')).not.toContain(id);
  await page.keyboard.press('Escape');
});
