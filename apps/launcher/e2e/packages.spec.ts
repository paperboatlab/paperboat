// The Packages page (pb#258) on Electron against the real CLI (build/paperboat): an index of its own whose packages'
// add-ons are kept already (nothing is fetched), an installed app that takes their kind and has one of them come
// with it. Installs from the page, a change from the terminal, and the app's package, each said in the bell.

import {_electron as electron, expect, test, type ElectronApplication, type Page} from '@playwright/test';
import {chmodSync, mkdirSync, rmSync, writeFileSync} from 'node:fs';
import {join} from 'node:path';
import {execFileSync} from 'node:child_process';
import {closeLauncher, tempHome} from './home.ts';

const here = new URL('.', import.meta.url).pathname;
const bin = process.env.PAPERBOAT_BIN || join(here, '../../../build/paperboat');
const home = tempHome('pb-packages-');
const data = join(home, 'data'), lab = join(home, 'lab');
const env = {...process.env, PAPERBOAT_HOME: home, PAPERBOAT_RUNTIME_DIR: join(home, 'run'), PAPERBOAT_DATA_DIR: data, PAPERBOAT_BACKENDS: 'native'};
const cli = (...args: string[]) => execFileSync(bin, args, {env, timeout: 30_000}).toString();
test.describe.configure({mode: 'serial'});
let app: ElectronApplication;
let page: Page;

const shot = (name: string) => page.screenshot({path: join(here, '../test-results', `packages-${name}.png`)}).catch(() => {});

// a package of the index: one demo-kit add-on, its source kept as an earlier install would have
function kit(name: string, version: string, description: string) {
  mkdirSync(join(lab, 'packages', name), {recursive: true});
  writeFileSync(join(lab, 'packages', name, `${version}.toml`), `paperboat-package = 1\n[package]\nname = "${name}"\nversion = "${version}"\n` +
    `description = "${description}"\nlicense = "MIT"\n[[addon]]\nkind = "demo-kit"\nname = "${name}"\nprovides = ["${name}_block"]\n` +
    `source = { git = "https://example.invalid/${name}.git", tag = "v${version}", commit = "${'0123456789abcdef'.repeat(2)}01234567" }\n`);
  const kept = join(home, 'packages/src', name, `${version}-addons`, `demo-kit-${name}`);
  mkdirSync(kept, {recursive: true});
  writeFileSync(join(kept, 'kit.toml'), `name = "${name}"\n`);
}

