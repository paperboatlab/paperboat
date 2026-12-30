// A version in an index that needs a newer Paperboat, on Electron against the real CLI (build/paperboat): the card of an
// installed app says it beside the version you keep and offers no Update, the card of one that no version fits has its
// Install off, both with the key that updates Paperboat once a check offers one that will do, and the Packages page says
// the same.

import {_electron as electron, expect, test, type ElectronApplication, type Page} from '@playwright/test';
import {chmodSync, mkdirSync, readFileSync, writeFileSync} from 'node:fs';
import {createHash} from 'node:crypto';
import {join} from 'node:path';
import {execFileSync} from 'node:child_process';
import {closeLauncher, tempHome, removeHome} from './home.ts';

const here = new URL('.', import.meta.url).pathname;
const bin = process.env.PAPERBOAT_BIN || join(here, '../../../build/paperboat');
const home = tempHome('pb-waits-');
const data = join(home, 'data'),
  lab = join(home, 'lab'),
  web = join(home, 'web'),
  gh = join(home, 'github');
const env = {
  ...process.env,
  PAPERBOAT_HOME: home,
  PAPERBOAT_RUNTIME_DIR: join(home, 'run'),
  PAPERBOAT_DATA_DIR: data,
  PAPERBOAT_BACKENDS: 'native',
  PAPERBOAT_TEST_HTTPS: `file://${web}`,
  PAPERBOAT_GITHUB_API: `file://${gh}`,
  PAPERBOAT_TEST_PLATFORM: 'linux-x86_64', // its archives name no platforms: Linux x86_64's (pb#415)
};
const cli = (...args: string[]) => execFileSync(bin, args, {env, timeout: 60_000}).toString();
test.describe.configure({mode: 'serial'});
let app: ElectronApplication;
let page: Page;

const shot = (name: string) => page.screenshot({path: join(here, '../test-results', `waits-${name}.png`)}).catch(() => {});

// a version of an app's package in the index, its archive at https://example.org/; `needs`: the Paperboat it asks for
function appPackage(name: string, label: string, version: string, port: number, needs: string) {
  const top = `${name}-${version}`,
    dir = join(home, 'rel', top),
    file = join(web, 'example.org', `${top}.tar.gz`);
  mkdirSync(join(dir, 'bin'), {recursive: true});
  writeFileSync(
    join(dir, 'app.toml'),
    `name = "${name}"\nlabel = "${label}"\ndescription = "${label}, an app of the index"\nlaunch = "bin/serve"\nport = ${port}\n`,
  );
  writeFileSync(join(dir, 'bin/serve'), '#!/bin/sh\nexec python3 -m http.server "$3" --bind 127.0.0.1 --directory "$1"\n');
  chmodSync(join(dir, 'bin/serve'), 0o755);
  mkdirSync(join(web, 'example.org'), {recursive: true});
  execFileSync('tar', ['czf', file, '-C', join(home, 'rel'), top]);
  const sha = createHash('sha256').update(readFileSync(file)).digest('hex');
  mkdirSync(join(lab, 'packages', name, version), {recursive: true});
  writeFileSync(
    join(lab, 'packages', name, `${version}.toml`),
    `paperboat-package = 1\n[package]\nname = "${name}"\nversion = "${version}"\nlabel = "${label}"\n` +
      `description = "The ${label} app"\nlicense = "MIT"\nrepo = "https://example.org/${name}"\npaperboat = "${needs}"\n` +
      `[[addon]]\nkind = "app"\nname = "${name}"\nsource = { url = "https://example.org/${top}.tar.gz", sha256 = "${sha}" }\n`,
  );
  writeFileSync(join(lab, 'packages', name, version, 'app.toml'), readFileSync(join(dir, 'app.toml')));
}

test.beforeAll(async () => {
  mkdirSync(data, {recursive: true});
  writeFileSync(join(data, 'apps.toml'), '');
  // a Paperboat is out that is new enough for both
  mkdirSync(join(gh, 'repos/paperboatlab/paperboat'), {recursive: true});
  writeFileSync(
    join(gh, 'repos/paperboatlab/paperboat/releases'),
    JSON.stringify([{tag_name: 'v99.0.0', html_url: 'https://example.org/v99', assets: []}]),
  );
  mkdirSync(join(lab, 'packages'), {recursive: true});
  writeFileSync(join(lab, 'index.toml'), 'paperboat-index = 1\nname = "lab"\ndescription = "The tests\' index"\n');
  appPackage('patio', 'Patio', '0.1.0', 30475, '>=0.1.0');
  cli('index', 'add', 'lab', lab);
  cli('app', 'install', 'patio');
  appPackage('patio', 'Patio', '0.2.0', 30475, '>=99.0.0'); // published since
  appPackage('tidal', 'Tidal', '0.2.0', 30476, '>=99.0.0');

  app = await electron.launch({
    args: [join(here, '..'), ...(process.env.CI ? ['--no-sandbox', '--disable-gpu'] : [])],
    env: {...env, PAPERBOAT_BIN: bin, XDG_DATA_HOME: join(home, 'xdg')},
  });
  page = await app.firstWindow();
  await page.setViewportSize({width: 1440, height: 900});
});

test.afterAll(async () => {
  await closeLauncher(app);
  try {
    cli('daemon', 'stop');
  } catch {}
  execFileSync('chmod', ['-R', 'u+w', home]);
  removeHome(home);
});

test('a card says what waits for a newer Paperboat, and offers only what fits this one', async () => {
  const patio = page.locator('.acard.app-patio'),
    tidal = page.locator('.acard.app-tidal');
  await expect(patio).toContainText('Patio 0.2.0 needs Paperboat 99.0.0: update Paperboat first');
  await expect(patio.getByRole('button', {name: 'Open'})).toBeVisible();
  await expect(patio.getByRole('button', {name: 'Update', exact: true})).toHaveCount(0);
  await expect(tidal).toContainText('Tidal 0.2.0 needs Paperboat 99.0.0: update Paperboat first');
  await expect(tidal.getByRole('button', {name: 'Install'})).toBeDisabled();
  await expect(tidal.locator('.pill')).toHaveText('in the index');
  // the check that runs shortly after the start offers 99.0.0
  await expect(patio.getByRole('button', {name: 'Update Paperboat'})).toBeVisible();
  await expect(tidal.getByRole('button', {name: 'Update Paperboat'})).toBeVisible();
  await shot('cards');
});

test('the Packages page says it too', async () => {
  await page.locator('.acard.app-patio .plink').click();
  await expect(page.getByRole('region', {name: 'patio'})).toContainText('Patio 0.2.0 needs Paperboat 99.0.0');
  await expect(page.getByRole('region', {name: 'patio'}).getByRole('button', {name: /^Update to/})).toHaveCount(0);
  await page.getByRole('tab', {name: /^Available/}).click();
  // the list's own key, too
  await expect(page.getByRole('option', {name: /^tidal/}).getByRole('button', {name: 'Install'})).toBeDisabled();
  await page.getByRole('option', {name: /^tidal/}).click();
  const tidal = page.getByRole('region', {name: 'tidal'});
  await expect(tidal).toContainText('Tidal 0.2.0 needs Paperboat 99.0.0: update Paperboat first');
  await expect(tidal.getByRole('button', {name: 'Install', exact: true})).toBeDisabled();
  await shot('packages');
});
