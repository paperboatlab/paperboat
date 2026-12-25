// Ctrl K's rows from Paperboat's list, on Electron against the real CLI (build/paperboat): the apps, the examples and
// what is not installed, each saying what a click does; the single settings and the manuals' pages; and that the list is
// asked for once, not on a key. An index of the test's own (Furuta Lab) holds a block and an example; the example's
// package comes from a folder in the test's home, so nothing is fetched. A remote hub's: hubScoped.spec.ts.

import {_electron as electron, expect, test, type ElectronApplication, type Page} from '@playwright/test';
import {execFileSync} from 'node:child_process';
import {chmodSync, mkdirSync, readFileSync, rmSync, writeFileSync} from 'node:fs';
import {join} from 'node:path';
import {closeLauncher, removeHome, tempHome} from './home.ts';

const here = new URL('.', import.meta.url).pathname;
const bin = process.env.PAPERBOAT_BIN || join(here, '../../../build/paperboat');
const home = tempHome('pb-search-');
const data = join(home, 'data'),
  index = join(home, 'furuta-lab'),
  tanks = join(home, 'tanks'),
  log = join(home, 'asked'), // each command line the Launcher runs
  older = join(home, 'older'); // there: a Paperboat with no `list`
const env = {
  ...process.env,
  PAPERBOAT_BIN: join(home, 'pb'),
  PAPERBOAT_HOME: home,
  PAPERBOAT_RUNTIME_DIR: join(home, 'run'),
  PAPERBOAT_DATA_DIR: data,
  PAPERBOAT_BACKENDS: 'native',
  PAPERBOAT_GITHUB_API: `file://${join(home, 'github')}`,
  XDG_DATA_HOME: join(home, 'xdg'),
};
const cli = (...args: string[]) => execFileSync(bin, args, {env: {...env, PAPERBOAT_BIN: bin}, timeout: 60_000}).toString();
const installed = () => (JSON.parse(cli('package', 'status', '--json')) as {packages: {name: string}[]}).packages.map(p => p.name).sort();
const lists = () =>
  readFileSync(log, 'utf8')
    .split('\n')
    .filter(line => /^list\b/.test(line)).length;

test.describe.configure({mode: 'serial'});
let app: ElectronApplication;
let page: Page;
/** A picture in each theme, the theme done moving. */
const shoot = async (name: string) => {
  for (const theme of ['dark', 'light']) {
    await page.evaluate(t => (document.documentElement.dataset.theme = t), theme);
    await page.waitForTimeout(600);
    await page.screenshot({path: join(here, `../test-results/search-list-${name}-${theme}.png`)}).catch(() => {});
  }
};

const search = async (text: string) => {
  if (!(await page.locator('.search').count())) await page.keyboard.press('ControlOrMeta+k');
  await page.locator('.search input').fill(text);
};
const row = (text: string | RegExp) => page.locator('.search-row', {hasText: text});
const heading = (name: string) => page.locator('.search-group').getByText(name, {exact: true});
const help = () => page.locator('.search-help');