test.beforeAll(async () => {
  // demo, installed: it takes demo-kit add-ons (a script that keeps their names), and plots comes with it
  const demo = join(home, 'apps/demo');
  mkdirSync(join(demo, 'bin'), {recursive: true});
  mkdirSync(data, {recursive: true});
  writeFileSync(join(home, 'apps/demo.toml'), 'version = "0.1.6"\nfrom = ""\n');
  writeFileSync(join(demo, 'commands.toml'), 'cli = "bin/demo"\n');
  writeFileSync(join(demo, 'addons.toml'), '[[handles]]\nkind = "demo-kit"\nlabel = "Demo kits"\nscope = "user"\n' +
    'install = ["kit", "install", "{name}", "--path", "{dir}"]\nremove = ["kit", "uninstall", "{name}"]\nlist = ["kit", "list", "--json"]\n');
  const kept = join(home, 'demo-kits');
  writeFileSync(join(demo, 'bin/demo'), `#!/bin/sh\nf='${kept}'; touch "$f"\n` +
    '[ "$2" = install ] && echo "$3" >> "$f"\n[ "$2" = uninstall ] && { grep -vx "$3" "$f" > "$f.t"; mv "$f.t" "$f"; }\n' +
    '[ "$2" = list ] && { printf "["; sed \'s/.*/{"name":"&"}/\' "$f" | paste -sd, - | tr -d "\\n"; echo "]"; }\nexit 0\n');
  chmodSync(join(demo, 'bin/demo'), 0o755);
  writeFileSync(join(data, 'apps.toml'), '[[apps]]\nname = "demo"\nlabel = "Demo"\nrepo = "x/demo"\ndescription = "A demo app"\nlaunch = "bin/demo"\nport = 47411\n' +
    'uses = ["demo-kit"]\npackages = { plots = "0.4.1" }\n');
  writeFileSync(join(data, 'indexes.toml'), '');
  mkdirSync(join(lab, 'packages'), {recursive: true});
  writeFileSync(join(lab, 'index.toml'), 'paperboat-index = 1\nname = "lab"\ndescription = "The tests\' index"\n');
  kit('control', '0.3.1', 'Controllers and observers');
  kit('plots', '0.4.1', 'Plots for demo');
  kit('optim', '0.2.0', 'Optimizers');
  // an add-on of a kind nothing takes: it waits, so the Waiting tab has a count (pb#327)
  mkdirSync(join(lab, 'packages', 'later'), {recursive: true});
  writeFileSync(join(lab, 'packages', 'later', '1.0.0.toml'), 'paperboat-package = 1\n[package]\nname = "later"\nversion = "1.0.0"\n' +
    'description = "Waits for its kind"\nlicense = "MIT"\n[[addon]]\nkind = "nobody-takes"\nname = "later"\n' +
    `source = { git = "https://example.invalid/later.git", tag = "v1.0.0", commit = "${'0123456789abcdef'.repeat(2)}01234567" }\n`);
  cli('index', 'add', 'lab', lab);

  app = await electron.launch({
    args: [join(here, '..'), ...(process.env.CI ? ['--no-sandbox', '--disable-gpu'] : [])],
    env: {...env, PAPERBOAT_BIN: bin, XDG_DATA_HOME: join(home, 'xdg')},
  });
  page = await app.firstWindow();
  await page.setViewportSize({width: 1440, height: 900});
});

test.afterAll(async () => {
  await closeLauncher(app);
  for (const args of [['session', 'stop', '--all'], ['daemon', 'stop']])
    try {
      cli(...args);
    } catch {}
  rmSync(home, {recursive: true, force: true});
});

test("the Launcher follows paperboatd's events: a refusal from a terminal reaches the bell", async () => {
  // the CLI tells only a running paperboatd, and the Launcher's stream starts it: until it follows, a change is told
  // to no one (its own job's toast still says it), so the tests after this one wait for it here
  await expect(async () => {
    try {
      cli('package', 'remove', 'probe');
    } catch {}
    await expect(page.locator('.toast.failed', {hasText: "can't be removed"}).first()).toBeVisible({timeout: 2000});
  }).toPass({timeout: 60_000});
});

test('nothing installed yet; Available lists the index, searched', async () => {
  await page.getByRole('button', {name: 'Packages'}).click();
  await expect(page.getByText('No packages yet')).toBeVisible();
  await page.getByRole('tab', {name: /Available/}).click();
  await expect(page.locator('.pp-row')).toHaveCount(4);
  await page.getByRole('textbox', {name: 'Search packages and examples'}).fill('observ');
  await expect(page.locator('.pp-row')).toHaveCount(1);
  await expect(page.locator('.pp-row')).toContainText('control');
  await expect(page.locator('.foot')).toContainText('lab · 4 packages');
  await shot('available');
});

test('install from the page: one toast, with the words paperboatd sent back', async () => {
  await page.locator('.pp-row', {hasText: 'control'}).getByRole('button', {name: 'Install'}).click();
  await expect(page.locator('.toast', {hasText: 'control 0.3.1 installed'})).toContainText('from the Launcher');
  await expect(page.locator('.toast', {hasText: 'Installing control'})).toHaveCount(0);  // the working one turned into it
  await expect(page.locator('.pp-row', {hasText: 'control'})).toContainText('installed');
  await page.getByRole('tab', {name: /Installed/}).click();
  await expect(page.getByRole('group', {name: 'Installed by you'})).toContainText('control');
});

