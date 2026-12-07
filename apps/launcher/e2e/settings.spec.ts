// Settings (paperboat-ui#124): the Launcher's are every app's, in settings.json through `paperboat settings`. Its old
// localStorage copies move in once; a change here lands in the file; a change made elsewhere (another app, a hand edit)
// shows here at once, no restart.

import {_electron as electron, expect, test, type ElectronApplication, type Page} from '@playwright/test';
import {execFileSync, spawn} from 'node:child_process';
import {existsSync, readFileSync, renameSync, rmSync, writeFileSync} from 'node:fs';
import {join} from 'node:path';
import {closeLauncher, tempHome} from './home.ts';

const here = new URL('.', import.meta.url).pathname;
const bin = process.env.PAPERBOAT_BIN || join(here, '../../../build/paperboat');
const home = tempHome('pb-settings-');
const file = join(home, 'settings.json');
const env = {...process.env, PAPERBOAT_BIN: bin, PAPERBOAT_HOME: home, PAPERBOAT_RUNTIME_DIR: join(home, 'run'), PAPERBOAT_BACKENDS: 'native'};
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
  for (const argv of [['session', 'stop', '--all'], ['daemon', 'stop']])
    try {
      execFileSync(bin, argv, {env, timeout: 15_000});
    } catch {}
  rmSync(home, {recursive: true, force: true});
});

test('an old localStorage theme moves into settings.json once', async () => {
  await page.evaluate(() => localStorage.setItem('paperboat.theme', '"dark"'));
  await page.reload();
  await expect.poll(() => read().theme).toBe('dark');
  await expect(page.locator('html')).toHaveAttribute('data-theme', 'dark');
  expect(await page.evaluate(() => localStorage.getItem('paperboat.theme'))).toBeNull();
});

test('Settings › General is the kit pane: theme, size, other apps; a change lands in settings.json', async () => {
  await page.keyboard.press('Control+Comma');
  const settings = page.getByRole('dialog', {name: 'Settings'});
  for (const label of ['Interface scale', "Open other apps' files", 'Keep the previous app running']) await expect(settings).toContainText(label);
  await settings.getByRole('radio', {name: 'New window'}).click();
  await expect.poll(() => read().open).toBe('window');
  await page.keyboard.press('Escape');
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
  // (macOS has no flock(1): the same flock(2) from python3)
  const lock = join(home, 'settings.json.lock');
  const holder = process.platform === 'darwin'
    ? spawn('python3', ['-c', 'import fcntl, sys, time; f = open(sys.argv[1], "a"); fcntl.flock(f, fcntl.LOCK_EX); time.sleep(14)', lock], {stdio: 'ignore'})
    : spawn('flock', [lock, 'sleep', '14'], {stdio: 'ignore'});
  await new Promise(r => setTimeout(r, 300));
  await page.keyboard.press('Control+Comma');
  const settings = page.getByRole('dialog', {name: 'Settings'});
  await settings.getByRole('radio', {name: 'Morph in this window'}).click();   // the file says window
  await expect(settings.getByRole('radio', {name: 'Morph in this window'})).toBeChecked();
  // past 10 s and the kit's 15 s: failed, back to what the file holds
  await expect(settings.getByRole('radio', {name: 'New window'})).toBeChecked({timeout: 20_000});
  await new Promise(r => holder.on('exit', r));   // the lock let go: the killed write never comes after
  await new Promise(r => setTimeout(r, 1500));
  expect(read().open).toBe('window');
  await page.keyboard.press('Escape');
});