test.beforeAll(async () => {
  writeFileSync(
    join(data, 'apps.toml'),
    '[[apps]]\nname = "demo"\nlabel = "Demo"\nrepo = "x/demo"\ndescription = "A page to test with"\nlaunch = "bin/serve"\nport = 27470\n' +
      '[[apps]]\nname = "pulse"\nlabel = "Pulse"\nrepo = "x/pulse"\ndescription = "Beats and rhythms"\nlaunch = "bin/serve"\nport = 27471\n',
  );
  mkdirSync(join(home, 'demo-src/bin'), {recursive: true});
  writeFileSync(join(home, 'demo-src/index.html'), '<!doctype html><title>Demo page</title>');
  writeFileSync(
    join(home, 'demo-src/bin/serve'),
    '#!/bin/sh\n[ "$1" = --port ] && set -- "$(dirname "$0")/.." "$@"\nexec python3 -m http.server "$3" --bind 127.0.0.1 --directory "$1"\n',
  );
  chmodSync(join(home, 'demo-src/bin/serve'), 0o755);

  // a package with an example of Demo's
  const about =
    'description = "Tanks to control."\n[[addon]]\nkind = "example"\nname = "tank-lab"\napp = "demo"\ndescription = "Two tanks."\n';
  mkdirSync(join(tanks, 'tank-lab'), {recursive: true});
  writeFileSync(
    join(tanks, 'paperboat-package.toml'),
    `paperboat-package = 1\n[package]\nname = "tank-tools"\nversion = "0.2.0"\n${about}source = { path = "tank-lab" }\n`,
  );
  writeFileSync(join(tanks, 'tank-lab/example.toml'), 'kind = "project"\napp = "demo"\nname = "Tank lab"\ndescription = "Two tanks."\n');
  writeFileSync(join(tanks, 'tank-lab/index.html'), '<!doctype html><title>Tank lab page</title>');

  const entry = (name: string, version: string, text: string) => {
    mkdirSync(join(index, 'packages', name), {recursive: true});
    writeFileSync(
      join(index, 'packages', name, `${version}.toml`),
      `paperboat-package = 1\n[package]\nname = "${name}"\nversion = "${version}"\n${text}`,
    );
  };
  const commit = '0123456789'.repeat(4);
  entry(
    'furuta-control',
    '0.3.1',
    'description = "Blocks to control and estimate."\n[[addon]]\nkind = "toolkit"\nname = "furuta-control"\nprovides = ["kalman", "pid"]\n' +
      `source = { git = "https://example.invalid/control.git", tag = "v0.3.1", commit = "${commit}" }\n` +
      '[[addon.blocks]]\ntype = "kalman"\nlabel = "Kalman filter"\ndescription = "Estimates a state from noisy measurements."\nalias = ["observer"]\n' +
      '[[addon.blocks]]\ntype = "pid"\nlabel = "PID controller"\ndescription = "Follows a setpoint."\n',
  );
  entry('tank-tools', '0.2.0', `${about}source = { git = "https://example.invalid/tanks.git", tag = "v0.2.0", commit = "${commit}" }\n`);
  writeFileSync(join(index, 'index.toml'), 'paperboat-index = 1\nname = "furuta-lab"\ndescription = "A test index"\n');
  cli('index', 'add', 'furuta-lab', index);
  cli('app', 'install', 'demo', '--from', join(home, 'demo-src'));

  writeFileSync(
    env.PAPERBOAT_BIN,
    [
      '#!/bin/sh',
      `echo "$*" >> "${log}"`,
      `if [ "$1" = list ] && [ -e "${older}" ]; then echo '{"error":"no command list"}'; exit 2; fi`,
      `[ "$*" = "package install tank-tools@0.2.0" ] && set -- package install --from "${tanks}"`, // in place of the network
      `exec "${bin}" "$@"\n`,
    ].join('\n'),
  );
  chmodSync(env.PAPERBOAT_BIN, 0o755);
  writeFileSync(log, '');
  writeFileSync(older, '');
  app = await electron.launch({args: [join(here, '..'), ...(process.env.CI ? ['--no-sandbox', '--disable-gpu'] : [])], env});
  page = await app.firstWindow();
  await page.setViewportSize({width: 1280, height: 820});
  await expect(page.locator('.acard.app-demo')).toBeVisible();
});

test.afterAll(async () => {
  await closeLauncher(app);
  for (const args of [
    ['session', 'stop', '--all'],
    ['daemon', 'stop'],
  ])
    try {
      cli(...args);
    } catch {}
  execFileSync('chmod', ['-R', 'u+w', home]); // a package's examples are installed read-only
  removeHome(home);
});

test('with a Paperboat that has no list, the search has what it had, and nothing is said', async () => {
  await expect.poll(lists).toBe(1);
  await search('pulse');
  await expect(heading('Not installed')).toHaveCount(0);
  await expect(row('Pulse')).toHaveCount(0);
  await search('kalman');
  await expect(page.locator('.search-row')).toHaveCount(0);
  await shoot('older');
  await search('app open');
  await expect(row('app open').first()).toBeVisible();
  await expect(page.locator('.toast')).toHaveCount(0);
  await page.keyboard.press('Escape');
  rmSync(older);
});