test("the app's package: Developer's doctor finds it missing, Repair installs it, it comes with Demo", async () => {
  await page.getByRole('tab', {name: /Developer/}).click();
  await expect(page.locator('.pp-doctor')).toContainText('plots');
  await page.getByRole('button', {name: /Repair/}).click();
  await expect(page.locator('.toast', {hasText: 'plots 0.4.1 installed'})).toBeVisible();
  await page.getByRole('tab', {name: /Installed/}).click();
  const comes = page.getByRole('group', {name: 'Comes with your apps'});
  await expect(comes).toContainText('plots');
  await comes.locator('.pp-row', {hasText: 'plots'}).click();
  await expect(page.locator('.bay')).toContainText('Demo');
  await expect(page.locator('.bay').getByRole('button', {name: 'Remove'})).toHaveCount(0);
  await shot('comes-with');
});

test('a change from the terminal: the bell says so and the list follows', async () => {
  cli('package', 'install', 'optim');
  await expect(page.locator('.toast', {hasText: 'optim 0.2.0 installed'})).toContainText('from the terminal');
  await expect(page.getByRole('group', {name: 'Installed by you'})).toContainText('optim');
  // a refusal from the terminal is in the bell too: plots goes when Demo goes
  try {
    cli('package', 'remove', 'plots');
  } catch {}
  const refused = page.locator('.toast.failed', {hasText: "plots can't be removed"});
  await expect(refused).toContainText('nothing was changed · from the terminal');
  await expect(refused).not.toContainText('every folder');
  await refused.getByRole('button', {name: 'Details'}).click();  // the whole of what the CLI said
  const details = page.getByRole('dialog', {name: "plots can't be removed"});
  await expect(details).toContainText('plots comes with Demo');
  await details.locator('button.key', {hasText: 'Close'}).click();
  await expect(details).toHaveCount(0);
  await page.getByRole('button', {name: /^Notifications/}).click();
  const notes = page.getByRole('dialog', {name: 'Notifications'});
  await expect(notes).toContainText('optim 0.2.0 installed');
  await expect(notes).toContainText('control 0.3.1 installed');
  await shot('bell');
  await page.keyboard.press('Escape');
});

test('with counts on the tabs, Developer is whole inside the list column (pb#327)', async () => {
  cli('package', 'install', 'later');
  const tabs = page.getByRole('tablist', {name: 'Packages'});
  await expect(tabs.getByRole('tab', {name: /Waiting/})).toContainText('1');
  await expect(tabs.getByRole('tab', {name: /Installed/})).toContainText('4');
  const strip = (await tabs.boundingBox())!, last = (await tabs.getByRole('tab', {name: /Developer/}).boundingBox())!;
  expect(last.x + last.width).toBeLessThanOrEqual(strip.x + strip.width);
  expect(await tabs.evaluate(el => el.scrollWidth <= el.clientWidth)).toBe(true);
  await shot('tabs');
  // two-digit counts on Installed, Updates and Waiting still fit
  expect(await tabs.evaluate(el => {
    for (const b of el.querySelectorAll('button')) if (!/Available|Developer/.test(b.textContent ?? '')) {
      const n = b.querySelector('small') ?? b.appendChild(document.createElement('small'));
      n.textContent = '99';
    }
    const box = el.getBoundingClientRect(), dev = [...el.querySelectorAll('button')].at(-1)!.getBoundingClientRect();
    return dev.right <= box.right && el.scrollWidth <= el.clientWidth;
  })).toBe(true);
  await page.getByRole('tab', {name: /Installed/}).click();
});

test('remove from the page', async () => {
  await page.locator('.pp-row', {hasText: 'optim'}).click();
  await page.locator('.bay').getByRole('button', {name: 'Remove'}).click();
  await expect(page.locator('.toast', {hasText: 'optim removed'})).toBeVisible();
  await expect(page.getByRole('group', {name: 'Installed by you'})).not.toContainText('optim');
});
