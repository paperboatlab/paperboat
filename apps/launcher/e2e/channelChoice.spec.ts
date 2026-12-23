// The update channel chosen in Settings (paperboat#788), on Electron against the real CLI behind a stand-in that
// holds answers back: the choice is taken at the first click, an answer asked for before it doesn't put the old channel back,
// and nothing in that page moves when an answer comes in.

import {_electron as electron, expect, test, type ElectronApplication, type Page} from '@playwright/test';
import {execFileSync} from 'node:child_process';
import {chmodSync, mkdirSync, rmSync, writeFileSync} from 'node:fs';
import {join} from 'node:path';
import {closeLauncher, removeHome, tempHome} from './home.ts';

const here = new URL('.', import.meta.url).pathname;
const bin = process.env.PAPERBOAT_BIN || join(here, '../../../build/paperboat');
const home = tempHome('pb-choice-');
const data = join(home, 'data'),
  asked = join(home, 'first-about'), // made by the first `about`: it is the one held
  give = join(home, 'give'), // until this is there
  lists = join(home, 'hold-lists'); // while this is there, `app list` waits
const env = {
  ...process.env,
  PAPERBOAT_HOME: home,
  PAPERBOAT_RUNTIME_DIR: join(home, 'run'),
  PAPERBOAT_DATA_DIR: data,
  PAPERBOAT_BACKENDS: 'native',
  PAPERBOAT_GITHUB_API: `file://${join(home, 'github')}`,
};
const version = execFileSync(bin, ['--version'])
  .toString()
  .trim()
  .replace(/^paperboat /, '');
test.describe.configure({mode: 'serial'});
let app: ElectronApplication;
let page: Page;

const settings = () => page.getByRole('dialog', {name: 'Settings'});
const channel = (name: 'Release' | 'Beta' | 'Dev') =>
  settings().getByRole('radiogroup', {name: 'Update channel'}).getByRole('radio', {name});
const topBar = () => page.locator('.bend .tag, .bend .launcher-channel'); // the second is #813's
const openSettings = async () => {
  await page.getByRole('button', {name: 'Settings', exact: true}).click();
  await settings().getByRole('button', {name: 'Launcher'}).click();
};

test.beforeAll(async () => {
  mkdirSync(data, {recursive: true});
  writeFileSync(join(data, 'apps.toml'), '');
  writeFileSync(join(data, 'indexes.toml'), '');
  // the releases an earlier check kept: `about` names this version's page, so Settings has its Release notes key
  mkdirSync(join(home, 'cache/releases'), {recursive: true});
  writeFileSync(
    join(home, 'cache/releases/paperboatlab_paperboat.json'),
    JSON.stringify([{tag_name: `v${version}`, html_url: `https://github.com/paperboatlab/paperboat/releases/tag/v${version}`}]),
  );
  // the first `about` reads how things are at once and says it only later, as a slow computer can
  writeFileSync(
    join(home, 'paperboat'),
    `#!/bin/sh
case " $* " in
  *" about "*) if mkdir '${asked}' 2>/dev/null; then
      said=$('${bin}' "$@"); code=$?
      while [ ! -f '${give}' ]; do sleep 0.1; done
      printf '%s\\n' "$said"; exit $code
    fi ;;
  *" app list "*) while [ -f '${lists}' ]; do sleep 0.1; done ;;
esac
'${bin}' "$@"
`,
  );
  chmodSync(join(home, 'paperboat'), 0o755);
  app = await electron.launch({
    args: [join(here, '..'), ...(process.env.CI ? ['--no-sandbox', '--disable-gpu'] : [])],
    env: {...env, PAPERBOAT_BIN: join(home, 'paperboat'), XDG_DATA_HOME: join(home, 'xdg')},
  });
  page = await app.firstWindow();
  await page.setViewportSize({width: 1100, height: 700});
});

test.afterAll(async () => {
  writeFileSync(give, '');
  rmSync(lists, {force: true});
  app?.process().kill();
  await closeLauncher(app);
  try {
    execFileSync(bin, ['daemon', 'stop'], {env, timeout: 15_000});
  } catch {}
  removeHome(home);
});

test('the choice is taken at the first click, and an answer asked for before it does not bring the old one back', async () => {
  await openSettings();
  await channel('Beta').click();
  await expect(channel('Beta')).toBeChecked();
  await expect(topBar()).toHaveText(/(^|· )beta$/);
  writeFileSync(give, ''); // the `about` of the start, which read "release", answers now
  await page.waitForTimeout(3000);
  await expect(channel('Beta')).toBeChecked();
  await expect(topBar()).toHaveText(/(^|· )beta$/);
});

test('the choice does not wait for the lists to be read again', async () => {
  writeFileSync(lists, '');
  await channel('Dev').click();
  await expect(channel('Dev')).toBeChecked();
  await expect(topBar()).toHaveText(/(^|· )dev$/, {timeout: 10_000});
  rmSync(lists);
});

test('nothing in the page moves when about answers', async () => {
  await page.keyboard.press('Escape');
  rmSync(asked, {recursive: true});
  rmSync(give, {force: true});
  await page.reload();
  await openSettings();
  const places = async () => {
    const all = [];
    // 640 wide: the window at its narrowest with the interface at 150 %, where the Version row's keys wrap
    for (const width of [1100, 640]) {
      await page.setViewportSize({width, height: 700});
      await page.waitForTimeout(500);
      for (const at of [
        settings().getByRole('radiogroup', {name: 'Update channel'}),
        settings().locator('.set-row', {has: page.getByText('Version', {exact: true})}),
        settings().getByRole('button', {name: 'Check for updates'}),
      ])
        all.push(await at.boundingBox());
    }
    await page.setViewportSize({width: 1100, height: 700});
    return all;
  };
  await expect(settings().getByRole('button', {name: 'Release notes'})).toHaveCount(0);
  const before = await places();
  writeFileSync(give, '');
  await expect(settings().getByRole('button', {name: 'Release notes'})).toBeVisible();
  expect(await places()).toEqual(before);
});
