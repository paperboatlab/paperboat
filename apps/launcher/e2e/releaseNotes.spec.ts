// Release notes (paperboat#750), on Electron against the real CLI (build/paperboat) and releases of the test's own
// (GitHub is a folder): the rows of an app card's menu with an update, without one, for a nightly and for an app linked
// from a folder; Paperboat's own on the update card and in Settings; and the address handed to the browser.

import {_electron as electron, expect, test, type ElectronApplication, type Page} from '@playwright/test';
import {chmodSync, mkdirSync, writeFileSync} from 'node:fs';
import {join} from 'node:path';
import {execFileSync} from 'node:child_process';
import {closeLauncher, tempHome, removeHome} from './home.ts';

const here = new URL('.', import.meta.url).pathname;
const bin = process.env.PAPERBOAT_BIN || join(here, '../../../build/paperboat');
const home = tempHome('pb-notes-');
const data = join(home, 'data'),
  gh = join(home, 'github');
const env = {
  ...process.env,
  PAPERBOAT_HOME: home,
  PAPERBOAT_RUNTIME_DIR: join(home, 'run'),
  PAPERBOAT_DATA_DIR: data,
  PAPERBOAT_BACKENDS: 'native',
  PAPERBOAT_GITHUB_API: `file://${gh}`,
  PAPERBOAT_TEST_PLATFORM: 'linux-x86_64', // the archives name no platforms: Linux x86_64's (pb#415)
};
const version = execFileSync(bin, ['--version'])
  .toString()
  .trim()
  .replace(/^paperboat /, '');
const page_ = (repo: string, tag: string) => `https://github.com/${repo}/releases/tag/${tag}`;
const nightly = '0.9.4-nightly.202612212215.g1a2b3c4';
test.describe.configure({mode: 'serial'});
let app: ElectronApplication;
let page: Page;

// what the Launcher handed the browser since the last look
const opened = () => app.evaluate(() => (globalThis as {opened?: string[]}).opened!.splice(0));
const menuOf = async (name: string) => {
  await page.locator(`.acard.app-${name}`).getByRole('button', {name: 'More'}).click();
  return page.getByRole('menuitem');
};

// the releases of `repo` as GitHub lists them, each with the app's archive (none is downloaded)
function releases(repo: string, app: string, list: [tag: string, version: string][]) {
  mkdirSync(join(gh, 'repos', repo), {recursive: true});
  writeFileSync(
    join(gh, 'repos', repo, 'releases'),
    JSON.stringify(
      list.map(([tag, v]) => ({
        tag_name: tag,
        name: v,
        html_url: page_(repo, tag),
        assets: [{name: `${app}-${v}.tar.gz`, browser_download_url: `file://${home}/none`}],
      })),
    ),
  );
}

// an app installed from its release: its folder, and its marker with the version
function installed(name: string, v: string) {
  const dir = join(home, 'apps', name);
  mkdirSync(join(dir, 'bin'), {recursive: true});
  const label = name[0]!.toUpperCase() + name.slice(1);
  writeFileSync(join(dir, 'app.toml'), `name = "${name}"\nlabel = "${label}"\nlaunch = "bin/serve"\nport = 30490\n`);
  writeFileSync(join(dir, 'bin/serve'), '#!/bin/sh\n');
  chmodSync(join(dir, 'bin/serve'), 0o755);
  writeFileSync(join(home, 'apps', `${name}.toml`), `version = "${v}"\n`);
}

