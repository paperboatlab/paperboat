// A release published since the last ask shows at once (paperboat#599; the owner, 2026-12-14: the Launcher did not show
// Julix 0.5.1 after its release): on Electron against the real CLI (build/paperboat) and GitHub's releases as a folder.
// Demo is installed at 0.5.1 and the CLI has kept its release list (under an hour old, so a poll would take it as it is).
// Then 0.6.0 is published: opening the Launcher shows it; 0.7.0 is published: Check for updates shows it; GitHub out of
// reach: the card keeps the list it has. (A 304 to the ETag is the CLI's own test: a folder has no headers.)

import {_electron as electron, expect, test, type ElectronApplication, type Page} from '@playwright/test';
import {createHash} from 'node:crypto';
import {chmodSync, mkdirSync, readFileSync, renameSync, writeFileSync} from 'node:fs';
import {join} from 'node:path';
import {execFileSync} from 'node:child_process';
import {closeLauncher, tempHome, removeHome} from './home.ts';

const here = new URL('.', import.meta.url).pathname;
const bin = process.env.PAPERBOAT_BIN || join(here, '../../../build/paperboat');
const home = tempHome('pb-fresh-');
const data = join(home, 'data'),
  rel = join(home, 'rel'),
  gh = join(home, 'github');
const env = {
  ...process.env,
  PAPERBOAT_HOME: home,
  PAPERBOAT_RUNTIME_DIR: join(home, 'run'),
  PAPERBOAT_DATA_DIR: data,
  PAPERBOAT_BACKENDS: 'native',
  PAPERBOAT_GITHUB_API: `file://${gh}`,
  PAPERBOAT_TEST_PLATFORM: 'linux-x86_64', // its releases' plain-named archives are Linux x86_64's (pb#415)
};
const cli = (...args: string[]) => execFileSync(bin, args, {env, timeout: 60_000}).toString();
test.describe.configure({mode: 'serial'});
let app: ElectronApplication;
let page: Page;

// a GitHub release of Demo: its tarball (one top folder, an app.toml and a server) and the release's entry
function release(version: string) {
  const top = `demo-${version}`,
    dir = join(rel, top);
  mkdirSync(join(dir, 'bin'), {recursive: true});
  writeFileSync(join(dir, 'app.toml'), `name = "demo"\nlabel = "Demo"\ndescription = "Demo"\nlaunch = "bin/serve"\nport = 30490\n`);
  writeFileSync(join(dir, 'bin/serve'), '#!/bin/sh\nexec python3 -m http.server "$3" --bind 127.0.0.1 --directory "$1"\n');
  chmodSync(join(dir, 'bin/serve'), 0o755);
  const file = join(rel, `${top}.tar.gz`);
  execFileSync('tar', ['czf', file, '-C', rel, top]);
  const digest = `sha256:${createHash('sha256').update(readFileSync(file)).digest('hex')}`;
  return {
    tag_name: `v${version}`,
    name: version,
    html_url: `https://example.org/v${version}`,
    assets: [{name: `${top}.tar.gz`, browser_download_url: `file://${file}`, digest, size: 1}],
  };
}
// publish: GitHub's list changes, the CLI's kept copy of it stays as it is
const publish = (...versions: string[]) => writeFileSync(join(gh, 'repos/x/demo/releases'), JSON.stringify(versions.map(release)));

test.beforeAll(async () => {
  mkdirSync(data, {recursive: true});
  mkdirSync(join(gh, 'repos/x/demo'), {recursive: true});
  mkdirSync(join(gh, 'repos/paperboatlab/paperboat'), {recursive: true});
  writeFileSync(join(gh, 'repos/paperboatlab/paperboat/releases'), '[]');
  writeFileSync(
    join(data, 'apps.toml'),
    '[[apps]]\nname = "demo"\nlabel = "Demo"\ndescription = "Demo"\nrepo = "x/demo"\nlaunch = "bin/serve"\nport = 30490\n',
  );
  writeFileSync(join(data, 'indexes.toml'), '');
  publish('0.5.1');
  cli('app', 'install', 'demo');
  cli('app', 'list'); // kept: the Launcher's polls would take it for the next hour
  publish('0.6.0', '0.5.1');
  app = await electron.launch({
    args: [join(here, '..'), ...(process.env.CI ? ['--no-sandbox', '--disable-gpu'] : [])],
    env: {...env, PAPERBOAT_BIN: bin, XDG_DATA_HOME: join(home, 'xdg')},
  });
  page = await app.firstWindow();
  await page.setViewportSize({width: 1100, height: 700});
});

test.afterAll(async () => {
  await closeLauncher(app);
  try {
    cli('daemon', 'stop');
  } catch {}
  removeHome(home);
});

const card = () => page.locator('.acard.app-demo');
const updateKey = () => card().getByRole('button', {name: 'Update', exact: true});
const offered = () => card().locator('.af .newer'); // the version the key takes to

test('opening the Launcher shows a release published since the last ask', async () => {
  await expect(card()).toContainText('Demo');
  await expect(offered()).toHaveText('→ 0.6.0');
  await expect(updateKey()).toBeVisible();
});

test('Check for updates shows one published after that', async () => {
  publish('0.7.0', '0.6.0', '0.5.1');
  await page.locator('header.bar .launcher-check').click();
  await expect(offered()).toHaveText('→ 0.7.0');
});

test('GitHub out of reach: the card keeps the list it has', async () => {
  renameSync(gh, `${gh}-away`);
  await page.locator('header.bar .launcher-check').click();
  await expect(page.locator('.toast').last()).toContainText(/couldn.t|reach|check/i);
  await expect(offered()).toHaveText('→ 0.7.0');
});
