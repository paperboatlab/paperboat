// Settings (paperboat-ui#124): the Launcher's are every app's, in settings.json through `paperboat settings`. Its old
// localStorage copies move in once; a change here lands in the file; a change made elsewhere (another app, a hand edit)
// shows here at once, no restart.

import {_electron as electron, expect, test, type ElectronApplication, type Page} from '@playwright/test';
import {execFileSync, spawn} from 'node:child_process';
import {existsSync, readFileSync, renameSync, writeFileSync} from 'node:fs';
import {join} from 'node:path';
import {closeLauncher, tempHome, removeHome} from './home.ts';

const here = new URL('.', import.meta.url).pathname;
const bin = process.env.PAPERBOAT_BIN || join(here, '../../../build/paperboat');
const home = tempHome('pb-settings-');
const file = join(home, 'settings.json');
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
let page: Page;
const read = () => (existsSync(file) ? JSON.parse(readFileSync(file, 'utf8')) : {});

test.beforeAll(async () => {
  app = await electron.launch({args, env});
  page = await app.firstWindow();
});

test.afterAll(async () => {
  // ended outright, as update.spec does, and first: until it is gone it can start paperboatd again (its pages ask)
  app?.process().kill();
  await closeLauncher(app);
  for (const argv of [
    ['session', 'stop', '--all'],
    ['daemon', 'stop'],
  ])
    try {
      execFileSync(bin, argv, {env, timeout: 15_000});
    } catch {}
  removeHome(home);
});

test('an old localStorage theme moves into settings.json once', async () => {
  await page.evaluate(() => localStorage.setItem('paperboat.theme', '"dark"'));
  await page.reload();
  await expect.poll(() => read().theme).toBe('dark');
  await expect(page.locator('html')).toHaveAttribute('data-theme', 'dark');
  expect(await page.evaluate(() => localStorage.getItem('paperboat.theme'))).toBeNull();
});

test('Settings › General is the kit pane: theme, size, other apps; a change lands in settings.json', async () => {
  await page.keyboard.press('ControlOrMeta+Comma');
  const settings = page.getByRole('dialog', {name: 'Settings'});
  for (const label of [
    'Interface scale',
    "When you click another app's file",
    'Where the other app opens',
    'Keep the previous app running',
  ])
    await expect(settings).toContainText(label);
  await settings.getByRole('radio', {name: 'Straight to the app'}).click();
  await expect.poll(() => read().otherFiles).toBe('app');
  await settings.getByRole('radio', {name: 'In a new window'}).click();
  await expect.poll(() => read().open).toBe('window');
  await page.keyboard.press('Escape');
});

test('a dialog open, Alt 1 to 6 leaves the page behind it as it was; closed, they choose the page', async () => {
  const on = (label: string) =>
    expect(page.getByRole('button', {name: label, exact: true, includeHidden: true})).toHaveAttribute('aria-current', 'page');
  await on('Apps');
  await page.keyboard.press('ControlOrMeta+Comma');
  const settings = page.getByRole('dialog', {name: 'Settings'});
  await expect(settings).toBeVisible();
  await page.keyboard.press('Alt+2');
  await on('Apps');
  await page.keyboard.press('Escape');
  await expect(settings).toHaveCount(0);
  await on('Apps');
  await page.keyboard.press('Alt+2');
  await on('Packages');
  await page.keyboard.press('Alt+1');
});

test('a change made elsewhere (another app, a hand edit) shows at once', async () => {
  const s = read();
  writeFileSync(`${file}.other`, JSON.stringify({...s, theme: 'light', rev: s.rev + 1}));
  renameSync(`${file}.other`, file);
  await expect(page.locator('html')).toHaveAttribute('data-theme', 'light');
});

test('a write that gets no answer in 10 s (its lock held) is killed: the page shows the file, nothing lands later', async () => {
  test.setTimeout(60_000);
  // another writer holds settings.json's lock (flock, as the CLI takes it) for 14 s
  const holder = spawn('flock', [join(home, 'settings.json.lock'), 'sleep', '14'], {stdio: 'ignore'});
  await new Promise(r => setTimeout(r, 300));
  await page.keyboard.press('ControlOrMeta+Comma');
  const settings = page.getByRole('dialog', {name: 'Settings'});
  await settings.getByRole('radio', {name: 'In this window'}).click(); // the file says window
  await expect(settings.getByRole('radio', {name: 'In this window'})).toBeChecked();
  // past 10 s and the kit's 15 s: failed, back to what the file holds
  await expect(settings.getByRole('radio', {name: 'In a new window'})).toBeChecked({timeout: 20_000});
  await new Promise(r => holder.on('exit', r)); // the lock let go: the killed write never comes after
  await new Promise(r => setTimeout(r, 1500));
  expect(read().open).toBe('window');
  await page.keyboard.press('Escape');
});
