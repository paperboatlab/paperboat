// An open Launcher finds a release published after its last look (paperboat#1212): when it is brought to the front, after
// the computer slept, and on a click then and there. Against the real CLI (build/paperboat) and releases of the test's own
// (GitHub is a folder). The window's clock is Playwright's: moved on without its timers running, as a sleep moves it.

import {_electron as electron, expect, test, type ElectronApplication, type Page} from '@playwright/test';
import {chmodSync, existsSync, mkdirSync, readFileSync, writeFileSync} from 'node:fs';
import {join} from 'node:path';
import {closeLauncher, tempHome, removeHome} from './home.ts';

const here = new URL('.', import.meta.url).pathname;
const bin = process.env.PAPERBOAT_BIN || join(here, '../../../build/paperboat');
const home = tempHome('pb-later-');
const checks = join(home, 'checks'), // a line per `update --check`
  list = join(home, 'github/repos/paperboatlab/paperboat/releases');
let app: ElectronApplication;
let page: Page;

const button = () => page.locator('header.bar .launcher-check');
const checked = () => (existsSync(checks) ? readFileSync(checks, 'utf8').trim().split('\n').length : 0);
// releases with a package of each part for this system: one without is not offered
const publish = (...versions: string[]) =>
  writeFileSync(
    list,
    JSON.stringify(
      versions.map(v => ({
        tag_name: `v${v}`,
        html_url: `https://example.org/v${v}`,
        assets: [`paperboat-cli-${v}-1.x86_64.rpm`, `paperboat-devel-${v}-1.x86_64.rpm`, `paperboat-launcher-${v}.x86_64.rpm`].map(
          name => ({
            name,
            browser_download_url: `file://${join(home, name)}`,
            size: 1,
            digest: `sha256:${'0'.repeat(64)}`,
          }),
        ),
      })),
    ),
  );
const latest = (v: string) => expect(button()).toHaveAttribute('data-tip', new RegExp(`^Latest on release: ${v.replaceAll('.', '\\.')}\n`));
// the window comes to the front, as it does when the desktop starts the Launcher a second time
const front = () => page.evaluate(() => void dispatchEvent(new Event('focus')));
// the computer's clock moves on by `ms` and no timer of the window's runs meanwhile
const sleep = async (ms: number) => page.clock.setSystemTime((await page.evaluate(() => Date.now())) + ms);

test.beforeAll(async () => {
  writeFileSync(join(home, 'data/apps.toml'), '');
  mkdirSync(join(home, 'github/repos/paperboatlab/paperboat'), {recursive: true});
  publish('0.0.1');
  writeFileSync(
    join(home, 'paperboat'),
    `#!/bin/sh\ncase "$*" in *'update --check'*) echo check >> '${checks}';; esac\nexec '${bin}' "$@"\n`,
  );
  chmodSync(join(home, 'paperboat'), 0o755);
  app = await electron.launch({
    args: [join(here, '..'), ...(process.env.CI ? ['--no-sandbox', '--disable-gpu'] : [])],
    env: {
      ...process.env,
      PAPERBOAT_HOME: home,
      PAPERBOAT_RUNTIME_DIR: join(home, 'run'),
      PAPERBOAT_DATA_DIR: join(home, 'data'),
      XDG_DATA_HOME: join(home, 'xdg'),
      PAPERBOAT_BIN: join(home, 'paperboat'),
      PAPERBOAT_BACKENDS: 'native',
      PAPERBOAT_GITHUB_API: `file://${join(home, 'github')}`,
      PAPERBOAT_UPDATE_SYSTEM: 'rpm x86_64 cli devel launcher',
    },
  });
  page = await app.firstWindow();
  await page.setViewportSize({width: 1100, height: 700});
  // the clock is put in before the page's scripts: the page is loaded again with it
  await page.clock.install();
  await page.reload();
  await expect(button()).toBeVisible();
  await page.clock.fastForward(10_000); // the first look, shortly after the start
  await latest('0.0.1');
});

test.afterAll(async () => {
  await closeLauncher(app);
  removeHome(home);
});

// each starts from a Launcher that has looked: what it counts is what comes after
test('brought to the front, a Launcher that has been open a while looks for a newer release', async () => {
  const before = checked();
  publish('99.0.0', '0.0.1');
  await sleep(11 * 60_000);
  expect(checked()).toBe(before);
  await front();
  await latest('99.0.0');
  expect(checked()).toBe(before + 1);
  await front(); // it looked just now: not again
  await expect(page.locator('.toast')).toHaveCount(0);
  expect(checked()).toBe(before + 1);
});

test('after the computer slept, it looks by itself within a minute', async () => {
  const before = checked();
  publish('99.1.0', '0.0.1');
  await sleep(7 * 3600_000);
  await page.clock.fastForward(60_000);
  await latest('99.1.0');
  expect(checked()).toBe(before + 1);
});

test('a click looks then and there, however lately it looked', async () => {
  const before = checked();
  publish('99.2.0', '0.0.1');
  await button().click();
  await latest('99.2.0');
  expect(checked()).toBe(before + 1);
});
