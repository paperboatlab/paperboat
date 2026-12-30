// The Console on Electron against the real CLI and paperboatd: what is run elsewhere on this computer shows in it as it
// happens, with who started it and how it ended, what is typed in it stands between as "you", and only once.

import {_electron as electron, expect, test, type ElectronApplication, type Page} from '@playwright/test';
import {mkdirSync, writeFileSync} from 'node:fs';
import {join} from 'node:path';
import {execFileSync} from 'node:child_process';
import {closeLauncher, tempHome, removeHome} from './home.ts';

const here = new URL('.', import.meta.url).pathname;
const bin = process.env.PAPERBOAT_BIN || join(here, '../../../build/paperboat');
const home = tempHome('pb-console-');
const env = {
  ...process.env,
  PAPERBOAT_HOME: home,
  PAPERBOAT_RUNTIME_DIR: join(home, 'run'),
  PAPERBOAT_DATA_DIR: join(home, 'data'),
  PAPERBOAT_BACKENDS: 'native',
  XDG_DATA_HOME: join(home, 'xdg'),
  HOME: join(home, 'user'),
};
/** `paperboat …` from a terminal (or `from` an app), whether it succeeds or not. */
const cli = (args: string[], from = '') => {
  try {
    return execFileSync(bin, args, {env: {...env, PAPERBOAT_FROM: from}, timeout: 30_000, stdio: 'pipe'}).toString();
  } catch (e) {
    return String((e as {stdout?: Buffer}).stdout);
  }
};
// (a running one answers with its version and pid, no `running`)
const running = () => JSON.parse(cli(['daemon', 'status', '--json'])).running !== false;
test.describe.configure({mode: 'serial'});
let app: ElectronApplication;
let page: Page;

const shot = (name: string) => page.screenshot({path: join(here, '../test-results', `console-${name}.png`)}).catch(() => {});
const log = () => page.getByRole('log', {name: 'What Paperboat does'});
const entry = (command: string) =>
  log()
    .locator('.entry')
    .filter({hasText: `› ${command}`});
const type = async (command: string) => {
  const input = page.getByRole('textbox', {name: 'Command'});
  await input.fill(command);
  await input.press('Enter');
};

test.beforeAll(async () => {
  mkdirSync(join(home, 'user'));
  app = await electron.launch({
    args: [join(here, '..'), ...(process.env.CI ? ['--no-sandbox', '--disable-gpu'] : [])],
    env: {...env, PAPERBOAT_BIN: bin},
  });
  page = await app.firstWindow();
  await page.getByRole('navigation').getByRole('button', {name: 'Console', exact: true}).click();
  await expect.poll(running).toBe(true); // the Launcher starts it, and follows it
  await expect(log()).toBeVisible();
});

test.afterAll(async () => {
  await closeLauncher(app);
  cli(['daemon', 'stop']);
  removeHome(home);
});

test('what a terminal and an app do shows as it happens, with who and how it ended; a look shows nothing', async () => {
  cli(['app', 'list']);
  cli(['hub', 'new', 'Lab', '--in', join(home, 'user/Lab')]);
  await expect(entry('hub new Lab').locator('.who').first()).toHaveText('terminal');
  await expect(entry('hub new Lab').locator('.ok')).toContainText('✓');
  await expect(entry('hub new Lab').locator('time')).toHaveText(/^\d\d:\d\d:\d\d$/);
  await expect(entry('app list')).toHaveCount(0);

  cli(['app', 'install', 'nothing'], 'julix');
  await expect(entry('app install nothing').locator('.who').first()).toHaveText('Julix');
  await expect(entry('app install nothing').locator('.bad')).toContainText('✗');
  await expect(entry('app install nothing').locator('.bad')).toContainText('nothing');
  // a screen reader is told how each ended, not every line
  await expect(log()).toHaveAttribute('aria-live', 'off');
  await expect(page.locator('.console .pb-said')).toContainText('app install nothing: ✗');
});

test('what is typed here is “you”, told once, and a look shows its answer', async () => {
  await type('app list');
  await expect(entry('app list').locator('.who').first()).toHaveText('you');
  await expect(entry('app list')).toContainText('available');
  await type(`hub new Typed --in ${join(home, 'user/Typed')}`);
  await expect(entry('hub new Typed').locator('.ok')).toBeVisible();
  await expect(entry('hub new Typed').locator('.who').first()).toHaveText('you');
  await page.waitForTimeout(500); // its run's lines are all in
  await expect(entry('hub new Typed')).toHaveCount(1);
});

