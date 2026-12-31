// Runtimes › julia › Packages › Add, of an app package that packages of an index hold (paperboat#534), on Electron
// against the real CLI (build/paperboat): the dialog says what it is part of and lists what comes. Cancel installs
// nothing; Install takes every package that holds it; one that a package brought is said, not added again.

import {_electron as electron, expect, test, type ElectronApplication, type Page} from '@playwright/test';
import {execFileSync} from 'node:child_process';
import {chmodSync, mkdirSync, writeFileSync} from 'node:fs';
import {join} from 'node:path';
import {closeLauncher, removeHome, tempHome} from './home.ts';
import {windowFits} from './windows.ts';

const here = new URL('.', import.meta.url).pathname;
const bin = process.env.PAPERBOAT_BIN || join(here, '../../../build/paperboat');
const home = tempHome('pb-part-');
const data = join(home, 'data'),
  index = join(home, 'furuta-lab');
process.env.XDG_DATA_HOME = join(home, 'xdg');
const env = {
  ...process.env,
  PAPERBOAT_HOME: home,
  PAPERBOAT_RUNTIME_DIR: join(home, 'run'),
  PAPERBOAT_DATA_DIR: data,
  PAPERBOAT_BACKENDS: 'native',
  PATH: `${join(home, 'fakebin')}:${process.env.PATH}`,
  PAPERBOAT_GITHUB_API: `file://${join(home, 'github')}`,
};
const cli = (...args: string[]) => execFileSync(bin, args, {env, timeout: 60_000}).toString();
const installed = () => (JSON.parse(cli('package', 'status', '--json')) as {packages: {name: string}[]}).packages.map(p => p.name).sort();

test.describe.configure({mode: 'serial'});
let app: ElectronApplication;
let page: Page;
const shot = (name: string) => page.screenshot({path: join(here, '../test-results', `part-offer-${name}.png`)}).catch(() => {});
/** A picture in each theme, the theme done moving. */
const shoot = async (name: string) => {
  for (const theme of ['dark', 'light']) {
    await page.evaluate(t => (document.documentElement.dataset.theme = t), theme);
    await page.waitForTimeout(600);
    await shot(`${name}-${theme}`);
  }
};

/** A package of Julia packages from a registry, as an index entry. */
const entry = (name: string, packages: string[]) => {
  mkdirSync(join(index, 'packages', name), {recursive: true});
  writeFileSync(
    join(index, 'packages', name, '0.1.0.toml'),
    `paperboat-package = 1\n[package]\nname = "${name}"\nversion = "0.1.0"\ndescription = "${name}"\n` +
      packages
        .map(p => `[[addon]]\nkind = "julia-package"\nname = "${p}"\nsource = { registry = "General", version = "1.10.0" }\n`)
        .join(''),
  );
};

test.beforeAll(async () => {
  mkdirSync(data, {recursive: true});
  writeFileSync(join(data, 'apps.toml'), '');
  mkdirSync(join(index, 'packages'), {recursive: true});
  writeFileSync(join(index, 'index.toml'), 'paperboat-index = 1\nname = "furuta-lab"\ndescription = "A test index"\n');
  entry('furuta-control', ['StaticArrays', 'OrderedCollections']);
  entry('furuta-course', ['DataStructures']);
  entry('furuta-data', ['DataStructures', 'JSON']);
  // julia natively is a script that keeps the names Pkg.add gets, in the user's package volume
  mkdirSync(join(home, 'fakebin'));
  writeFileSync(
    join(home, 'fakebin/julia'),
    '#!/bin/sh\ncase "$3" in *\'exit(3)\'*) exit 0;; esac\nf="$PAPERBOAT_DEPS/added"; touch "$f"\n' +
      // biome-ignore lint/suspicious/noTemplateCurlyInString: the shell's braces, not a template's
      'case "$3" in *\'Pkg.add(Pkg.PackageSpec(name="\'*) n=${3#*name=\\"}; n=${n%%\\"*}; grep -qx "$n" "$f" || echo "$n" >> "$f";; esac\n' +
      'sed "s/^/PKG /;s/$/ 1.10.0/" "$f"\nexit 0\n',
  );
  chmodSync(join(home, 'fakebin/julia'), 0o755);
  const general = join(home, 'github/repos/JuliaRegistries/General/contents');
  mkdirSync(general, {recursive: true});
  writeFileSync(
    join(general, 'Registry.toml'),
    '[packages]\n90137ffa-7385-5640-81b9-e52037218182 = { name = "StaticArrays", path = "S/StaticArrays" }\n' +
      '864edb3b-99cc-5e75-8d2d-829cb0a9cfe8 = { name = "DataStructures", path = "D/DataStructures" }\n',
  );
  cli('index', 'add', 'furuta-lab', index);
  app = await electron.launch({
    args: [join(here, '..'), ...(process.env.CI ? ['--no-sandbox', '--disable-gpu'] : [])],
    env: {...env, PAPERBOAT_BIN: bin},
  });
  page = await app.firstWindow();
  await page.setViewportSize({width: 1280, height: 820});
  await page.getByRole('button', {name: 'Runtimes', exact: true}).click();
  await page.locator('.item-row', {hasText: 'julia'}).click();
  await page.getByRole('tab', {name: /Packages/}).click();
  await page.getByRole('tab', {name: 'Add packages'}).click();
});

test.afterAll(async () => {
  await closeLauncher(app);
  for (const args of [
    ['session', 'stop', '--all'],
    ['daemon', 'stop'],
  ])
    try {
      execFileSync(bin, args, {env, timeout: 15_000});
    } catch {}
  removeHome(home);
});

const add = async (name: string) => {
  await page.getByRole('searchbox', {name: 'Search Julia packages'}).fill(name);
  await page.locator('.pk-row', {hasText: name}).getByRole('button', {name: 'Add'}).click();
};
const offer = () => page.getByRole('dialog');

test('one package holds it: what it is part of and what comes; Cancel installs nothing', async () => {
  await add('StaticArrays');
  await expect(offer()).toContainText('Install the furuta-control package?');
  await windowFits(app, page);
  await expect(offer()).toContainText(
    "StaticArrays is part of furuta-control 0.1.0, from furuta-lab's index. The package brings these app packages:",
  );
  await expect(offer().getByRole('listitem')).toHaveText([/Julia package\s*StaticArrays/, /Julia package\s*OrderedCollections/]);
  await shoot('one');
  await offer().getByRole('button', {name: 'Cancel'}).click();
  await expect(offer()).toHaveCount(0);
  expect(installed()).toEqual([]);
});

test('Install takes the package; adding what it brought says so', async () => {
  await add('StaticArrays');
  await offer().getByRole('button', {name: 'Install package'}).click();
  await expect.poll(installed).toEqual(['furuta-control']);
  await add('StaticArrays');
  await expect(page.locator('.toast', {hasText: 'StaticArrays is already installed'})).toContainText('It came with furuta-control.');
  await expect(offer()).toHaveCount(0);
});

test('two packages hold it: both are named with what each brings, and both are installed', async () => {
  await add('DataStructures');
  await expect(offer()).toContainText('Install 2 packages?');
  await windowFits(app, page);
  await expect(offer()).toContainText("DataStructures is part of two packages from furuta-lab's index. Both are installed");
  await expect(offer().getByRole('list', {name: 'furuta-data'}).getByRole('listitem')).toHaveCount(2);
  await shoot('two');
  await offer().getByRole('button', {name: 'Install both'}).click();
  await expect.poll(installed).toEqual(['furuta-control', 'furuta-course', 'furuta-data']);
});
