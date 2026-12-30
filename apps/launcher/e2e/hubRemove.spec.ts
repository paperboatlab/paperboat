// Hubs › Remove from the list (paperboat#259), on Electron against the real CLI (build/paperboat): the dialog names the
// packages that only this hub brought and says what stays and why. Esc takes nothing; the yes takes the hub off the list
// and every package it named. One that can't be removed stays and is named, and the hub leaves the list all the same.

import {_electron as electron, expect, test, type ElectronApplication, type Page} from '@playwright/test';
import {execFileSync} from 'node:child_process';
import {chmodSync, mkdirSync, readFileSync, writeFileSync} from 'node:fs';
import {join} from 'node:path';
import {closeLauncher, removeHome, tempHome} from './home.ts';
import {windowFits} from './windows.ts';

const here = new URL('.', import.meta.url).pathname;
const bin = process.env.PAPERBOAT_BIN || join(here, '../../../build/paperboat');
const home = tempHome('pb-hub-remove-');
const data = join(home, 'data'),
  work = join(home, 'work'),
  furuta = join(home, 'furuta-lab'),
  orchard = join(home, 'orchard-sensors'),
  demo = join(home, 'apps/demo/bin/demo');
process.env.XDG_DATA_HOME = join(home, 'xdg');
const env = {
  ...process.env,
  PAPERBOAT_HOME: home,
  PAPERBOAT_RUNTIME_DIR: join(home, 'run'),
  PAPERBOAT_DATA_DIR: data,
  PAPERBOAT_BACKENDS: 'native',
};
const cli = (...args: string[]) => execFileSync(bin, args, {env, timeout: 60_000}).toString();
const installed = () => (JSON.parse(cli('package', 'status', '--json')) as {packages: {name: string}[]}).packages.map(p => p.name).sort();
const listed = () => (JSON.parse(cli('hub', 'list', '--json')) as {name: string}[]).map(h => h.name).sort();

test.describe.configure({mode: 'serial'});
let app: ElectronApplication;
let page: Page;
const shot = (name: string) => page.screenshot({path: join(here, '../test-results', `hub-remove-${name}.png`)}).catch(() => {});

const hubToml = (dir: string, id: string, name: string, asks = '') => {
  mkdirSync(join(dir, '.paperboat'), {recursive: true});
  writeFileSync(join(dir, '.paperboat/hub.toml'), `id = "${id}"\nname = "${name}"\n${asks && `\n[packages]\n${asks} = "^0.1"\n`}`);
};
/** A package the hub's folder holds, installed as brought by that hub. */
const brought = (name: string, file: string) => {
  cli('package', 'make', name, join(work, file), '--hub', furuta, '--license', 'MIT');
  cli('package', 'install', '--from', join(furuta, 'packages', name), '--hub', furuta);
};

test.beforeAll(async () => {
  for (const d of [data, work, join(home, 'apps/demo/bin')]) mkdirSync(d, {recursive: true});
  writeFileSync(join(data, 'apps.toml'), '');
  // an app of the test's own with two kinds of packages; its handler does nothing but answer
  writeFileSync(join(home, 'apps/demo.toml'), 'version = "0.1.6"\nfrom = ""\n');
  writeFileSync(join(home, 'apps/demo/commands.toml'), 'cli = "bin/demo"\n');
  const kind = (kind: string, label: string, ext: string) =>
    `[[handles]]\nkind = "${kind}"\nlabel = "${label}"\nscope = "user"\ninstall = ["kit", "install", "{name}", "--path", "{dir}"]\n` +
    `remove = ["kit", "uninstall", "{name}"]\nlist = ["kit", "list", "--json"]\nafter = "Restart demo"\nmake = ["${ext}"]\n`;
  writeFileSync(
    join(home, 'apps/demo/addons.toml'),
    kind('demo-part', 'Subsystems', '.part') + kind('demo-template', 'Note templates', '.tpl'),
  );
  writeFileSync(demo, '#!/bin/sh\n[ "$2" = list ] && echo "[]"\nexit 0\n');
  chmodSync(demo, 0o755);
  writeFileSync(join(work, 'a.part'), 'one\n');
  writeFileSync(join(work, 'a.tpl'), 'one\n');
  hubToml(furuta, 'h1', 'Furuta Lab');
  hubToml(orchard, 'h2', 'Orchard Sensors', 'control');
  cli('hub', 'add', orchard);
  cli('hub', 'add', furuta);
  brought('furuta-parts', 'a.part');
  brought('furuta-templates', 'a.tpl');
  brought('control', 'a.part'); // Orchard Sensors asks for it too
  // yours: installed by you, and the hub asks for it
  const made = join(home, 'made');
  mkdirSync(made);
  cli('package', 'make', 'meshop', join(work, 'a.part'), '--to', made, '--license', 'MIT');
  cli('package', 'install', '--from', join(made, 'meshop'));
  const toml = join(furuta, '.paperboat/hub.toml');
  const has = readFileSync(toml, 'utf8');
  writeFileSync(toml, `${has}${has.includes('[packages]') ? '' : '\n[packages]\n'}meshop = "^0.1"\n`);

  app = await electron.launch({
    args: [join(here, '..'), ...(process.env.CI ? ['--no-sandbox', '--disable-gpu'] : [])],
    env: {...env, PAPERBOAT_BIN: bin},
  });
  page = await app.firstWindow();
  await page.setViewportSize({width: 1280, height: 820});
});