test('another page and back, what came before is there; scrolled up it stays and says there is more', async () => {
  await page.keyboard.press('Alt+1');
  cli(['hub', 'new', 'Away', '--in', join(home, 'user/Away')]);
  await page.getByRole('navigation').getByRole('button', {name: 'Console', exact: true}).click();
  await expect(entry('hub new Away')).toHaveCount(1);
  await expect(entry('hub new Lab')).toHaveCount(1);
  await expect(entry('hub new Typed')).toHaveCount(1);

  await type('help');
  await expect(entry('help').last()).toContainText('app install');
  await log().evaluate(e => ((e.scrollTop = 0), e.dispatchEvent(new Event('scroll'))));
  const more = page.getByRole('button', {name: /More below/});
  await expect(more).toHaveCount(0);
  cli(['hub', 'new', 'Later', '--in', join(home, 'user/Later')]);
  await expect(more).toBeVisible();
  expect(await log().evaluate(e => e.scrollTop)).toBe(0);
  await shot('scrolled');
  await more.click();
  await expect(entry('hub new Later')).toBeInViewport();
  await expect(more).toHaveCount(0);
});

test('clear empties it, for good; after paperboatd stops it is followed again', async () => {
  await type('clear');
  await expect(log().locator('.entry')).toHaveCount(0);
  await expect(log()).toContainText('started here, by an app or in a terminal');
  await page.keyboard.press('Alt+1');
  await page.getByRole('navigation').getByRole('button', {name: 'Console', exact: true}).click();
  await expect(log().locator('.entry')).toHaveCount(0);

  cli(['daemon', 'stop']);
  await expect.poll(running, {timeout: 30_000}).toBe(true); // followed again, which starts it
  await expect
    .poll(async () => {
      cli(['hub', 'new', 'Again', '--in', join(home, `user/Again-${Date.now()}`)]);
      return entry('hub new Again').count();
    })
    .toBeGreaterThan(0);
});

test('light and dark, the smallest window, and as narrow as a phone’s browser', async () => {
  cli(['app', 'install', 'nothing']);
  for (const theme of ['light', 'dark']) {
    await page.evaluate(t => (document.documentElement.dataset.theme = t), theme);
    await page.waitForTimeout(600); // the theme's transition
    await shot(theme);
  }
  await app.evaluate(({BrowserWindow}) => BrowserWindow.getAllWindows()[0].setContentSize(960, 600));
  await page.waitForTimeout(600);
  expect(await log().evaluate(e => e.scrollWidth <= e.clientWidth)).toBe(true);
  // a shared hub's page on a phone is this page too: when and who stand over what happened, nothing cut off at the side
  await log().evaluate(e => (e.style.width = '360px'));
  const row = entry('app install nothing').last().locator('.row').first();
  const [when, what] = [await row.locator('time').boundingBox(), await row.locator(':scope > :last-child').boundingBox()];
  expect(what!.y).toBeGreaterThan(when!.y);
  expect(Math.abs(what!.x - when!.x)).toBeLessThan(1);
  expect(await log().evaluate(e => e.scrollWidth <= e.clientWidth)).toBe(true);
});

test('a log typed here shows its last lines and ends', async () => {
  mkdirSync(join(home, 'run/sessions'), {recursive: true});
  writeFileSync(join(home, 'run/sessions/demo-1.log'), 'served the hub\nserved a page\n');
  await type('session logs demo-1');
  await expect(entry('session logs demo-1')).toContainText('served a page');
  await expect(entry('session logs demo-1')).not.toContainText('working…');
});

// the one `paperboat runtime events` typed in this Console: the Launcher's own follow says --json
const following = () =>
  execFileSync('ps', ['-A', '-o', 'args='])
    .toString()
    .split('\n')
    .filter(l => l.trim() === `${bin} runtime events`).length;

test('what is typed ends with its page, and with a Launcher that is killed', async () => {
  await type('runtime events'); // it follows until it is ended
  await expect.poll(following).toBe(1);
  await page.reload(); // another page: nobody sees the command any more
  await expect.poll(following).toBe(0);

  await page.getByRole('navigation').getByRole('button', {name: 'Console', exact: true}).click();
  await type('runtime events');
  await expect.poll(following).toBe(1);
  app.process().kill('SIGKILL');
  await expect.poll(following).toBe(0);
});
