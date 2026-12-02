// Settings (paperboat-ui#124): the Launcher's are every app's, in settings.json through `paperboat settings`. Its old
// localStorage copies move in once; a change here lands in the file; a change made elsewhere (another app, a hand edit)
// shows here at once, no restart.

import {_electron as electron, expect, test, type ElectronApplication, type Page} from '@playwright/test';
import {execFileSync} from 'node:child_process';
import {existsSync, readFileSync, renameSync, rmSync, writeFileSync} from 'node:fs';
import {join} from 'node:path';
import {tempHome} from './home.ts';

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
  // the Launcher starts paperboatd (its pages ask for runtimes): stopped here, as launcher.spec does, or teardown waits on it
  for (const argv of [['session', 'stop', '--all'], ['daemon', 'stop']])
    try {
      execFileSync(bin, argv, {env, timeout: 15_000});
    } catch {}
  // ended outright, as update.spec does: a Launcher this file started never outlives it (on CI one left behind held the
  // worker's teardown five minutes)
  app?.process().kill();
  await Promise.race([app?.close(), new Promise(r => setTimeout(r, 15_000))]);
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
