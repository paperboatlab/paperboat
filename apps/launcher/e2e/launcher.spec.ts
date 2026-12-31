// The Launcher on Electron against the real CLI (build/paperboat): a home and a registry of its own, a
// demo app whose launcher serves its folder over HTTP. Native folder dialogs are answered in the main process.

import {_electron as electron, expect, test, type ElectronApplication, type Page} from '@playwright/test';
import {chmodSync, existsSync, mkdirSync, readFileSync, renameSync, rmSync, utimesSync, writeFileSync} from 'node:fs';
import {join} from 'node:path';
import {execFileSync, spawn, type ChildProcess} from 'node:child_process';
import {once} from 'node:events';
import {connect, type AddressInfo} from 'node:net';
import {createServer, type Server} from 'node:http';
import {closeLauncher, tempHome, removeHome} from './home.ts';
import {windowFits} from './windows.ts';

const here = new URL('.', import.meta.url).pathname;
const bin = process.env.PAPERBOAT_BIN || join(here, '../../../build/paperboat');
const home = tempHome('pb-launcher-');
const checkout = join(home, 'demo-src'),
  project = join(home, 'hub'),
  data = join(home, 'data');
process.env.XDG_DATA_HOME = join(home, 'xdg'); // an installed app's desktop entry lands here, never in the user's
// What the Launcher runs as the CLI: the real one, with a command held back for as long as a file named for its first
// two words says (`slow('runtime list', 4)`), so a wait that ends in a moment can be looked at.
const TABS = {installed: 'Installed', add: 'Add packages'}; // the two lists of a runtime's Packages tab, as they are named
const held = join(home, 'pb'),
  slowDir = join(home, 'slow');
const slow = (command: string, seconds: number | null) => {
  const file = join(slowDir, command.replace(/ /g, '_'));
  if (seconds === null) rmSync(file, {force: true});
  else writeFileSync(file, String(seconds));
};
// one Launcher through the steps: a failed step skips the rest instead of starting them on a fresh home
test.describe.configure({mode: 'serial'});
let app: ElectronApplication;
let page: Page;

// for people to look at, not a check: a screen that can't be captured (Xvfb without a GPU) fails nothing
const shot = (name: string) => page.screenshot({path: join(here, '../test-results', `launcher-${name}.png`)}).catch(() => {});
const answerFolder = (dir: string) =>
  app.evaluate(({dialog}, d) => {
    dialog.showOpenDialog = (async () => ({canceled: false, filePaths: [d]})) as typeof dialog.showOpenDialog;
  }, dir);

test.beforeAll(async () => {
  for (const d of [join(checkout, 'bin'), project, data, slowDir]) mkdirSync(d, {recursive: true});
  // a pull held back is never made: the test looks at the wait, not at a download
  writeFileSync(
    held,
    `#!/bin/sh\nf="${slowDir}/$1_$2"; [ "$1_$2" = package_info ] && echo "$4" >> "${slowDir}/info-calls"; [ -e "$f" ] && sleep "$(cat "$f")"\n[ "$1_$2" = runtime_pull ] && [ -e "$f" ] && exit 1\n[ "$1_$2" = runtime_list ] && [ -e "${slowDir}/engine" ] && { "${bin}" "$@" | python3 -I "${slowDir}/engine"; exit; }\nexec "${bin}" "$@"\n`,
  );
  chmodSync(held, 0o755);
  slow('runtime list', 4); // the first thing the Runtimes page asks: the first test looks at the wait
  writeFileSync(
    join(data, 'apps.toml'),
    '[[apps]]\nname = "demo"\nlabel = "Demo"\nrepo = "x/demo"\ndescription = "A demo app"\nruntimes = ["demo@1.0"]\nlaunch = "bin/serve"\nport = 27410\n',
  );
  writeFileSync(
    join(checkout, 'bin/serve'),
    '#!/bin/sh\n# no folder (the Start page): serve the demo hub anyway\n[ "$1" = --port ] && set -- "' +
      project +
      '" "$@"\n' +
      "printf '\\033[32mserving\\033[0m the demo hub\\n'\n" + // a program that prints in colour
      // slow to stop, as a real app that saves on SIGTERM: a stop still running when the next Open comes (pb#99)
      'trap "sleep 2; exit" TERM\npython3 -m http.server "$3" --bind 127.0.0.1 --directory "$1" & wait; wait\n',
  );
  chmodSync(join(checkout, 'bin/serve'), 0o755);
  writeFileSync(join(project, 'index.html'), '<title>demo hub</title>');
  // an example whose id's group (hubs/) isn't its app, as a hub is malachite's
  mkdirSync(join(home, 'examples/hubs/lab'), {recursive: true});
  writeFileSync(join(home, 'examples/hubs/lab/example.toml'), 'kind = "demo"\napp = "demo"\nname = "Lab"\ndescription = "d"\n');
  writeFileSync(join(home, 'examples/hubs/lab/index.html'), '<title>lab example</title>');
  // the demo brings a Stations group, as Simplicial does: `station list` from a fixed list, every other word echoed
  const stations = [
    ['scratchpad', 'builtin', 'cpp'],
    ['02-cart-pole', 'installed', 'cpp'],
    ['01-smart-thermostat', 'installed', 'python'],
    ['pendulum', 'installed', 'julia'],
  ].map(([name, source, language], i) => ({
    name,
    source,
    language,
    description: `the ${name} station`,
    dir: join(home, 'stations', name),
    port: 8765 + i,
  }));
  writeFileSync(
    join(checkout, 'commands.toml'),
    'cli = "bin/stations"\n' +
      [
        ['station.list', 'station list', ''],
        ['station.check', 'check', '<station>'],
        ['station.run', 'run', '<station>'],
      ]
        .map(([id, name, args]) => `[[command]]\nid = "${id}"\nname = "${name}"\nargs = "${args}"\ndesc = "${name}"\ngroup = "Stations"\n`)
        .join(''),
  );
  writeFileSync(
    join(checkout, 'bin/stations'),
    `#!/bin/sh\n[ "$1 $2" = "station list" ] && exec echo '${JSON.stringify(stations)}'\necho "stations got: $*"\n` +
      '[ "$1 $2" = "run 02-cart-pole" ] && exec sleep 300\nexit 0\n',
  );
  chmodSync(join(checkout, 'bin/stations'), 0o755);
  // julia natively is a script that keeps the names Pkg.add and Pkg.rm get, in the user's package volume; the check
  // before an add (on a scratch copy; it alone ends in exit(3)) changes nothing. While there is a file `refuse`, both the check and
  // Pkg.rm say what is in it and fail. What it has is 1.10.0, or the version in the file `newer`
  mkdirSync(join(home, 'fakebin'));
  writeFileSync(
    join(home, 'fakebin/julia'),
    `#!/bin/sh\nr='${join(home, 'refuse')}'\n[ -f "$r" ] && case "$3" in *'exit(3)'*) cat "$r"; exit 3;; *'Pkg.rm("'*) cat "$r"; exit 1;; esac\n` +
      'case "$3" in *\'exit(3)\'*) exit 0;; esac\nf="$PAPERBOAT_DEPS/added"; touch "$f"\n' +
      'case "$3" in *\'Pkg.add(Pkg.PackageSpec(name="\'*) n=${3#*name=\\"}; n=${n%%\\"*}; grep -qx "$n" "$f" || echo "$n" >> "$f";; esac\n' +
      'case "$3" in *\'Pkg.rm("\'*) n=${3#*Pkg.rm(\\"}; grep -vx "${n%%\\"*}" "$f" > "$f.t"; mv "$f.t" "$f";; esac\n' +
      `sed "s/^/PKG /;s/$/ $(cat '${join(home, 'newer')}' 2>/dev/null || echo 1.10.0)/" "$f"\n` +
      // Pkg's own word for a package it was told to develop from a folder, or add from a Git address
      'grep -qx DevPkg "$f" && echo "FROM DevPkg folder /home/me/DevPkg"\n' +
      'grep -qx GitPkg "$f" && echo "FROM GitPkg git https://example.org/GitPkg.jl.git"\nexit 0\n',
  );
  chmodSync(join(home, 'fakebin/julia'), 0o755);
  // GitHub is a folder: General's Registry.toml, DataFrames' folder in it, its repository, and Paperboat with no release
  // (the Launcher's own check asks for it, and one not answered would hold back the other asks)
  mkdirSync(join(home, 'github/repos/paperboatlab/paperboat'), {recursive: true});
  writeFileSync(join(home, 'github/repos/paperboatlab/paperboat/releases'), '[]');
  const general = join(home, 'github/repos/JuliaRegistries/General/contents');
  mkdirSync(join(general, 'D/DataFrames'), {recursive: true});
  mkdirSync(join(home, 'github/repos/JuliaData'), {recursive: true});
  writeFileSync(
    join(general, 'Registry.toml'),
    '[packages]\na93c6f00-e57d-5684-b7b6-d8193f3e46c0 = { name = "DataFrames", path = "D/DataFrames" }\n' +
      '864edb3b-99cc-5e75-8d2d-829cb0a9cfe8 = { name = "DataStructures", path = "D/DataStructures" }\n',
  );
  writeFileSync(
    join(general, 'D/DataFrames/Package.toml'),
    'name = "DataFrames"\nrepo = "https://github.com/JuliaData/DataFrames.jl.git"\n',
  );
  writeFileSync(join(general, 'D/DataFrames/Versions.toml'), '["1.9.0"]\n["1.10.0"]\n');
  writeFileSync(
    join(home, 'github/repos/JuliaData/DataFrames.jl'),
    JSON.stringify({description: 'In-memory tabular data', stargazers_count: 1845, topics: ['data', 'julia']}),
  );
  // GitHub's hourly limit used up (#104): the Apps page says when it asks again
  mkdirSync(join(home, 'cache/releases'), {recursive: true});
  writeFileSync(join(home, 'cache/releases/x_demo.ask'), JSON.stringify({limit: true, retry: Math.floor(Date.now() / 1000) + 1800}));
  app = await electron.launch({
    // CI runners: no setuid sandbox helper, no GPU under Xvfb
    args: [join(here, '..'), ...(process.env.CI ? ['--no-sandbox', '--disable-gpu'] : [])],
    env: {
      ...process.env,
      PAPERBOAT_BIN: held,
      PAPERBOAT_HOME: home,
      PAPERBOAT_RUNTIME_DIR: join(home, 'run'),
      PAPERBOAT_DATA_DIR: data,
      PAPERBOAT_BACKENDS: 'native',
      PAPERBOAT_EXAMPLES_DIR: join(home, 'examples'),
      PATH: `${join(home, 'fakebin')}:${process.env.PATH}`,
      PAPERBOAT_GITHUB_API: `file://${join(home, 'github')}`,
    },
  });
  page = await app.firstWindow();
  // a link out is recorded, never the user's browser, whichever tests run (the last one alone leaves for one)
  await app.evaluate(
    ({shell}) =>
      void (shell.openExternal = (async (url: string) =>
        void ((globalThis as {opened?: string[]}).opened ??= []).push(url)) as typeof shell.openExternal),
  );
  await page.setViewportSize({width: 1440, height: 900});
});

