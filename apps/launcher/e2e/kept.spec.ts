// The apps of a hub of this computer show without waiting for the network (paperboat#994): on Electron against the real
// CLI (build/paperboat), with old lists kept and a GitHub and an index that take the connection and never answer; the
// Packages page's Available tab too. Demo is installed; Bench's releases were never asked for, the longest wait there is.

import {_electron as electron, expect, test, type ElectronApplication, type Page} from '@playwright/test';
import {execFileSync} from 'node:child_process';
import {mkdirSync, rmSync, utimesSync, writeFileSync} from 'node:fs';
import {createServer, type Socket} from 'node:net';
import {join} from 'node:path';
import {closeLauncher, tempHome, removeHome} from './home.ts';

const here = new URL('.', import.meta.url).pathname;
const bin = process.env.PAPERBOAT_BIN || join(here, '../../../build/paperboat');
const home = tempHome('pb-kept-');
const data = join(home, 'data'),
  gh = join(home, 'github'),
  releases = join(home, 'cache/releases'),
  index = join(home, 'cache/indexes/far');
// the command line itself, except that while `search-waits` is there a `package search` of the network never answers: which
// of the commands fetching an index waits for it is a race, so the hanging network alone would not always show the wait
const shim = join(home, 'paperboat'),
  searchWaits = join(home, 'search-waits');
const env = {
  ...process.env,
  PAPERBOAT_HOME: home,
  PAPERBOAT_RUNTIME_DIR: join(home, 'run'),
  PAPERBOAT_DATA_DIR: data,
  PAPERBOAT_BACKENDS: 'native',
  XDG_DATA_HOME: join(home, 'xdg'),
};
const cli = (...args: string[]) => execFileSync(bin, args, {env: {...env, PAPERBOAT_GITHUB_API: `file://${gh}`}, timeout: 60_000});
test.describe.configure({mode: 'serial'});
let app: ElectronApplication;
let page: Page;

// takes every connection and says nothing: a connection that hangs
const held = new Set<Socket>();
const silent = createServer(s => {
  held.add(s);
  s.on('error', () => {});
  s.on('close', () => held.delete(s));
  s.resume(); // read and dropped, so that its end is seen
});
// until no ask of the network is under way: one that gives up is remembered, and the next one would not wait
const quiet = () =>
  expect
    .poll(
      async () => {
        if (held.size) return false;
        await new Promise(done => setTimeout(done, 1500)); // nor about to start
        return !held.size;
      },
      {timeout: 40_000},
    )
    .toBe(true);

// the lists are two hours old, and nothing remembers that the network just failed: the next ask of it waits
const cold = () => {
  for (const f of ['.github.ask', 'x_demo.ask', 'x_bench.ask']) rmSync(join(releases, f), {force: true});
  rmSync(join(index, '.paperboat-failed'), {force: true});
  const then = new Date(Date.now() - 2 * 3600_000);
  for (const f of [join(releases, 'x_demo.json'), join(index, '.paperboat-fetched')]) utimesSync(f, then, then);
};

test.beforeAll(async () => {
  await new Promise<void>(done => silent.listen(0, '127.0.0.1', done));
  const nowhere = `http://127.0.0.1:${(silent.address() as {port: number}).port}`;
  for (const d of [data, join(home, 'apps/demo'), join(gh, 'repos/x/demo'), join(index, 'packages')]) mkdirSync(d, {recursive: true});
  writeFileSync(join(data, 'indexes.toml'), `[[index]]\nname = "far"\nsource = "${nowhere}/far.git"\n`);
  writeFileSync(join(index, 'index.toml'), 'paperboat-index = 1\nname = "far"\n');
  writeFileSync(join(index, '.paperboat-fetched'), '2026-01-02T03:04:05Z\n');
  mkdirSync(join(index, 'packages/control'));
  writeFileSync(
    join(index, 'packages/control/0.3.0.toml'),
    'paperboat-package = 1\n[package]\nname = "control"\nversion = "0.3.0"\ndescription = "Blocks for control"\n' +
      '[[addon]]\nkind = "toolkit"\nname = "control"\nprovides = ["lqr"]\n' +
      'source = { git = "https://example.org/control.git", tag = "v0.3.0", commit = "0123456789abcdef0123456789abcdef01234567" }\n',
  );
  writeFileSync(join(home, 'apps/demo.toml'), 'version = "0.5.1"\nfrom = ""\n');
  writeFileSync(join(gh, 'repos/x/demo/releases'), '[{"tag_name": "v0.6.0", "assets": []}]');
  const toml = (name: string, port: number) =>
    `[[apps]]\nname = "${name.toLowerCase()}"\nlabel = "${name}"\ndescription = "${name}"\nrepo = "x/${name.toLowerCase()}"\nlaunch = "bin/serve"\nport = ${port}\n`;
  writeFileSync(join(data, 'apps.toml'), toml('Demo', 30490));
  cli('app', 'list'); // Demo's releases are kept
  writeFileSync(join(data, 'apps.toml'), toml('Bench', 30491) + toml('Demo', 30490));
  for (const hub of ['Furuta Lab', 'Orchard Sensors']) cli('hub', 'new', hub, '--in', join(home, 'hubs', hub));
  cold();
  writeFileSync(
    shim,
    `#!/bin/sh\n[ -e '${searchWaits}' ] && [ "$1 $2 $3" = 'package search --json' ] && exec sleep 20\nexec '${bin}' "$@"\n`,
    {mode: 0o755},
  );
  app = await electron.launch({
    args: [join(here, '..'), ...(process.env.CI ? ['--no-sandbox', '--disable-gpu'] : [])],
    env: {...env, PAPERBOAT_BIN: shim, PAPERBOAT_GITHUB_API: nowhere},
  });
  page = await app.firstWindow();
  await page.setViewportSize({width: 1280, height: 820});
});

test.afterAll(async () => {
  await closeLauncher(app);
  for (const s of held) s.destroy();
  silent.close();
  try {
    cli('daemon', 'stop');
  } catch {}
  removeHome(home);
});

// sooner than any ask of the network that hangs ends (4 s for a list with a copy, 10 s with none)
const atOnce = () => expect(page.locator('.acard.app-demo')).toContainText('0.6.0', {timeout: 3000});
const use = async (hub: string) => {
  const hubs = page.getByRole('dialog', {name: 'Hubs'});
  await page.locator('header.bar .pb-hub-pill').click();
  await hubs.locator('.item-row', {hasText: hub}).click();
  await quiet(); // what was asked until here, by the dialog too, is over, and is forgotten
  cold();
  await hubs.getByRole('button', {name: 'Use this hub'}).click();
  await expect(page.locator('header.bar .pb-hub-pill')).toContainText(hub);
  await page.keyboard.press('Escape');
  await expect(hubs).toBeHidden();
};

test('at the start the apps show what this computer has', async () => {
  await atOnce();
  await expect.poll(() => held.size).toBeGreaterThan(0); // and the network is asked, behind them
});

test('after Connect too, and at another hub', async () => {
  test.setTimeout(120_000);
  await use('Furuta Lab');
  await atOnce();
  await use('Orchard Sensors');
  await atOnce();
});

test("Packages' Available lists the index's copy", async () => {
  writeFileSync(searchWaits, '');
  await page.getByRole('button', {name: 'Packages', exact: true}).click();
  await page.getByRole('tab', {name: /Available/}).click();
  await expect(page.locator('.pp-row', {hasText: 'control'})).toHaveCount(1, {timeout: 3000});
});