test('an app opens; one that is not installed is shown in Apps', async () => {
  await search('demo');
  await expect(row('Demo').first()).toBeVisible(); // asked for again as the search opened, the last time having failed
  await expect(heading('Apps')).toBeVisible();
  const asked = lists();
  const opens = app.waitForEvent('window');
  await row('Demo').first().click();
  const window = await opens;
  await window.close();

  await search('pulse');
  await expect(heading('Not installed')).toBeVisible();
  await expect(help()).toContainText('Shows it in Apps, where you install it');
  await shoot('app');
  await page.keyboard.press('Alt+3'); // behind the search, no key of the pages
  await page.keyboard.press('Enter');
  await expect(page.locator('.acard.app-pulse')).toHaveClass(/picked/);
  await search('beats');
  await search('observer');
  await page.keyboard.press('Escape');
  expect(lists(), 'not asked on a key, nor each time the search opens').toBe(asked);
});

test('what a package holds is found by its own name, and the package is installed from there', async () => {
  await search('kalman');
  await expect(row('Kalman filter')).toContainText('package furuta-control');
  await expect(help()).toContainText('Installs the package furuta-control');
  await shoot('kalman');
  await page.keyboard.press('Enter');
  const offer = page.getByRole('dialog', {name: 'Install furuta-control?'});
  await expect(offer).toContainText('Kalman filter is in the package furuta-control 0.3.1');
  await shoot('offer');
  await offer.getByRole('button', {name: 'Install', exact: true}).click();
  await expect(offer).toHaveCount(0);
  expect(installed()).toEqual(['furuta-control']);
  await expect(page.locator('.toast', {hasText: 'furuta-control'})).toHaveCount(1); // one, that says how it ended
});

test('an example that is not installed: its package first, then it opens in its app', async () => {
  await search('tank lab');
  await expect(row('Open example: tank-lab')).toContainText('package tank-tools'); // an index has no other name for it
  await expect(help()).toContainText('Installs the package tank-tools, then opens the example in Demo');
  await page.keyboard.press('Enter');
  const offer = page.getByRole('dialog', {name: 'Open tank-lab?'});
  await expect(offer).toContainText('tank-tools 0.2.0');
  const opens = app.waitForEvent('window');
  await offer.getByRole('button', {name: 'Install and open'}).click();
  const window = await opens;
  await expect(window).toHaveTitle('Tank lab page');
  await expect(offer).toHaveCount(0);
  expect(installed()).toEqual(['furuta-control', 'tank-tools']);
  await window.close();
  // paperboatd said that the list changed: it is here now, and one row opens it
  await search('tank lab');
  await expect(help()).toContainText('Opens in Demo');
  await expect(heading('Not installed')).toHaveCount(0);
  await page.keyboard.press('Escape');
});

test('a single setting opens Settings at itself, a page of the manuals the site', async () => {
  await search('nightly');
  await row('Update channel').click();
  await expect(page.getByRole('region', {name: 'Launcher'}).getByRole('radio', {name: 'Release'})).toBeFocused();
  await page.keyboard.press('Escape');
  await search('keep running');
  await expect(row('General').first()).toBeVisible();

  await app.evaluate(({shell}) => {
    const g = globalThis as {opened?: string[]};
    g.opened = [];
    shell.openExternal = (async (url: string) => void g.opened!.push(url)) as typeof shell.openExternal;
  });
  await search('capture dialog');
  await expect(heading('Guide')).toBeVisible();
  await row('Take and annotate a screenshot').click();
  await expect
    .poll(() => app.evaluate(() => (globalThis as {opened?: string[]}).opened))
    .toEqual([expect.stringMatching(/^https:\/\/paperboatlab\.org\/docs\/paperboat\/[\w.]+\/user\/screenshots\.html$/)]);
});