test.afterAll(async () => {
  const env = {...process.env, PAPERBOAT_HOME: home, PAPERBOAT_RUNTIME_DIR: join(home, 'run')};
  // the Launcher first: until it is gone it can start paperboatd again (its pages ask), then what it started
  await closeLauncher(app);
  for (const args of [
    ['session', 'stop', '--all'],
    ['daemon', 'stop'],
  ])
    try {
      execFileSync(bin, args, {env, timeout: 15_000});
    } catch {}
  removeHome(home);
});

test('runtimes: while paperboatd is asked for them, the folding paper stands beside its words', async () => {
  await page.getByRole('navigation', {name: 'Launcher pages'}).getByRole('button', {name: 'Runtimes', exact: true}).click();
  const asking = page.locator('.empty-state', {hasText: 'reading the runtimes'});
  await expect(asking.locator('.spinner')).toBeVisible();
  // it draws: the kit's turn runs (an animation that isn't `none`), in an accent that shows on the page
  expect(
    await asking
      .locator('.spinner i')
      .evaluate(e => [getComputedStyle(e).animationName, getComputedStyle(e.querySelector('b')!).backgroundColor]),
  ).toEqual(['pb-bzt', expect.stringMatching(/^rgb/)]);
  slow('runtime list', null);
  await expect(page.locator('.item-row', {hasText: 'julia'})).toBeVisible();
  await page.keyboard.press('Alt+1');
});

test("the kit's faces: the interface in Schibsted Grotesk, code in IBM Plex Mono, both bundled (paperboat-ui#140)", async () => {
  // load() resolves to the faces it loaded: none when the family isn't there, so this needs the kit's own files
  const faces = await page.evaluate(async () => ({
    body: getComputedStyle(document.body).fontFamily,
    mono: getComputedStyle(document.documentElement).getPropertyValue('--font-mono'),
    loaded: [(await document.fonts.load('13px "Schibsted Grotesk"')).length, (await document.fonts.load('13px "IBM Plex Mono"')).length],
  }));
  expect(faces.body).toMatch(/^"?Schibsted Grotesk"?,/);
  expect(faces.mono).toMatch(/^\s*"IBM Plex Mono",/);
  expect(faces.loaded).toEqual([1, 1]);
});

test('the header loads the bundled wordmark and app cards use the kit typefaces (paperboat-ui#239)', async () => {
  await expect(page).toHaveTitle('Paperboat Launcher');
  const logo = page.locator('.win > .bar .launcher-logo img');
  await expect(logo).toBeVisible();
  await expect(logo).toHaveAttribute('alt', 'Paperboat');
  await expect(logo).toHaveAttribute('src', /\/marks\/paperboat\/horizontal\.svg$/);
  await logo.evaluate((img: HTMLImageElement) => img.decode());
  await expect(logo).toHaveCSS('height', '20px');
  const svg = readFileSync(join(here, '../dist/renderer/marks/paperboat/horizontal.svg'), 'utf8');
  expect(svg).toContain('font-family:"Paperboat Wordmark";font-weight:600;src:url(data:font/woff2');
  expect(svg).toContain('>paperboat</text>');

  await expect(page.locator('.acard .an').first()).toBeVisible();
  await expect(page.locator('.acard .an').first()).toHaveCSS('font-family', /^"?Funnel Display"?,/);
  await expect(page.locator('.detail-card-head b').first()).toHaveCSS('font-family', /^"?Schibsted Grotesk"?,/);
  expect(
    await page.evaluate(async () => [
      (await document.fonts.load('400 22px "Funnel Display"')).length,
      (await document.fonts.load('600 22px "Funnel Display"')).length,
    ]),
  ).toEqual([1, 1]);
});

