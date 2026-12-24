// Packages › Available when an index can't be read as it should (#372), on Electron against the real CLI (build/paperboat):
// an index fetched, its remote gone, then an Update index that couldn't reach it. The page says it in plain words (offline,
// the copy from when) and never git's own, and Update index of an index another command has isn't a failure.

import {_electron as electron, expect, test, type ElectronApplication, type Page} from '@playwright/test';
import {mkdirSync, rmSync, writeFileSync} from 'node:fs';
import {join} from 'node:path';
import {execFileSync} from 'node:child_process';
import {closeLauncher, tempHome, removeHome} from './home.ts';

const here = new URL('.', import.meta.url).pathname;
const bin = process.env.PAPERBOAT_BIN || join(here, '../../../build/paperboat');
const home = tempHome('pb-indexes-');
const data = join(home, 'data'),
  remote = join(home, 'faraway');
const env = {
  ...process.env,
  PAPERBOAT_HOME: home,
  PAPERBOAT_RUNTIME_DIR: join(home, 'run'),
  PAPERBOAT_DATA_DIR: data,
  PAPERBOAT_BACKENDS: 'native',
};
const cli = (...args: string[]) => execFileSync(bin, args, {env, timeout: 30_000, stdio: 'pipe'}).toString();
const git = (...args: string[]) =>
  execFileSync('git', ['-C', remote, '-c', 'user.name=t', '-c', 'user.email=t@t', '-c', 'commit.gpgsign=false', ...args], {stdio: 'pipe'});
const shots = process.env.PAPERBOAT_SHOTS || join(here, '../test-results');
test.describe.configure({mode: 'serial'});
let app: ElectronApplication;
let page: Page;

const shoot = async (name: string) => {
  for (const theme of ['light', 'dark']) {
    await page.evaluate(t => (document.documentElement.dataset.theme = t), theme);
    await page.screenshot({path: join(shots, `${name}-${theme}.png`)}).catch(() => {});
  }
};

test.beforeAll(async () => {
  mkdirSync(data, {recursive: true});
  writeFileSync(join(data, 'apps.toml'), '');
  mkdirSync(join(remote, 'packages', 'control'), {recursive: true});
  writeFileSync(join(remote, 'index.toml'), 'paperboat-index = 1\nname = "faraway"\ndescription = "An index at the end of a network"\n');
  writeFileSync(
    join(remote, 'packages', 'control', '0.3.1.toml'),
    'paperboat-package = 1\n[package]\nname = "control"\nversion = "0.3.1"\ndescription = "Controllers and observers"\nlicense = "MIT"\n' +
      '[[addon]]\nkind = "demo-kit"\nname = "control"\nsource = { git = "https://example.invalid/control.git", tag = "v0.3.1", commit = "' +
      '0123456789abcdef'.repeat(2) +
      '01234567" }\n',
  );
  execFileSync('git', ['init', '-q', '-b', 'main', remote]);
  git('add', '-A');
  git('commit', '-q', '-m', 'one');
  cli('index', 'add', 'faraway', `file://${remote}`);
  app = await electron.launch({
    args: [join(here, '..'), ...(process.env.CI ? ['--no-sandbox', '--disable-gpu'] : [])],
    env: {...env, PAPERBOAT_BIN: bin, XDG_DATA_HOME: join(home, 'xdg')},
  });
  page = await app.firstWindow();
  await page.setViewportSize({width: 1440, height: 900});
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
  removeHome(home);
});

test("a test's home has the indexes the test gives it, and not Paperboat's live one", () => {
  expect(JSON.parse(cli('index', 'list', '--json')).map((i: {name: string}) => i.name)).toEqual(['faraway']);
});

test('the index read: its packages, no note', async () => {
  await page.getByRole('button', {name: 'Packages'}).click();
  await page.getByRole('tab', {name: /Available/}).click();
  await expect(page.locator('.pp-row', {hasText: 'control'})).toHaveCount(1);
  await expect(page.locator('.foot')).toContainText('faraway · 1 package');
  await expect(page.locator('.pp-index')).toHaveCount(0);
});

test('offline after an update that could not reach it: the copy and when, in words, and no git', async () => {
  rmSync(remote, {recursive: true, force: true});
  await page.getByRole('button', {name: 'Update index'}).click();
  await expect(page.locator('.pp-index')).toContainText("Offline: faraway's index is shown from the copy read");
  await expect(page.locator('.foot')).toContainText('faraway · offline, the copy read');
  await expect(page.locator('.pp-row', {hasText: 'control'})).toHaveCount(1); // the copy's packages are still listed
  // the toast says it as the page does, git's own words behind Details (pb#687)
  const toast = page.locator('.toast').last();
  await expect(toast).toContainText("Offline: faraway's index is shown from the copy read");
  await expect(toast.getByRole('button', {name: 'Details'})).toBeVisible();
  for (const where of ['.pp-index', '.foot', '.toast'])
    await expect(page.locator(where)).not.toContainText(/fatal|unable to access|could not fetch/);
  await shoot('packages-index-offline');
});

test('leaving Available and coming back reads the indexes again', async () => {
  await page.getByRole('tab', {name: /Installed/}).click();
  mkdirSync(remote, {recursive: true});
  await page.getByRole('tab', {name: /Available/}).click();
  await expect(page.locator('.pp-index')).toContainText("Offline: faraway's index");
});