test.beforeAll(async () => {
  mkdirSync(data, {recursive: true});
  const apps = {demo: 'Demo', solo: 'Solo', night: 'Night', linked: 'Linked'};
  writeFileSync(
    join(data, 'apps.toml'),
    Object.entries(apps)
      .map(([name, label]) => `[[apps]]\nname = "${name}"\nlabel = "${label}"\ndescription = "${label}"\nrepo = "x/${name}"\n`)
      .join(''),
  );
  writeFileSync(join(data, 'indexes.toml'), '');
  releases('x/demo', 'demo', [
    ['v0.10.0', '0.10.0'],
    ['v0.9.3', '0.9.3'],
  ]);
  releases('x/solo', 'solo', [['v0.9.3', '0.9.3']]);
  releases('x/night', 'night', [
    ['nightly', nightly],
    ['v0.9.3', '0.9.3'],
  ]);
  releases('x/linked', 'linked', [['v0.9.3', '0.9.3']]);
  releases('paperboatlab/paperboat', 'paperboat', [
    ['v99.0.0', '99.0.0'],
    [`v${version}`, version],
  ]);
  installed('demo', '0.9.3');
  installed('solo', '0.9.3');
  installed('night', nightly);
  const checkout = join(home, 'src/linked');
  mkdirSync(join(checkout, 'bin'), {recursive: true});
  writeFileSync(join(checkout, 'app.toml'), 'name = "linked"\nlabel = "Linked"\nlaunch = "bin/serve"\nport = 30491\n');
  writeFileSync(join(checkout, 'bin/serve'), '#!/bin/sh\n');
  chmodSync(join(checkout, 'bin/serve'), 0o755);
  execFileSync(bin, ['app', 'install', 'linked', '--from', checkout], {env, timeout: 60_000});

  app = await electron.launch({
    args: [join(here, '..'), ...(process.env.CI ? ['--no-sandbox', '--disable-gpu'] : [])],
    env: {...env, PAPERBOAT_BIN: bin, XDG_DATA_HOME: join(home, 'xdg')},
  });
  page = await app.firstWindow();
  await page.setViewportSize({width: 1280, height: 800});
  // the browser, stood in for: what the Launcher hands it
  await app.evaluate(({shell}) => {
    const g = globalThis as {opened?: string[]};
    g.opened = [];
    shell.openExternal = async url => void g.opened!.push(url);
  });
});

test.afterAll(async () => {
  await closeLauncher(app);
  try {
    execFileSync(bin, ['daemon', 'stop'], {env, timeout: 15_000});
  } catch {}
  removeHome(home);
});

test('with an update on offer: its release notes stand above the installed version’s, and open in the browser', async () => {
  await expect(page.locator('.acard.app-demo').getByRole('button', {name: 'Update', exact: true})).toBeVisible();
  await expect(await menuOf('demo')).toHaveText([
    'Release notes 0.10.0',
    'Release notes 0.9.3',
    'Install from a folder…',
    'Uninstall Demo (your projects stay)',
  ]);
  await page.getByRole('menuitem', {name: 'Release notes 0.10.0'}).click();
  await expect.poll(opened).toEqual([page_('x/demo', 'v0.10.0')]);
  expect(app.windows()).toHaveLength(1); // no window of its own
});

test('without an update: the installed version’s row only, reached with the keys', async () => {
  const more = page.locator('.acard.app-solo').getByRole('button', {name: 'More'});
  await more.focus();
  await page.keyboard.press('Enter');
  await expect(page.getByRole('menuitem')).toHaveText([
    'Release notes 0.9.3',
    'Install from a folder…',
    'Uninstall Solo (your projects stay)',
  ]);
  await expect(page.getByRole('menuitem', {name: 'Release notes 0.9.3', exact: true})).toBeFocused();
  await page.keyboard.press('Enter');
  await expect.poll(opened).toEqual([page_('x/solo', 'v0.9.3')]);
});

test('a nightly: its row says its commit and opens the nightly’s page', async () => {
  await (await menuOf('night')).filter({hasText: 'Release notes nightly 1a2b3c4'}).click();
  await expect.poll(opened).toEqual([page_('x/night', 'nightly')]);
});

test('an app linked from a folder has no release notes', async () => {
  await expect(await menuOf('linked')).toHaveText(['Link another checkout…', 'Uninstall Linked (your projects stay)']);
  await page.keyboard.press('Escape');
});

test('Paperboat: in Settings beside the installed version, and on the card that offers the update', async () => {
  const settings = page.getByRole('dialog', {name: 'Settings'});
  const openSettings = async () => {
    await page.getByRole('button', {name: 'Settings', exact: true}).click();
    await settings.getByRole('button', {name: 'Launcher'}).click();
  };
  const notes = settings.getByRole('button', {name: 'Release notes'});
  // no check yet, so no list of Paperboat's releases is kept: no key that would lead nowhere
  await openSettings();
  await expect(settings).toContainText(`paperboat ${version}`);
  await expect(notes).toHaveCount(0);
  await page.keyboard.press('Escape');

  await page.getByRole('button', {name: 'Check for updates'}).click();
  const card = page.locator('.toast').filter({hasText: '99.0.0'});
  await card.getByRole('button', {name: 'Release notes'}).click();
  await expect.poll(opened).toEqual([page_('paperboatlab/paperboat', 'v99.0.0')]);

  await openSettings();
  await notes.click();
  await expect.poll(opened).toEqual([page_('paperboatlab/paperboat', `v${version}`)]);
  await page.keyboard.press('Escape');
});