test('apps: install a checkout, open it in its own window, stop it', async () => {
  const card = page.locator('.acard.app-demo');
  await expect(card).toContainText('available');
  // what runs it here (runsAs): natively the host's `sleep`, whose --version is coreutils' on Linux, none on a Mac
  await expect(card).toContainText(/this computer's demo( \d+\.\d+)?/);
  // GitHub at its limit: the bell says it once, and the page has no strip for it
  await page.getByRole('button', {name: /^Notifications/}).click();
  const bell = page.getByRole('dialog', {name: 'Notifications'});
  await expect(bell.locator('li', {hasText: 'New app releases not checked'})).toHaveCount(1);
  await expect(bell).toContainText('GitHub limit reached, retrying at');
  await page.keyboard.press('Escape');
  await expect(bell).toHaveCount(0);
  await shot('apps');
  await answerFolder(checkout);
  await card.getByRole('button', {name: 'More'}).click();
  await page.getByRole('menuitem', {name: /Install from a folder/}).click();
  await expect(card).toContainText('your checkout');

  // Open asks for nothing: the app starts on its Start page, as a double click on its icon does
  const opened = app.waitForEvent('window');
  await card.getByRole('button', {name: 'Open'}).click();
  const w = await opened;
  await expect.poll(() => w.url()).toMatch(/^http:\/\/127\.0\.0\.1:27410\//);
  await expect(w).toHaveTitle('demo hub');
  // an app's window: the system's dialogs (window.paperboatShell), never the CLI (window.paperboat)
  expect(
    await w.evaluate(() => [
      typeof (window as {paperboatShell?: unknown}).paperboatShell,
      typeof (window as {paperboat?: unknown}).paperboat,
    ]),
  ).toEqual(['object', 'undefined']);
  // its folder dialog opens in the folder the page names, and one that is gone changes nothing of the answer
  await app.evaluate(({dialog}, d) => {
    dialog.showOpenDialog = (async (_w: unknown, o: Electron.OpenDialogOptions) => {
      (globalThis as {startedIn?: unknown[]}).startedIn = [
        ...((globalThis as {startedIn?: unknown[]}).startedIn ?? []),
        o.defaultPath ?? null,
      ];
      return {canceled: false, filePaths: [d]};
    }) as unknown as typeof dialog.showOpenDialog;
  }, checkout);
  for (const from of [project, join(project, 'gone'), undefined])
    expect(
      await w.evaluate(
        f =>
          (
            window as unknown as {paperboatShell: {pickFolder(title?: string, from?: string): Promise<string | null>}}
          ).paperboatShell.pickFolder('Export to', f),
        from,
      ),
    ).toBe(checkout);
  expect(await app.evaluate(() => (globalThis as {startedIn?: unknown[]}).startedIn)).toEqual([project, null, null]);

  const row = page.locator('table.table tr', {hasText: '27410/'});
  await expect(row).toBeVisible();
  await expect(card.locator('.pill')).toHaveText('running');
  await shot('apps-running');
  await row.getByRole('button', {name: 'Logs'}).click();
  // what the app printed in colour reads as its text alone
  await expect(page.getByRole('dialog').locator('pre')).toContainText('serving the demo hub');
  await windowFits(app, page);
  await page.keyboard.press('Escape');
  // the table fits its card at the least width: the page never scrolls sideways
  const size = page.viewportSize() ?? {width: 1440, height: 900};
  await page.setViewportSize({width: 960, height: 720});
  await expect.poll(() => page.locator('.bay .scroll').evaluate(e => e.scrollWidth - e.clientWidth)).toBe(0);
  await page.setViewportSize(size);
  // its last window closed, the app's server ends
  await w.close();
  await expect(page.locator('table.table tr', {hasText: '27410/'})).toHaveCount(0, {timeout: 15_000});
  await expect(page.getByText('Nothing is running.')).toBeVisible();
  await expect(card.locator('.pill')).toHaveCount(0); // installed and at rest: its keys say it
});

test('apps: closed and opened again at once, the new window works (pb#99)', async () => {
  const card = page.locator('.acard.app-demo');
  let opened = app.waitForEvent('window');
  await card.getByRole('button', {name: 'Open'}).click();
  const w = await opened;
  await expect(w).toHaveTitle('demo hub');
  await expect(card.locator('.pill')).toHaveText('running');
  // Open again before the closed window's session has stopped, or the Launcher has seen it stop
  opened = app.waitForEvent('window');
  await w.close();
  await card.getByRole('button', {name: 'Open'}).click();
  const again = await opened;
  await expect(again).toHaveTitle('demo hub');
  // the old window's stop is over: it never lands on the new server
  await again.waitForTimeout(1500);
  await again.reload();
  await expect(again).toHaveTitle('demo hub');
  await again.close();
  await expect(page.getByText('Nothing is running.')).toBeVisible({timeout: 15_000});
});

test("the Active sessions row's Open, just after its window closed: a working window too (pb#99)", async () => {
  const card = page.locator('.acard.app-demo'),
    row = page.locator('table.table tr', {hasText: '27410/'});
  let opened = app.waitForEvent('window');
  await card.getByRole('button', {name: 'Open'}).click();
  const w = await opened;
  await expect(w).toHaveTitle('demo hub');
  await expect(row).toBeVisible();
  // the row is the last poll's: its session is stopping when it is clicked
  opened = app.waitForEvent('window');
  await w.close();
  await row.getByRole('button', {name: 'Open', exact: true}).press('Enter'); // from the keys: the toasts can cover the row
  const again = await opened;
  await expect(again).toHaveTitle('demo hub');
  await again.waitForTimeout(1500);
  await again.reload();
  await expect(again).toHaveTitle('demo hub');
  await again.close();
  await expect(page.getByText('Nothing is running.')).toBeVisible({timeout: 15_000});
});

test("a hub example's row Open, just after its window closed: waits out the stop of its app, not of its group (pb#99)", async () => {
  execFileSync(bin, ['example', 'open', 'hubs/lab', '--no-open'], {
    env: {
      ...process.env,
      PAPERBOAT_HOME: home,
      PAPERBOAT_RUNTIME_DIR: join(home, 'run'),
      PAPERBOAT_DATA_DIR: data,
      PAPERBOAT_EXAMPLES_DIR: join(home, 'examples'),
      PAPERBOAT_BACKENDS: 'native',
    },
    timeout: 30_000,
  });
  const row = page.locator('table.table tr', {hasText: '27410/'}),
    key = row.getByRole('button', {name: 'Open', exact: true});
  let opened = app.waitForEvent('window');
  await key.press('Enter');
  const w = await opened;
  await expect(w).toHaveTitle('lab example');
  opened = app.waitForEvent('window');
  await w.close();
  await key.press('Enter');
  const again = await opened;
  await expect(again).toHaveTitle('lab example');
  await again.waitForTimeout(1500);
  await again.reload();
  await expect(again).toHaveTitle('lab example');
  await again.close();
  await expect(page.getByText('Nothing is running.')).toBeVisible({timeout: 15_000});
});

test('a page leaves only for the browser or mail, never navigates off itself (pb#179, pb#180)', async () => {
  await app.evaluate(({shell}) => {
    const g = globalThis as {opened?: string[]};
    g.opened = [];
    shell.openExternal = (async (url: string) => void g.opened!.push(url)) as typeof shell.openExternal;
  });
  const opened = () => app.evaluate(() => (globalThis as {opened?: string[]}).opened);
  const card = page.locator('.acard.app-demo');
  const next = app.waitForEvent('window');
  await card.getByRole('button', {name: 'Open'}).click();
  const w = await next;
  await expect(w).toHaveTitle('demo hub');
  // an app's page (notebook output in it): only http(s) and mailto reach the system
  await w.evaluate(() =>
    ['file:///etc/passwd', 'smb://host/share', 'x-custom:run', 'https://example.org/', 'mailto:a@example.org'].forEach(u => {
      window.open(u);
    }),
  );
  await expect.poll(opened).toEqual(['https://example.org/', 'mailto:a@example.org']);
  // a link elsewhere goes to the browser, the window stays; one within the app is followed
  await w.evaluate(() => void setTimeout(() => (location.href = 'https://example.org/away')));
  await expect.poll(opened).toContain('https://example.org/away');
  await w.evaluate(() => void setTimeout(() => (location.href = '/?within=1')));
  await expect.poll(() => w.url()).toBe('http://127.0.0.1:27410/?within=1');
  await w.close();
  await expect(page.getByText('Nothing is running.')).toBeVisible({timeout: 15_000});
});

test('stations: the list by source, one in detail, its keys run its commands', async () => {
  await page.keyboard.press('Alt+2');
  await expect(page.getByRole('listbox', {name: 'Built-in'})).toContainText('scratchpad');
  await expect(page.getByRole('listbox', {name: 'Installed'}).getByRole('option')).toHaveCount(3);
  await expect(page.getByRole('listbox', {name: 'Installed'})).toContainText('jl');
  // a station's mark is whole: of a text the kit's list would show two letters
  await expect(page.locator('.item-row', {hasText: '02-cart-pole'}).locator('.item-mark')).toHaveText('c++');
  await expect(page.getByRole('button', {name: 'Fetch examples'})).toHaveCount(0); // examples open from each app's Ctrl+K
  // a station's language, by the name its runtime's manifest gives (paperboat#164)
  await page.locator('.item-row', {hasText: 'pendulum'}).click();
  await page.locator('.bay .detail-name').hover();
  await expect(page.locator('.bay').getByRole('tooltip')).toContainText('Julia');
  await page.mouse.move(0, 0);
  await page.locator('.item-row', {hasText: '02-cart-pole'}).click();
  await expect(page.locator('.detail-name')).toHaveText('02-cart-pole');
  // the kit's list (paperboat-ui#158): the picked row is the listbox's selected option, raised
  await expect(page.getByRole('region', {name: 'Stations'}).getByRole('option', {selected: true})).toContainText('02-cart-pole');
  // its language and kind are on its name; its address is where it is
  await expect(page.locator('.bay').getByRole('tooltip')).toBeHidden();
  await page.locator('.bay .detail-name').hover();
  await expect(page.locator('.bay').getByRole('tooltip')).toContainText('Installed');
  await page.mouse.move(0, 0);
  await expect(page.locator('.facts2')).toContainText('ws://127.0.0.1:8766');
  // where the station's folder is: its card says Location
  await expect(page.locator('.detail-card-head b', {hasText: 'Location'})).toBeVisible();
  await expect(page.getByText('Where it is')).toHaveCount(0);
  await expect(page.getByRole('button', {name: 'Build', exact: true})).toBeVisible(); // C++ only
  await shot('stations');
  await page.getByRole('button', {name: 'Check', exact: true}).click();
  await expect(page.locator('.toast').last()).toContainText('stations got: check 02-cart-pole');
  await page.locator('.item-row', {hasText: '01-smart-thermostat'}).click();
  await expect(page.getByRole('button', {name: 'Build', exact: true})).toHaveCount(0);
  await expect(page.getByRole('button', {name: 'Uninstall…'})).toBeVisible(); // installed ones only
  await page.locator('.item-row', {hasText: 'scratchpad'}).click();
  await expect(page.getByRole('button', {name: /Uninstall/})).toHaveCount(0);
  await page.keyboard.press('Alt+1');
});

test('stations and runtimes from the keyboard alone: one Tab stop a list, the arrows choose, → reaches a row’s key', async () => {
  const detail = page.locator('.bay .detail-name');
  const focused = (row: string) => expect(page.locator('.item-row', {hasText: row})).toBeFocused();
  const tabTo = async (row: string) => {
    for (let i = 0; i < 30; i++) {
      if (await page.locator('.item-row', {hasText: row}).evaluate(e => e === document.activeElement)) return;
      await page.keyboard.press('Tab');
    }
    await focused(row);
  };
  await page.keyboard.press('Alt+2');
  await tabTo('scratchpad');
  await page.keyboard.press('Tab'); // the next group's list, and its first row: nothing is chosen by passing
  await focused('02-cart-pole');
  await expect(detail).toHaveText('scratchpad');
  await page.keyboard.press('Enter');
  await expect(detail).toHaveText('02-cart-pole');
  await page.keyboard.press('ArrowDown');
  await focused('01-smart-thermostat');
  await expect(detail).toHaveText('01-smart-thermostat');
  await page.keyboard.press('End');
  await focused('pendulum');
  await expect(detail).toHaveText('pendulum');
  await page.keyboard.press('Home');
  await expect(detail).toHaveText('02-cart-pole');
  await page.keyboard.press('Tab'); // out of the list, whatever it holds
  await expect(page.locator('.item-row:focus-within')).toHaveCount(0);

  // an engine made up, in the list alone: omc has a Download key
  writeFileSync(
    join(slowDir, 'engine'),
    'import json, sys\nd = json.load(sys.stdin)\nd["order"] = ["podman", *d["order"]]\n' +
      'for r in d["runtimes"]:\n    if r["name"] == "omc": r["backends"]["podman"] = {"usable": True, "ready": False}\n' +
      'print(json.dumps(d))\n',
  );
  await page.keyboard.press('Alt+4');
  const names = page.getByRole('region', {name: 'Runtimes'}).locator('.item-row b');
  const omc = page.locator('.item-row', {hasText: 'omc'});
  await expect(omc.getByRole('button', {name: 'Download'})).toBeVisible();
  const all = await names.allTextContents();
  await tabTo(all[0]);
  for (const name of all.slice(1)) {
    await page.keyboard.press('ArrowDown');
    await focused(name);
    await expect(detail).toContainText(name);
  }
  await page.keyboard.press('Home');
  for (let i = 0; i < all.indexOf('omc'); i++) await page.keyboard.press('ArrowDown');
  await expect(detail).toContainText('omc');
  await page.keyboard.press('ArrowRight');
  await expect(omc.getByRole('button', {name: 'Download'})).toBeFocused();
  await page.keyboard.press('ArrowLeft');
  await focused('omc');
  rmSync(join(slowDir, 'engine'));
  await page.keyboard.press('Alt+1');
});

// before the demo app is uninstalled below: its Stations page goes with it
test("a station's run: Run turns to Stop, it stands in Active sessions, and Ctrl C ends it in the Console", async () => {
  const stations = page.locator('.bay > .panel:not(.running)'); // the station's own panel; Running has a Stop of its own
  const toStation = async () => {
    await page.keyboard.press('Alt+2');
    await page.locator('.item-row', {hasText: '02-cart-pole'}).click(); // the page opens on its first station
  };
  await toStation();
  await stations.getByRole('button', {name: 'Run', exact: true}).click();
  await expect(stations.getByRole('button', {name: 'Stop', exact: true})).toBeVisible();
  await page.keyboard.press('Alt+1');
  const row = page.getByRole('row', {name: /run 02-cart-pole/});
  await expect(row.getByRole('button', {name: 'Stop'})).toBeVisible();
  await expect(row.getByRole('button', {name: 'Open'})).toHaveCount(0);
  await expect(row.getByRole('button', {name: 'Restart'})).toHaveCount(0);
  for (const theme of ['dark', 'light']) {
    await page.evaluate(t => (document.documentElement.dataset.theme = t), theme);
    await page.waitForTimeout(600); // the theme's transition, for the pictures
    await shot(`run-session-${theme}`);
    await toStation();
    await expect(stations.getByRole('button', {name: 'Stop', exact: true})).toBeVisible();
    await shot(`run-stop-${theme}`);
    await page.keyboard.press('Alt+1');
  }
  await toStation();
  await stations.getByRole('button', {name: 'Stop', exact: true}).click();
  await expect(stations.getByRole('button', {name: 'Run', exact: true})).toBeVisible();
  await page.keyboard.press('Alt+1');
  await expect(row).toHaveCount(0);

  await page.keyboard.press('Alt+5');
  const input = page.getByRole('textbox', {name: 'Command'});
  await input.fill('run 02-cart-pole');
  await input.press('Enter');
  // the newest entry of this command: Stop above ran it too, and ending it adds a `session stop` entry below
  const entry = page
    .locator('.transcript .entry')
    .filter({has: page.locator('.cmd', {hasText: '› run 02-cart-pole'})})
    .last();
  await expect(entry.locator('.d')).toBeVisible(); // the line that says it goes on, by the spinner
  // Ctrl C ends what is recorded: wait until the run has written its session
  const env = {...process.env, PAPERBOAT_HOME: home, PAPERBOAT_RUNTIME_DIR: join(home, 'run'), PAPERBOAT_DATA_DIR: data};
  await expect.poll(() => execFileSync(bin, ['session', 'list', '--json'], {env}).toString()).toContain('02-cart-pole');
  await input.press('Control+c');
  await expect(entry.locator('.d')).toHaveCount(0);
  await expect(entry.locator('.bad')).toHaveCount(0);
  await expect(entry).toContainText('stations got: run 02-cart-pole');
  await page.keyboard.press('Alt+1');
});

// What runs, on the Stations page (simplicial#1157): each entry is held by a process of its own, as a server and a
// station hold theirs in paperboatd's list
test('stations: what runs is listed by session, whoever started it, and Stop ends each', async () => {
  const holds: ChildProcess[] = [];
  const hold = async (op: 'session.hold' | 'station.hold', args: object) => {
    const script =
      "const c = require('node:net').connect(process.argv[1], () => c.write(process.argv[2] + '\\n'));" +
      "c.once('data', () => console.log('held')); c.on('close', () => process.exit())";
    const child = spawn(process.execPath, ['-e', script, join(home, 'run/control.sock'), JSON.stringify({id: 1, op, args})], {
      stdio: ['ignore', 'pipe', 'inherit'],
    });
    holds.push(child);
    await once(child.stdout!, 'data');
    return child;
  };
  const gone = (child: ChildProcess) => expect.poll(() => child.exitCode !== null || child.signalCode !== null).toBe(true);
  const started = Math.floor(Date.now() / 1000);
  try {
    const server = await hold('session.hold', {
      id: 'demo-30901',
      app: 'demo',
      project,
      port: 30901,
      url: 'http://127.0.0.1:30901/',
      log: '',
      started,
      tag: 'held-session',
    });
    const station = (port: number, name: string, more: object) => ({
      port,
      name,
      dir: join(home, 'stations', name),
      state: 'running',
      ...more,
    });
    const rig = await hold('station.hold', station(30902, 'rig', {tag: 'held-session'}));
    const bench = await hold('station.hold', station(30903, 'bench', {tag: 'hand-1', own: true}));

    await page.keyboard.press('Alt+2');
    const running = page.getByRole('region', {name: 'Running'});
    const row = (address: string) => running.getByRole('row').filter({hasText: address});
    await expect(row('127.0.0.1:30901')).toContainText('Demo');
    await expect(row('127.0.0.1:30902')).toContainText('rig');
    await expect(row('127.0.0.1:30903')).toContainText('bench');
    // its own under its session, one started in a terminal under that
    const texts = await running.getByRole('row').allTextContents();
    const at = (word: string) => texts.findIndex(t => t.includes(word));
    expect(at('30901')).toBeLessThan(at('30902'));
    expect(at('30902')).toBeLessThan(at('Started in a terminal'));
    expect(at('Started in a terminal')).toBeLessThan(at('30903'));
    for (const theme of ['dark', 'light']) {
      await page.evaluate(t => (document.documentElement.dataset.theme = t), theme);
      await page.waitForTimeout(600); // the theme's transition, for the pictures
      await shot(`stations-running-${theme}`);
    }

    await row('127.0.0.1:30902').getByRole('button', {name: 'Stop'}).click();
    await gone(rig);
    await expect(row('127.0.0.1:30902')).toHaveCount(0);
    await expect(row('127.0.0.1:30901')).toBeVisible(); // its session goes on
    await row('127.0.0.1:30903').getByRole('button', {name: 'Stop'}).click();
    await gone(bench);
    await expect(running.getByText('Started in a terminal')).toHaveCount(0);
    await row('127.0.0.1:30901').getByRole('button', {name: 'Stop'}).click();
    await gone(server);
    await expect(row('127.0.0.1:30901')).toHaveCount(0);
  } finally {
    for (const child of holds) child.kill('SIGKILL');
    await page.keyboard.press('Alt+1');
  }
});

test('a failure says why: no release to install', async () => {
  await page.locator('.acard.app-demo').getByRole('button', {name: 'More'}).click();
  await page.keyboard.press('Escape');
  execFileSync(bin, ['app', 'uninstall', 'demo'], {
    env: {...process.env, PAPERBOAT_HOME: home, PAPERBOAT_RUNTIME_DIR: join(home, 'run'), PAPERBOAT_DATA_DIR: data},
  });
  await page.keyboard.press('Alt+4');
  await page.keyboard.press('Alt+1');
  const card = page.locator('.acard.app-demo');
  await expect(card).toContainText('available');
  await card.getByRole('button', {name: 'Install'}).click();
  await expect(page.locator('.toast.failed')).toContainText(/Installing Demo: failed/);
  // the CLI said its refusal by id (src/cli/said.hpp): Learn more is that message's page in the platform's docs
  await expect(page.locator('.toast.failed').getByRole('link', {name: 'Learn more'})).toHaveAttribute(
    'href',
    /^https:\/\/paperboatlab\.org\/docs\/paperboat\/(next|\d[\w.-]*)\/help\/paperboat\.msg\.[a-z0-9-]+\.html$/,
  );
  // the bar's bell keeps it, with the start of the session from the first test
  await page.getByRole('button', {name: /^Notifications/}).click();
  const notes = page.getByRole('dialog', {name: 'Notifications'});
  await expect(notes.locator('li.failed')).toContainText('Installing Demo: failed');
  await expect(notes).toContainText('Demo started');
  await shot('notifications');
  await page.keyboard.press('Escape');
  await expect(notes).toHaveCount(0);
});

test('runtimes: the catalog, where they run, a runtime in detail', async () => {
  await page.keyboard.press('Alt+3');
  await expect(page.locator('.item-row', {hasText: 'julia'})).toBeVisible();
  await expect(page.locator('.backends')).toContainText('this computer');
  await page.locator('.item-row', {hasText: 'demo'}).click();
  await expect(page.locator('.detail-name')).toContainText('demo');
  // what only describes it shows on the name; that it is unsigned stays in view
  await expect(page.getByRole('tooltip')).toBeHidden();
  await page.locator('.detail-name').hover();
  await expect(page.getByRole('tooltip')).toContainText(/sessions|stations|commands/);
  await expect(page.locator('.detail-head .pb-name-tags > .tag')).toHaveText('unsigned');
  // the hint lies over the tabs while the pointer is on the name: move away, as a person would
  await page.mouse.move(0, 0);
  await expect(page.getByRole('tooltip')).toBeHidden();
  await page.getByRole('tab', {name: /Image/}).click();
  await expect(page.locator('.facts2')).toContainText('paperboat-runtime/0');
  // natively there is no sandbox: the card says so, and draws none of a container's checks
  const isolation = page.locator('.detail-card', {has: page.locator('.detail-card-head b', {hasText: 'Sandbox'})});
  await expect(isolation).toContainText('Runs on this computer without a sandbox');
  await expect(isolation).not.toContainText(/No network|Read-only|capabilities|not root|approve/);
  await shot('runtimes');
  await page.getByRole('tab', {name: /Events/}).click();
  // julia's packages: yours, in every folder (user scope only, 2026-12-06), then General through the CLI (a folder
  // here), an add
  await page.locator('.item-row', {hasText: 'julia'}).click();
  await page.getByRole('tab', {name: /Packages/}).click();
  await expect(page.locator('.pk')).toContainText('No packages yet. A package you add works in all your projects.');
  await expect(page.getByRole('button', {name: /Choose a folder/})).toHaveCount(0);
  await page.getByRole('tab', {name: TABS.add}).click();
  await expect(page.locator('.pk-results')).toContainText('DifferentialEquations'); // the shelf
  await expect(page.locator('.pk-heading')).toHaveText('Suggested');
  await expect(page.locator('.pk')).not.toContainText(/General|to start with|name@version|offline/); // no chips under the field
  await page.getByRole('searchbox', {name: 'Search Julia packages'}).fill('data');
  await expect(page.locator('.pk-results')).toContainText('DataStructures');
  await expect(page.locator('.pk-heading')).toHaveText(/^\d+ packages found$/);
  await expect(page.locator('.pk-results')).toContainText('For a certain version, type DataFrames@1.6');
  // an add that Julia refuses: why stands under that package's row, once, and goes as the next add starts
  const refusal = page.locator('.pk-error'),
    refuse = join(home, 'refuse');
  writeFileSync(refuse, 'CONFLICT Unsatisfiable requirements detected for package OrderedCollections\n');
  await page.locator('.pk-row', {hasText: 'DataStructures'}).getByRole('button', {name: 'Add'}).click();
  await expect(page.locator('.pk-row:has-text("DataStructures") + .pk-error')).toHaveText(
    'Unsatisfiable requirements detected for package OrderedCollections',
  );
  await expect(refusal).toHaveCount(1);
  // the box has what the command printed, once, without advice for a terminal
  await expect(page.locator('.pk-log')).toHaveText(/^checking DataStructures(?!.*checking).*OrderedCollections$/s);
  await expect(page.locator('.pk-log')).not.toContainText('the new form');
  await shot('package-refused');
  rmSync(refuse);
  await page.locator('.pk-name', {hasText: 'DataFrames'}).click();
  await expect(page.locator('.pk-card')).toContainText("from Julia's General registry");
  await expect(page.locator('.pk-card')).toContainText('In-memory tabular data');
  await expect(page.locator('.pk-card')).toContainText('1845 stars');
  await expect(page.locator('.pk-card')).toContainText('topics: data, julia');
  await expect(page.locator('.pk-card .tag').first()).toHaveText('1.10.0');
  await shot('packages');
  await page.getByRole('button', {name: 'Add DataFrames'}).click();
  await expect(page.locator('.pk-card')).toContainText('installed');
  await expect(refusal).toHaveCount(0);
  await page.getByRole('tab', {name: TABS.installed}).click();
  await expect(page.locator('.pk-pkg')).toContainText('DataFrames');
  // the list comes right under the switch: no text about where packages go or what an add reaches
  await expect(page.locator('.pk')).not.toContainText(/in every folder|reaches the network/);
  await expect(page.locator('.pk > :first-child + .pk-list')).toBeVisible();
  await expect(page.locator('.pk-log')).toContainText('DataFrames'); // what the add said, without advice for a terminal
  await expect(page.locator('.pk-log')).not.toContainText('the new form');
  // one add is one toast: the package and its version, not the command's end and paperboatd's word of it
  const said = page.locator('.toast', {hasText: 'DataFrames'});
  await expect(said).toHaveCount(1);
  await expect(said).toContainText('DataFrames added');
  await expect(said).toContainText('1.10.0');
  await expect(said).not.toContainText(/PACKAGE|julia-package/);
  // a remove that fails: why stands under the package, in the list that stays
  writeFileSync(refuse, 'the package folder is read-only\n');
  await page.getByRole('button', {name: 'Remove DataFrames'}).click();
  await expect(page.locator('.pk-pkg:has-text("DataFrames") + .pk-error')).toBeVisible();
  await expect(refusal).toHaveCount(1);
  await shot('package-not-removed');
  rmSync(refuse);
  // nothing matches; then General out of reach and its copy two days old: the sentence under the field, gone once it answers
  await page.getByRole('tab', {name: TABS.add}).click();
  const find = page.getByRole('searchbox', {name: 'Search Julia packages'});
  await find.fill('zzz');
  await expect(page.locator('.pk-results')).toHaveText('No package matches “zzz”.');
  await expect(page.locator('.pk-notice')).toHaveCount(0);
  const general = join(home, 'github/repos/JuliaRegistries'),
    old = new Date(Date.now() - 48 * 3600_000);
  renameSync(general, `${general}-away`);
  utimesSync(join(home, 'cache/registries/julia/Registry.toml'), old, old);
  await find.fill('dataframes');
  await expect(page.locator('.pk-notice')).toHaveText(/^GitHub out of reach, retrying at .+: this is the last copy of the list$/);
  await expect(page.locator('.pk-heading')).toHaveText('1 package found');
  await expect(page.locator('.pk-results')).toContainText('For a certain version, type DataFrames@1.6');
  await shot('packages-offline');
  renameSync(`${general}-away`, general);
  const backOff = join(home, 'cache/releases/.github.ask');
  // GitHub at its limit (paperboat#701): said as that, not as offline, and not asked until it ends
  const retry = Math.floor(Date.now() / 1000) + 1800;
  writeFileSync(backOff, JSON.stringify({retry, limit: true, api: `file://${join(home, 'github')}`}));
  await find.fill('data');
  await expect(page.locator('.pk-notice')).toHaveText(/^GitHub limit reached, retrying at .+: this is the last copy of the list$/);
  await shot('packages-limit');
  const copy = join(home, 'cache/registries/julia/Registry.toml');
  rmSync(copy); // no copy at all: the same two things apart
  await find.fill('dat');
  await expect(page.locator('.pk-notice')).toHaveText(/^GitHub limit reached, retrying at .+: type a package's whole name to add it$/);
  await expect(page.locator('.pk-row')).toContainText('not looked up: this adds it by name');
  rmSync(backOff); // the limit's end
  await find.fill('datafr');
  await expect(page.locator('.pk-notice')).toHaveCount(0);
  // a runtime whose registry isn't searched here: a name is typed, and nothing is said to be found
  await page.locator('.item-row', {hasText: 'python'}).click();
  await page.getByRole('tab', {name: /Packages/}).click();
  await page.getByRole('tab', {name: TABS.add}).click();
  await expect(page.locator('.pk-results')).toBeEmpty();
  await page.getByRole('searchbox', {name: 'Type a package name'}).fill('numpy');
  await expect(page.locator('.pk-row')).toContainText('numpy');
  await expect(page.locator('.pk-heading')).toHaveCount(0);

  // kernels held as apps hold them (paperboat#60), one in a deep folder, one by a long owner: at the least width and a
  // wide one, at each scale and theme, the Running panel sits inside the page, its title, owners, uptimes and keys whole
  const deep = join(home, 'a-folder-deep-enough-that-its-path-is-wider-than-the-whole-running-table-at-this-window-size');
  mkdirSync(deep);
  const held = connect(join(home, 'run', 'control.sock'));
  // the third asks for everything a policy can: natively there is no sandbox to weaken, so its tag says just that
  for (const [id, owner, policy] of [
    [1, 'julix-e2e-held', {}],
    [2, 'a-rather-long-owner-name-that-is-not-an-app-at-all-really', {}],
    [3, 'julix-e2e-open', {network: true, devices: ['/dev/null', '/dev/zero'], gpu: true, ipc_host: true, writable_project: true}],
  ] as const)
    held.write(JSON.stringify({id, op: 'acquire', args: {runtime: 'demo@1.0', mode: 'session', owner, project: deep, policy}}) + '\n');
  await page.locator('.item-row', {hasText: 'demo'}).click();
  await page.getByRole('tab', {name: /Running/}).click();
  const card = page.locator('.dbody .detail-card').first();
  await expect(card.locator('table.table tbody tr')).toHaveCount(3);
  // the bar's runtimes key counts them, and its peek has a row for each, with who uses it
  const key = page.locator('header.bar .runtimes-key > button');
  await expect(key).toHaveAccessibleName('Running runtimes: 3 sessions, running');
  await key.click();
  const peek = page.getByRole('dialog', {name: 'Runtimes'});
  await expect(peek.locator('.runtime')).toHaveCount(3);
  await expect(peek).toContainText('julix-e2e-held');
  await expect(peek.getByRole('button', {name: 'Interrupt'})).toHaveCount(3);
  await page.keyboard.press('Escape');
  await expect(peek).toHaveCount(0);
  // the rail counts no runtimes
  const item = page.getByRole('navigation', {name: 'Launcher pages'}).getByRole('button', {name: 'Runtimes', exact: true});
  await expect(item.locator('.rail-count')).toHaveCount(0);
  // the kit's .table (paperboat-ui#169): the head in muted sans over a hairline; the launcher keeps no table style of its own
  expect(
    await card
      .locator('table.table th')
      .first()
      .evaluate(e => [getComputedStyle(e).borderBottomStyle, getComputedStyle(e).fontWeight]),
  ).toEqual(['solid', '400']);
  // earlier tests' toasts sit over the panel at the least width: dismiss them, for the screenshots
  const dismiss = page.locator('.toast').getByRole('button', {name: 'Dismiss'});
  while (await dismiss.count())
    await dismiss
      .first()
      .click({timeout: 2000})
      .catch(() => {});
  const settings = page.getByRole('dialog', {name: 'Settings'});
  const pick = async (theme: string, scale: string) => {
    await page.keyboard.press('ControlOrMeta+,');
    await settings.getByRole('radio', {name: theme}).click();
    await settings.getByRole('radio', {name: new RegExp(`^${scale}`)}).click();
    await page.keyboard.press('Escape');
    await expect(settings).toHaveCount(0);
    await page.waitForTimeout(400); // the theme's cross-fade (--glide), for the screenshots
  };
  const inside = (b: {x: number; width: number} | null, o: {x: number; width: number} | null) =>
    b!.x >= o!.x && b!.x + b!.width <= o!.x + o!.width;
  for (const theme of ['Light', 'Dark'])
    for (const [scale, factor] of [
      ['Compact', 0.75],
      ['Default', 1],
      ['Large', 1.25],
    ] as const) {
      await pick(theme, scale);
      for (const width of [960, 1440]) {
        const at = `${theme} ${factor * 100} % ${width} px`;
        await page.setViewportSize({width: Math.round(width * factor), height: Math.round(900 * factor)});
        await expect.poll(() => page.evaluate(() => innerWidth), at).toBeCloseTo(width, -1);
        await expect.poll(() => page.locator('.bay .scroll').evaluate(e => e.scrollWidth - e.clientWidth), at).toBe(0); // nothing scrolls the page sideways
        expect(await page.locator('.held-wrap').evaluate(e => e.scrollWidth - e.clientWidth), at).toBe(0); // nor the table in its card
        const [c, tabs, head] = await Promise.all([card, page.locator('.bay .tabs'), card.locator('thead')].map(l => l.boundingBox()));
        expect(inside(c, tabs), `${at}: the card within the page`).toBe(true);
        expect(inside(head, c), `${at}: the table's head`).toBe(true);
        for (const row of await card.locator('tbody tr').all()) {
          const [cell, name, up, keys] = await Promise.all(
            [row.locator('td').first(), row.locator('.owner b'), row.locator('.owner time'), row.locator('.acts')].map(l =>
              l.boundingBox(),
            ),
          );
          expect([inside(name, cell), inside(up, cell), inside(keys, c)], `${at}: owner, uptime, keys`).toEqual([true, true, true]);
        }
        const tag = card.locator('tbody tr', {hasText: 'julix-e2e-open'}).locator('.tag', {hasText: 'no sandbox'});
        await expect(tag, `${at}: no sandbox`).toBeVisible();
        expect(inside(await tag.boundingBox(), c), `${at}: the tag within the card`).toBe(true);
        if (factor === 1) await shot(`runtime-running-${theme.toLowerCase()}-${width}`);
      }
    }
  await pick('System', 'Default');
  await page.setViewportSize({width: 1440, height: 900});
  held.end();
});

test('runtimes: a package just added asks for no restart; one updated or removed does', async () => {
  const restart = page.getByText('Restart a running app or notebook that still uses an old or removed package.');
  const packages = async () => {
    await page.getByRole('tab', {name: /Running/}).click();
    await page.getByRole('tab', {name: /Packages/}).click();
    await expect(page.locator('.pk-pkg', {hasText: 'DataFrames'})).toContainText('1.10.0');
    await expect(restart).toHaveCount(0);
  };
  await page.keyboard.press('Alt+3');
  await page.locator('.item-row', {hasText: 'julia'}).click();
  await packages();
  await page.getByRole('tab', {name: TABS.add}).click();
  await page.locator('.pk-row', {hasText: 'Plots'}).getByRole('button', {name: 'Add'}).click();
  await expect(page.locator('.pk-row', {hasText: 'Plots'})).toContainText('added');
  await expect(restart).toHaveCount(0);
  await page.getByRole('tab', {name: TABS.installed}).click();
  await page.getByRole('button', {name: 'Remove Plots'}).click();
  await expect(page.locator('.pk-pkg', {hasText: 'Plots'})).toHaveCount(0);
  await expect(restart).toBeVisible();
  await shot('package-removed');
  await packages();
  writeFileSync(join(home, 'newer'), '1.11.0'); // updated in a terminal, say
  await page.getByRole('button', {name: 'Reload'}).click();
  await expect(page.locator('.pk-pkg', {hasText: 'DataFrames'})).toContainText('1.11.0');
  await expect(restart).toBeVisible();
  rmSync(join(home, 'newer'));
});

test('runtimes: every other wait has the folding paper next to its words too, and it holds still under reduced motion', async () => {
  // each wait is the CLI held back (slow): the page's words for it, and the kit's spinner in the same line or key
  const waiting = (what: string, spinner: string) => page.locator(spinner).filter({hasText: what}).first();
  await page.keyboard.press('Alt+3');
  await page.locator('.item-row', {hasText: 'julia'}).click();
  await page.getByRole('tab', {name: /Packages/}).click();
  await expect(page.locator('.pk-pkg')).toContainText('DataFrames');
  // reading what is installed (Reload asks again)
  slow('package list', 4);
  await page.getByRole('button', {name: 'Reload'}).click();
  await expect(waiting('reading the packages…', '.pk-loading').locator('.spinner')).toBeVisible();
  // the kit's turn is drawn, and still under reduced motion: its animations are off, as the kit does for every spinner
  const turn = () => page.locator('.pk-loading .spinner i').evaluate(e => getComputedStyle(e).animationName);
  expect(await turn()).toBe('pb-bzt');
  await page.emulateMedia({reducedMotion: 'reduce'});
  expect(await turn()).toBe('none');
  await page.emulateMedia({reducedMotion: null});
  slow('package list', null);
  await expect(page.locator('.pk-pkg')).toContainText('DataFrames');
  // searching and reading General, adding and removing a package
  await page.getByRole('tab', {name: TABS.add}).click();
  slow('package search', 3);
  await page.getByRole('searchbox', {name: 'Search Julia packages'}).fill('data');
  await expect(waiting('searching…', '.pk-busy').locator('.spinner')).toBeVisible();
  slow('package search', null);
  await expect(page.locator('.pk-results')).toContainText('DataStructures');
  slow('package info', 3);
  await page.locator('.pk-name', {hasText: 'DataFrames'}).click();
  await expect(waiting('reading DataFrames…', '.pk-busy').locator('.spinner')).toBeVisible();
  slow('package info', null);
  await expect(page.locator('.pk-card')).toContainText('In-memory tabular data');
  await page.getByRole('searchbox', {name: 'Search Julia packages'}).fill('');
  slow('package add', 3);
  await page.locator('.pk-row', {hasText: 'Plots'}).getByRole('button', {name: 'Add'}).click();
  await expect(waiting('adding Plots…', '.pk-busy').locator('.spinner')).toBeVisible();
  slow('package add', null);
  await expect(page.locator('.pk-row', {hasText: 'Plots'})).toContainText('added');
  await page.getByRole('tab', {name: TABS.installed}).click();
  slow('package remove', 3);
  await page.getByRole('button', {name: 'Remove Plots'}).click();
  await expect(waiting('removing Plots…', '.pk-busy').locator('.spinner')).toBeVisible();
  slow('package remove', null);
  await expect(page.locator('.pk-pkg', {hasText: 'Plots'})).toHaveCount(0);

  // kernels held (stats still being read, logs and an interrupt on their way), a pull, and the unused volumes
  slow('runtime stats', 3);
  const deep = join(home, 'a-folder');
  mkdirSync(deep, {recursive: true});
  const kernels = connect(join(home, 'run', 'control.sock'));
  for (const [id, owner] of [
    [1, 'julix-e2e-held'],
    [2, 'simplicial-e2e'],
  ] as const)
    kernels.write(
      JSON.stringify({id, op: 'acquire', args: {runtime: 'demo@1.0', mode: 'session', owner, project: deep, policy: {}}}) + '\n',
    );
  await page.locator('.item-row', {hasText: 'demo'}).click();
  await page.getByRole('tab', {name: /Running/}).click();
  const rows = page.locator('table.held tbody tr');
  await expect(rows).toHaveCount(2);
  await expect(rows.first().locator('td.mono .spinner')).toHaveCount(3); // CPU, memory, processes
  slow('runtime stats', null);
  await expect(rows.first().locator('td.mono .spinner')).toHaveCount(0, {timeout: 15_000});
  slow('runtime logs', 3);
  const logs = rows.first().getByRole('button', {name: 'Logs'});
  await logs.click();
  await expect(logs).toHaveAttribute('aria-busy', 'true');
  await expect(logs.locator('.spinner')).toBeVisible();
  slow('runtime logs', null);
  await expect(page.locator('.dbody .detail-card-head', {hasText: 'Logs'})).toBeVisible();
  await expect(logs).not.toHaveAttribute('aria-busy', 'true');
  slow('runtime interrupt', 3);
  const interrupt = rows.nth(1).getByRole('button', {name: /Interrupt/});
  await interrupt.click();
  await expect(interrupt).toHaveAttribute('aria-busy', 'true');
  await expect(interrupt.locator('.spinner')).toBeVisible();
  slow('runtime interrupt', null);
  // the demo's session is a `sleep`, which the interrupt ends: its row may be gone before the key stops
  await expect(rows.locator('button[aria-busy="true"]')).toHaveCount(0, {timeout: 15_000});
  await page.getByRole('tab', {name: /Image/}).click();
  slow('runtime prune', 3);
  const prune = page.getByRole('button', {name: /Remov(e unused|ing…)/});
  await prune.click();
  await expect(prune).toHaveAttribute('aria-busy', 'true');
  await expect(prune.locator('.spinner')).toBeVisible();
  await expect(prune).toContainText('Removing…');
  slow('runtime prune', null);
  await expect(prune).toContainText('Remove unused', {timeout: 15_000});
  // what nothing here runs (no container engine in the order, and no OpenModelica) is offered no download
  const omc = page.locator('.item-row', {hasText: 'omc'});
  await omc.click();
  await expect(omc).toContainText("can't run here");
  await expect(page.getByRole('button', {name: /^Download/})).toHaveCount(0);
  // nor what runs on this computer's own program: there is nothing to fetch
  await page.locator('.item-row', {hasText: 'demo'}).click();
  await expect(page.getByRole('region', {name: 'demo 1.0'})).toBeVisible();
  await expect(page.getByRole('button', {name: /^Download/})).toHaveCount(0);
  // with a container engine (made up, in the list alone) omc has its key and its wait (held back, and never made); the
  // list is read again on coming back to the window
  writeFileSync(
    join(slowDir, 'engine'),
    'import json, sys\nd = json.load(sys.stdin)\nd["order"] = ["podman", *d["order"]]\n' +
      'for r in d["runtimes"]:\n    if r["name"] == "omc": r["backends"]["podman"] = {"usable": True, "ready": False}\n' +
      'print(json.dumps(d))\n',
  );
  await page.evaluate(() => dispatchEvent(new Event('focus')));
  slow('runtime pull', 3);
  await omc.getByRole('button', {name: 'Download'}).press('Enter');
  await expect(omc.getByRole('button', {name: 'Downloading…'})).toHaveAttribute('aria-busy', 'true');
  await expect(omc.locator('.spinner')).toBeVisible();
  slow('runtime pull', null);
  await expect(omc.getByRole('button', {name: 'Download', exact: true})).toBeVisible({timeout: 15_000});
  await omc.click();
  await expect(page.locator('.detail-head').getByRole('button', {name: 'Download', exact: true})).toBeVisible();
  rmSync(join(slowDir, 'engine'));
  kernels.end();
});

test("runtimes: an installed package chosen shows the registry's card at the bottom, read then; a folder's or Git's is never looked up", async () => {
  const env = {
    ...process.env,
    PAPERBOAT_HOME: home,
    PAPERBOAT_RUNTIME_DIR: join(home, 'run'),
    PAPERBOAT_DATA_DIR: data,
    PAPERBOAT_BACKENDS: 'native',
    PATH: `${join(home, 'fakebin')}:${process.env.PATH}`,
    PAPERBOAT_GITHUB_API: `file://${join(home, 'github')}`,
  };
  // Plots: the registry has no such package; DataStructures: it lists it but can't say more (as with no network);
  // DevPkg and GitPkg: Pkg says they came from a folder and a Git address
  for (const name of ['DataFrames', 'Plots', 'DataStructures', 'DevPkg', 'GitPkg'])
    execFileSync(bin, ['package', 'add', 'julia', name], {env, timeout: 30_000});
  const calls = join(slowDir, 'info-calls');
  rmSync(calls, {force: true});
  const asked = () => (existsSync(calls) ? readFileSync(calls, 'utf8') : '').split('\n').filter(Boolean).sort();
  await page.keyboard.press('Alt+3');
  await page.locator('.item-row', {hasText: 'julia'}).click();
  await page.getByRole('tab', {name: /Packages/}).click();
  await page.getByRole('button', {name: 'Reload'}).click();
  const pkg = (name: string) => page.locator('.pk-pkg .pk-name', {hasText: new RegExp(`^${name}$`)});
  await expect(pkg('GitPkg')).toBeVisible();
  const card = page.locator('.pk-card');
  await expect(card).toHaveCount(0);
  expect(asked(), 'nothing is looked up at load').toEqual([]);
  // found: DataFrames, read when chosen (held back), the folding paper meanwhile, then the registry's card, below the list
  slow('package info', 3);
  await pkg('DataFrames').click();
  await expect(card.locator('.pk-busy', {hasText: 'reading DataFrames…'}).locator('.spinner')).toBeVisible();
  await expect(card.locator('.pk-card-head b')).toHaveText('DataFrames');
  await expect(card.locator('.pk-card-head .tag')).toHaveText('1.10.0'); // the installed version
  await expect(card).toContainText('In-memory tabular data', {timeout: 15_000});
  await expect(card).toContainText('1845 stars');
  await expect(card.locator('.pk-installed')).toHaveText('installed');
  expect(await card.evaluate(e => e.getBoundingClientRect().top > document.querySelector('.pk-foot')!.getBoundingClientRect().top)).toBe(
    true,
  );
  await shot('installed-package-found');
  // quick switching: DataFrames, then DataStructures at once; DataFrames' answer, which comes first, never shows on it
  await pkg('DataFrames').click(); // closes
  await expect(card).toHaveCount(0);
  await page.evaluate(() => {
    const seen: string[] = [];
    (window as unknown as {seen: string[]}).seen = seen;
    new MutationObserver(() => {
      const c = document.querySelector('.pk-card');
      if (c) seen.push(`${c.querySelector('.pk-card-head b')?.textContent}|${c.querySelector('.pk-desc')?.textContent ?? ''}`);
    }).observe(document.body, {subtree: true, childList: true, characterData: true});
  });
  expect(asked(), 'the one that was chosen, once').toEqual(['DataFrames']);
  rmSync(calls, {force: true});
  slow('package info', 2);
  await pkg('Plots').click();
  await pkg('DataStructures').click();
  await expect(card.locator('.pk-card-head b')).toHaveText('DataStructures');
  await expect(card.locator('.pk-quiet')).toHaveText('no more information', {timeout: 15_000});
  const seen = await page.evaluate(() => (window as unknown as {seen: string[]}).seen);
  expect(
    seen.some(x => x.startsWith('DataStructures|')),
    'the card of the one chosen',
  ).toBe(true);
  expect(
    seen.filter(x => x.startsWith('Plots|') && seen.lastIndexOf(x) > seen.findIndex(y => y.startsWith('DataStructures|'))),
    'Plots after DataStructures was chosen',
  ).toEqual([]);
  // no network, or the registry unable to say: what is known and one quiet line, no error and no toast
  await expect(card.locator('.pk-card-head .tag')).toHaveText('1.10.0');
  await expect(page.locator('.pk-error')).toHaveCount(0);
  await expect(page.locator('.toast', {hasText: /DataStructures|no package named/})).toHaveCount(0);
  await shot('installed-package-no-information');
  // not in the registry: the same lines
  await pkg('Plots').click();
  await expect(card.locator('.pk-card-head b')).toHaveText('Plots');
  await expect(card.locator('.pk-quiet')).toHaveText('no more information', {timeout: 15_000});
  // kept for the session: what was found and "no such package" show at once now (a failure to reach it is asked again)
  slow('package info', 5);
  await pkg('DataFrames').click();
  await expect(card).toContainText('In-memory tabular data', {timeout: 1500});
  await expect(card.locator('.spinner')).toHaveCount(0);
  await pkg('Plots').click();
  await expect(card.locator('.pk-quiet')).toBeVisible({timeout: 1500});
  await expect(card.locator('.spinner')).toHaveCount(0);
  await pkg('DataStructures').click();
  await expect(card.locator('.pk-busy .spinner')).toBeVisible();
  // a folder's and a Git package: local information, where it is from, and nothing asked of any registry
  await pkg('DevPkg').click();
  await expect(card.locator('.pk-card-head b')).toHaveText('DevPkg');
  await expect(card.locator('.pk-facts')).toHaveText('from a folder: /home/me/DevPkg');
  await expect(card.locator('.pk-quiet')).toHaveText('no more information', {timeout: 1500});
  await pkg('GitPkg').click();
  await expect(card.locator('.pk-facts')).toHaveText('from Git: https://example.org/GitPkg.jl.git');
  await expect(card.locator('.spinner')).toHaveCount(0);
  slow('package info', null);
  expect(asked()).toEqual(['DataStructures', 'DataStructures', 'Plots']); // asked again where it failed; never DevPkg or GitPkg
  await shot('installed-package-folder');
  for (const name of ['Plots', 'DataStructures', 'DevPkg', 'GitPkg'])
    execFileSync(bin, ['package', 'remove', 'julia', name], {env, timeout: 30_000});
});

test('Ctrl+K reaches every command; one without arguments runs, one with them fills the Console', async () => {
  const commands = JSON.parse(
    execFileSync(bin, ['help', '--json'], {env: {...process.env, PAPERBOAT_HOME: home, PAPERBOAT_DATA_DIR: data}}).toString(),
  ) as {name: string; tui: boolean}[];
  await page.keyboard.press('ControlOrMeta+k');
  const box = page.getByRole('combobox');
  await expect(page.locator('.search-row')).toContainText(['Go to Apps', 'Hubs', 'Go to Packages', 'Documentation']); // the first steps
  await shot('search');
  for (const c of commands.filter(x => !x.tui)) {
    await box.fill(c.name);
    await expect(page.locator('.search-row').first(), c.name).toContainText(c.name, {ignoreCase: true}); // Settings
  }
  // a page's name lists the page first, before the commands that begin with that word (apps: `app list`)
  for (const name of ['Apps', 'Packages', 'Runtimes', 'Console']) {
    await box.fill(name.toLowerCase());
    await expect(page.locator('.search-row').first(), name).toContainText(`Go to ${name}`);
  }
  // a word only the sentence of a command has
  await box.fill('memory');
  await expect(page.locator('.search-row').first()).toContainText('runtime stats');
  await expect(page.locator('.search-help')).toContainText('CPU, memory and processes of an instance.');
  await box.fill('pkg'); // another word for it
  await expect(page.locator('.search-row').first()).toContainText('package add');
  await shot('search-word');
  // beside Enter: a command that takes something more is filled in, the others run
  const keys = page.locator('.search-foot');
  await box.fill('pkg add');
  await expect(page.locator('.search-row').first()).toContainText('package add');
  await expect(keys).toContainText('fill in');
  await box.fill('about');
  await expect(page.locator('.search-row').first()).toContainText('about');
  await expect(keys).toContainText('run');
  // Tab keeps the picked row's heading alone, its name in the field, and again shows them all
  await box.fill('list');
  const rows = page.getByRole('dialog').getByRole('option'),
    headings = page.locator('.search-group');
  await expect(rows.first()).toContainText('list');
  await expect.poll(() => headings.count()).toBeGreaterThan(1);
  const first = (await headings.first().textContent()) ?? '';
  const all = await rows.count();
  await page.keyboard.press('Tab');
  await expect(page.locator('.search-scope')).toHaveText(first);
  expect(await rows.count()).toBeLessThan(all);
  await page.keyboard.press('Tab');
  await expect(rows).toHaveCount(all);
  // a page says what it is for
  await box.fill('');
  await expect(page.locator('.search-help')).toContainText('Open, install and update your apps.');
  await box.fill('app open');
  await page.keyboard.press('Enter');
  await expect(page.getByRole('textbox', {name: 'Command'})).toHaveValue('app open ');
  await shot('console');
  // what was chosen comes back, before the first steps
  await page.keyboard.press('ControlOrMeta+k');
  await expect(page.locator('.search-group')).toHaveText(['Lately', 'First steps']);
  await expect(page.locator('.search-row').first()).toContainText('app open');
  await shot('search-lately');
  await page.keyboard.press('Escape');
});

test('console: a command line with completion, the CLI words back', async () => {
  const input = page.getByRole('textbox', {name: 'Command'});
  await input.fill('app li');
  await expect(page.getByRole('option', {selected: true})).toContainText('app list');
  await input.press('Tab');
  await expect(input).toHaveValue('app list');
  await input.press('Enter');
  await expect(page.locator('.transcript .entry').last()).toContainText(/demo\s+available/);
  await input.fill('app open nope');
  await input.press('Enter');
  await expect(page.locator('.transcript .entry').last()).toContainText('no app named nope');
  await shot('console-run');
});

test('about: the versions, from the rail foot', async () => {
  const version = execFileSync(bin, ['--version'])
    .toString()
    .trim()
    .replace(/^paperboat /, '');
  await page.getByRole('button', {name: 'About', exact: true}).click();
  const about = page.getByRole('dialog', {name: 'About'});
  await expect(about).toContainText(`Version ${version}`);
  await expect(about).toContainText(`Launcher ${version}`); // the CLI's (pb#145)
  await expect(about).toContainText('Electron');
  await expect(about).not.toContainText(/CodeMirror|uPlot|KaTeX|xyflow/); // only what this build ships
  await windowFits(app, page);
  await shot('about');
  await page.keyboard.press('Escape');
  await expect(about).toHaveCount(0);
});

test('help: the rail foot and F1 with nothing focused open the manual on the site (pb#62)', async () => {
  await app.evaluate(({shell}) => {
    const g = globalThis as {opened?: string[]};
    g.opened = [];
    shell.openExternal = (async (url: string) => void g.opened!.push(url)) as typeof shell.openExternal;
  });
  const opened = () => app.evaluate(() => (globalThis as {opened?: string[]}).opened);
  const blur = () => page.evaluate(() => (document.activeElement as HTMLElement | null)?.blur());
  await page.getByRole('button', {name: 'Help', exact: true}).click();
  await expect.poll(opened).toHaveLength(1);
  await blur(); // the Help button is in the rail, whose own page F1 would open (the next test)
  await page.keyboard.press('F1');
  await expect.poll(opened).toHaveLength(2);
  // this version's manual, or the site's default one (offline, or a version the site didn't build)
  for (const url of (await opened())!) expect(url).toMatch(/^https:\/\/paperboatlab\.org\/paperboat\/((v[\w.-]+|dev)\/)?$/);

  // the site's sites.json, as the main process reads it: this version built, then listed without docs, then unreachable
  const version = execFileSync(bin, ['--version'])
    .toString()
    .trim()
    .replace(/^paperboat /, '');
  const want = version.endsWith('-dev') ? 'dev' : `v${version}`;
  const site = (entry: object | null) =>
    app.evaluate(({}, entry) => {
      globalThis.fetch = (async () => {
        if (!entry) throw new Error('offline');
        return {json: async () => [{site: 'paperboat', versions: [entry]}]};
      }) as unknown as typeof fetch;
    }, entry);
  const help = async () => {
    const n = (await opened())!.length;
    await blur();
    await page.keyboard.press('F1');
    await expect.poll(async () => (await opened())!.length).toBe(n + 1);
    return (await opened())!.at(-1);
  };
  await site({version: want, status: 'ok', url: `paperboat/${want}/`});
  expect(await help()).toBe(`https://paperboatlab.org/paperboat/${want}/`);
  await site({version: want, url: 'https://github.com/paperboatlab/paperboat'}); // a tag without docs/ (site build.py)
  expect(await help()).toBe('https://paperboatlab.org/paperboat/');
  await site(null);
  expect(await help()).toBe('https://paperboatlab.org/paperboat/');
});

test('help: F1 in the rail, a page or a dialog opens its page in the Interface reference, at the docs of this version', async () => {
  await app.evaluate(({shell}) => {
    const g = globalThis as {opened?: string[]};
    g.opened = [];
    shell.openExternal = (async (url: string) => void g.opened!.push(url)) as typeof shell.openExternal;
  });
  const opened = () => app.evaluate(() => (globalThis as {opened?: string[]}).opened!);
  // a checkout's build opens the next docs; a release's, its own version's (scripts/page.ts)
  const at = (id: string) =>
    new RegExp(`^https://paperboatlab\\.org/docs/launcher/(next|\\d[\\w.-]*)/help/${id.replace(/\./g, '\\.')}\\.html$`);
  const f1 = async (id: string) => {
    const n = (await opened()).length;
    await page.keyboard.press('F1');
    await expect.poll(async () => (await opened()).length).toBe(n + 1);
    expect((await opened()).at(-1)).toMatch(at(id));
  };
  await page.getByRole('button', {name: 'Apps', exact: true}).click(); // to the Apps page, the focus on its button in the rail
  await f1('launcher.panel.rail');
  await page.locator('main.pages').locator('button, input, [tabindex]').first().focus();
  await f1('launcher.page.apps');
  await page.keyboard.press('ControlOrMeta+,');
  const settings = page.getByRole('dialog', {name: 'Settings'});
  await expect(settings).toBeVisible();
  await settings.getByRole('radio').first().focus();
  await f1('launcher.dialog.settings');
  await page.keyboard.press('Escape');
  await expect(settings).toHaveCount(0);

  // a page of the guide, from Ctrl K: the docs site too, while the Launcher has no docs window of its own
  const n = (await opened()).length;
  await page.keyboard.press('ControlOrMeta+k');
  await page.getByRole('combobox').fill('go back to an earlier version');
  await page.getByRole('option', {name: /Go back to an earlier version/}).click();
  await expect.poll(async () => (await opened()).length).toBe(n + 1);
  expect((await opened()).at(-1)).toMatch(/^https:\/\/paperboatlab\.org\/docs\/paperboat\/(next|\d[\w.-]*)\/guides\/hubs\/history\.html$/);
});

// QA of 0.6.0, N5 and N9: the Launcher grants its own window without a picker (displayMedia.ts), so its capture dialog
// says so, never "Your browser asks first"; Capture has the focus, so Enter captures instead of closing it
test('Screenshot and annotate, from Ctrl K: only this window, no browser prompt; Enter is Capture', async () => {
  await page.keyboard.press('ControlOrMeta+k');
  await page.getByRole('combobox').fill('screenshot and annotate');
  await page.keyboard.press('Enter');
  const dialog = page.getByRole('dialog', {name: 'Screenshot'});
  await expect(dialog).toBeVisible();
  await expect(dialog).toContainText('Only this window is captured');
  await expect(dialog).not.toContainText('Your browser asks first');
  await expect(dialog.getByRole('button', {name: /^Capture/})).toBeFocused();
  await page.keyboard.press('Escape');
  await expect(dialog).toHaveCount(0);
});

test('settings: the theme, the channel and the keys, from the rail foot or Ctrl+,', async () => {
  await page.getByRole('button', {name: 'Settings', exact: true}).click();
  const settings = page.getByRole('dialog', {name: 'Settings'});
  await settings.getByRole('radio', {name: 'Dark'}).click();
  await expect(page.locator('html')).toHaveAttribute('data-theme', 'dark');
  await shot('settings-general');
  await settings.getByRole('button', {name: 'Launcher'}).click();
  await expect(settings.getByRole('radiogroup', {name: 'Update channel'})).toBeVisible();
  await settings.getByRole('button', {name: 'Shortcuts'}).click();
  await expect(settings).toContainText(process.platform === 'darwin' ? '⌘ K' : 'Ctrl K'); // the kit's describe: ⌘ on a Mac
  await windowFits(app, page);
  await shot('settings-shortcuts');
  await page.keyboard.press('Escape');
  await expect(settings).toHaveCount(0);
  await page.keyboard.press('ControlOrMeta+,');
  await settings.getByRole('radio', {name: 'System'}).click();
  await page.keyboard.press('Escape');
});

test('settings: the interface scale zooms the window, its keys stay in sight', async () => {
  await page.setViewportSize({width: 1366, height: 768});
  // earlier tests' toasts (a failed one stays) sit over the dialog at this size: dismiss them first
  const dismiss = page.locator('.toast').getByRole('button', {name: 'Dismiss'});
  while (await dismiss.count())
    await dismiss
      .first()
      .click({timeout: 2000})
      .catch(() => {}); // some leave on their own meanwhile
  await expect(page.locator('.toast')).toHaveCount(0);
  await page.keyboard.press('ControlOrMeta+,');
  const settings = page.getByRole('dialog', {name: 'Settings'});
  const zoom = () => app.evaluate(({BrowserWindow}) => BrowserWindow.getAllWindows()[0].webContents.getZoomFactor());
  for (const [name, factor] of [
    ['Large', 1.25],
    ['Compact', 0.75],
    ['Default', 1],
  ] as const) {
    await settings.getByRole('radio', {name: new RegExp(`^${name}`)}).click();
    await expect.poll(zoom).toBeCloseTo(factor);
    await expect(page.locator('html')).not.toHaveAttribute('style', /zoom/); // the window zooms, not CSS
    // and its least width with it: the page never lays out narrower than at Default
    expect(await app.evaluate(({BrowserWindow}) => BrowserWindow.getAllWindows()[0].getMinimumSize()[0])).toBe(Math.round(960 * factor));
    await page.keyboard.press('Escape');
    if (process.platform !== 'darwin') {
      const keys = page.locator('.window-keys').boundingBox(),
        width = await page.evaluate(() => innerWidth);
      expect((await keys)!.x + (await keys)!.width).toBeLessThanOrEqual(width);
    }
    await shot(`scale-${factor * 100}`);
    await page.keyboard.press('ControlOrMeta+,');
  }
  await page.keyboard.press('Escape');
  await page.setViewportSize({width: 1440, height: 900});
});

test('window keys: the bar is the title bar, its keys act on the window', async () => {
  await expect(page.locator('html')).toHaveAttribute('data-window', process.platform);
  if (process.platform === 'darwin') return void (await expect(page.locator('.window-keys')).toHaveCount(0));
  // Xvfb has no window manager to maximize: the window's own methods say what was asked
  await app.evaluate(({BrowserWindow}) => {
    const w = BrowserWindow.getAllWindows()[0];
    const asked: string[] = ((globalThis as {asked?: string[]}).asked = []);
    let max = false;
    w.isMaximized = () => max;
    w.maximize = () => void (asked.push('maximize'), (max = true), w.emit('maximize'));
    w.unmaximize = () => void (asked.push('unmaximize'), (max = false), w.emit('unmaximize'));
  });
  const keys = page.getByRole('group', {name: 'Window'});
  await keys.getByRole('button', {name: 'Maximize'}).click();
  await expect(keys.getByRole('button', {name: 'Restore'})).toBeVisible();
  await keys.getByRole('button', {name: 'Restore'}).click();
  await expect(keys.getByRole('button', {name: 'Maximize'})).toBeVisible();
  await page.locator('.frame > .bar .launcher-logo').dblclick();
  expect(await app.evaluate(() => (globalThis as {asked?: string[]}).asked)).toEqual(['maximize', 'unmaximize', 'maximize']);
});

test("a redirect off an app's origin goes nowhere (pb#180)", async () => {
  // the app redirects /away to another origin, which counts what reaches it
  let reached = 0;
  // ports the system gives: a fixed one in its range can be an outgoing connection's, and then nothing can listen on it
  const serve = async (s: Server) => {
    s.listen(0, '127.0.0.1');
    await once(s, 'listening');
    return `http://127.0.0.1:${(s.address() as AddressInfo).port}/`;
  };
  const elsewhere = createServer((_q, r) => void (reached++, r.end('elsewhere')));
  const other = await serve(elsewhere);
  const appServer = createServer((q, r) =>
    q.url === '/away' ? r.writeHead(302, {location: other}).end() : r.end('<title>redirector</title>'),
  );
  const url = await serve(appServer);
  try {
    const next = app.waitForEvent('window');
    await page.evaluate(
      u => (window as unknown as {paperboat: {openWindow: (u: string, t: string) => void}}).paperboat.openWindow(u, 'redirector'),
      url,
    );
    const w = await next;
    await expect(w).toHaveTitle('redirector');
    await w.evaluate(() => void setTimeout(() => (location.href = '/away'))); // within the app: followed, its redirect isn't
    await w.waitForTimeout(1500);
    expect(reached).toBe(0);
    expect(await app.evaluate(({BrowserWindow}) => BrowserWindow.getAllWindows().map(x => x.webContents.getURL()))).toContain(url);
    await w.close();
  } finally {
    elsewhere.close();
    appServer.close();
  }
});

// last: it leaves Playwright waiting on a denied navigation, and reloads the Launcher's page
test("the Launcher's window stays on its page; the bridge answers only that page (pb#180)", async () => {
  const launcherUrl = page.url();
  await page.evaluate(() => void setTimeout(() => (location.href = 'http://127.0.0.1:27410/')));
  await expect.poll(() => app.evaluate(() => (globalThis as {opened?: string[]}).opened?.at(-1))).toBe('http://127.0.0.1:27410/'); // to the browser
  expect(await app.evaluate(({BrowserWindow}) => BrowserWindow.getAllWindows()[0].webContents.getURL())).toBe(launcherUrl);
  // a page elsewhere in its window (loaded by the main process, so no navigation to deny) keeps the preload's bridge
  await app.evaluate(({BrowserWindow}) => BrowserWindow.getAllWindows()[0].loadURL('data:text/html,<title>elsewhere</title>'));
  await expect(page).toHaveTitle('elsewhere');
  const call = (argv: string[]) =>
    (window as unknown as {paperboat: {call: (a: string[], j: boolean, l: () => void) => Promise<unknown>}}).paperboat.call(
      argv,
      true,
      () => {},
    );
  expect(
    await page.evaluate(call, ['app', 'list']).then(
      () => 'answered',
      (e: Error) => e.message,
    ),
  ).toContain('not for this page');
  await app.evaluate(({BrowserWindow}, u) => BrowserWindow.getAllWindows()[0].loadURL(u), launcherUrl);
  expect(
    await page.evaluate(call, ['app', 'list']).then(
      () => 'answered',
      (e: Error) => e.message,
    ),
  ).toBe('answered');
});