test.afterAll(async () => {
  await closeLauncher(app);
  cli('daemon', 'stop');
  removeHome(home);
});

const hubs = () => page.getByRole('dialog', {name: 'Hubs'});
const asked = () => page.getByRole('dialog', {name: 'Take Furuta Lab off the list?'});
const useAndAsk = async () => {
  if (!(await hubs().isVisible())) await page.locator('header.bar .pb-hub-pill').click();
  await hubs().locator('.item-row', {hasText: 'Furuta Lab'}).click();
  // Esc above left it in use already
  if (!(await page.locator('header.bar .pb-hub-pill').textContent())?.includes('Furuta Lab'))
    await hubs().getByRole('button', {name: 'Use this hub'}).click();
  await expect(page.locator('header.bar .pb-hub-pill')).toContainText(/Furuta Lab\s*·\s*local/);
  await hubs().getByRole('tab', {name: 'Settings'}).click();
  await hubs().getByRole('button', {name: 'Remove from the list'}).click();
  await expect(asked()).toBeVisible();
};
const yes = () => asked().getByRole('button', {name: 'Remove from the list'}).click();

test('the dialog names what goes and what stays; Esc takes nothing', async () => {
  await useAndAsk();
  const list = asked().getByRole('list', {name: 'Packages that go'});
  await expect(list.getByRole('listitem')).toHaveText([/Subsystems\s*furuta-parts 0\.1\.0/, /Note templates\s*furuta-templates 0\.1\.0/]);
  await expect(asked()).toContainText('Paperboat forgets it; the folder and its files stay.');
  await expect(asked()).toContainText('control stays: Orchard Sensors asks for it too.');
  await expect(asked()).toContainText('meshop stays: you installed it yourself.');
  await expect(asked().getByRole('button', {name: /Cancel/})).toBeFocused();
  await windowFits(app, page);
  for (const theme of ['dark', 'light']) {
    await page.evaluate(t => (document.documentElement.dataset.theme = t), theme);
    await page.waitForTimeout(600);
    await shot(theme);
  }
  await page.keyboard.press('Escape');
  await expect(asked()).toHaveCount(0);
  await expect(hubs()).toBeVisible();
  expect(listed()).toEqual(['Furuta Lab', 'Orchard Sensors']);
  expect(installed()).toEqual(['control', 'furuta-parts', 'furuta-templates', 'meshop']);
});

test("a package that can't be removed stays and is named; the hub leaves the list and is in use no more", async () => {
  writeFileSync(demo, '#!/bin/sh\n[ "$2" = uninstall ] && [ "$3" = furuta-templates ] && exit 3\n[ "$2" = list ] && echo "[]"\nexit 0\n');
  await useAndAsk();
  await yes();
  await expect(page.getByText('Removing Furuta Lab and its packages: failed')).toBeVisible();
  await expect(page.getByText(/furuta-templates stays:/)).toBeVisible();
  await expect(page.locator('header.bar .pb-hub-pill')).toContainText('connect');
  expect(listed()).toEqual(['Orchard Sensors']);
  expect(installed()).toEqual(['control', 'furuta-templates', 'meshop']);
});

test('the yes takes the hub off the list and every package it named', async () => {
  writeFileSync(demo, '#!/bin/sh\n[ "$2" = list ] && echo "[]"\nexit 0\n');
  cli('hub', 'add', furuta);
  await page.reload();
  await useAndAsk();
  await expect(asked().getByRole('list', {name: 'Packages that go'}).getByRole('listitem')).toHaveCount(1);
  await yes();
  await expect(page.getByText('Removed Furuta Lab and its packages')).toBeVisible();
  await expect(page.locator('header.bar .pb-hub-pill')).toContainText('connect');
  expect(listed()).toEqual(['Orchard Sensors']);
  expect(installed()).toEqual(['control', 'meshop']);
});
