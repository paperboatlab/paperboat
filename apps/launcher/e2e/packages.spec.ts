// The Packages page (pb#258) on Electron against the real CLI (build/paperboat): an index of its own whose packages'
// app packages are kept already (nothing is fetched), an installed app that takes their kind and has one of them come
// with it. Installs from the page, a change from the terminal, and the app's package, each said in the bell. Make a
// package… from a folder's files (paperboat#259), its toast's Save as .pbpkg…, and a hub's package in From your hubs.

import {_electron as electron, expect, test, type ElectronApplication, type Page} from '@playwright/test';
import {chmodSync, existsSync, mkdirSync, readFileSync, rmSync, writeFileSync} from 'node:fs';
import {join} from 'node:path';
import {execFileSync} from 'node:child_process';
import {closeLauncher, tempHome, removeHome} from './home.ts';
import {windowFits} from './windows.ts';

const here = new URL('.', import.meta.url).pathname;
const bin = process.env.PAPERBOAT_BIN || join(here, '../../../build/paperboat');
const home = tempHome('pb-packages-');
const data = join(home, 'data'),
  lab = join(home, 'lab');
const env = {
  ...process.env,
  PAPERBOAT_HOME: home,
  PAPERBOAT_RUNTIME_DIR: join(home, 'run'),
  PAPERBOAT_DATA_DIR: data,
  PAPERBOAT_BACKENDS: 'native',
};
const cli = (...args: string[]) => execFileSync(bin, args, {env, timeout: 30_000}).toString();
const CONFLICT = [
  'Cannot install numerics==1.26.4 and signals==1.17.0: their versions conflict.',
  'The conflict is caused by:',
  'The user requested numerics==1.26.4',
  'signals 1.17.0 depends on numerics>=2.0',
];
test.describe.configure({mode: 'serial'});
let app: ElectronApplication;
let page: Page;

const shot = (name: string) => page.screenshot({path: join(here, '../test-results', `packages-${name}.png`)}).catch(() => {});

// a package of the index: one demo-kit app package, its source kept as an earlier install would have (by its commit, pb#404)
function kit(name: string, version: string, description: string, label = '') {
  const commit = `${'0123456789abcdef'.repeat(2)}01234567`;
  mkdirSync(join(lab, 'packages', name), {recursive: true});
  writeFileSync(
    join(lab, 'packages', name, `${version}.toml`),
    `paperboat-package = 1\n[package]\nname = "${name}"\nversion = "${version}"\n` +
      `${label && `label = "${label}"\n`}description = "${description}"\nlicense = "MIT"\n[[addon]]\nkind = "demo-kit"\nname = "${name}"\nprovides = ["${name}_block"]\n` +
      `source = { git = "https://example.invalid/${name}.git", tag = "v${version}", commit = "${commit}" }\n`,
  );
  const kept = join(home, 'packages/src', name, `${version}-addons`, `demo-kit-${name}-${commit}`);
  mkdirSync(kept, {recursive: true});
  writeFileSync(join(kept, 'kit.toml'), `name = "${name}"\n`);
}

test.beforeAll(async () => {
  // demo, installed: it takes demo-kit app packages (a script that keeps their names), and plots comes with it
  const demo = join(home, 'apps/demo');
  mkdirSync(join(demo, 'bin'), {recursive: true});
  mkdirSync(data, {recursive: true});
  writeFileSync(join(home, 'apps/demo.toml'), 'version = "0.1.6"\nfrom = ""\n');
  writeFileSync(join(demo, 'commands.toml'), 'cli = "bin/demo"\n');
  writeFileSync(
    join(demo, 'addons.toml'),
    '[[handles]]\nkind = "demo-kit"\nlabel = "Demo kits"\nscope = "user"\n' +
      'install = ["kit", "install", "{name}", "--path", "{dir}"]\nremove = ["kit", "uninstall", "{name}"]\nlist = ["kit", "list", "--json"]\n' +
      'make = [".kit"]\n',
  );
  const kept = join(home, 'demo-kits');
  writeFileSync(
    join(demo, 'bin/demo'),
    `#!/bin/sh\nf='${kept}'; touch "$f"\n` +
      '[ "$2" = install ] && echo "$3" >> "$f"\n[ "$2" = uninstall ] && { grep -vx "$3" "$f" > "$f.t"; mv "$f.t" "$f"; }\n' +
      '[ "$2" = list ] && { printf "["; sed \'s/.*/{"name":"&"}/\' "$f" | paste -sd, - | tr -d "\\n"; echo "]"; }\nexit 0\n',
  );
  chmodSync(join(demo, 'bin/demo'), 0o755);
  writeFileSync(
    join(data, 'apps.toml'),
    '[[apps]]\nname = "demo"\nlabel = "Demo"\nrepo = "x/demo"\ndescription = "A demo app"\nlaunch = "bin/demo"\nport = 27411\n' +
      'uses = ["demo-kit"]\npackages = { plots = "0.4.1" }\n',
  );
  mkdirSync(join(lab, 'packages'), {recursive: true});
  writeFileSync(join(lab, 'index.toml'), 'paperboat-index = 1\nname = "lab"\ndescription = "The tests\' index"\n');
  kit('control', '0.3.1', 'Controllers and observers');
  kit('plots', '0.4.1', 'Plots for demo');
  kit('optim', '0.2.0', 'Optimizers');
  // an app package of a kind nothing takes: it waits, which only its row and its page say (paperboat#1254)
  mkdirSync(join(lab, 'packages', 'later'), {recursive: true});
  writeFileSync(
    join(lab, 'packages', 'later', '1.0.0.toml'),
    'paperboat-package = 1\n[package]\nname = "later"\nversion = "1.0.0"\n' +
      'description = "Waits for its kind"\nlicense = "MIT"\n[[addon]]\nkind = "nobody-takes"\nname = "later"\n' +
      `source = { git = "https://example.invalid/later.git", tag = "v1.0.0", commit = "${'0123456789abcdef'.repeat(2)}01234567" }\n`,
  );
  // a package of a runtime whose resolver never finds versions that fit, and says why in several lines
  writeFileSync(
    join(home, 'runtimes/libs.runtime.toml'),
    'name = "libs"\nversion = "1.0"\nprotocol = "paperboat-runtime/0"\nmodes = ["exec"]\n[native]\nrequires = "sh"\n' +
      '[packages]\nkind = "demo-lib"\nrun = ["sh", "-c", "{script}"]\nstart = "true; "\nuser_start = "true; "\nuser_check = "true; "\n' +
      `user_check_end = '''printf "CONFLICT %s\\n" ${CONFLICT.map(l => `"${l}"`).join(' ')}; exit 3'''\n` +
      'add = "true; "\nadd_version = "true; "\nremove = "true; "\nlist = "true"\n',
  );
  mkdirSync(join(lab, 'packages/swingup'), {recursive: true});
  writeFileSync(
    join(lab, 'packages/swingup/0.2.0.toml'),
    'paperboat-package = 1\n[package]\nname = "swingup"\nversion = "0.2.0"\n' +
      'description = "Swing-up of the Furuta pendulum"\nlicense = "MIT"\n[[addon]]\nkind = "demo-lib"\nname = "numerics"\nsource = { registry = "Libs", version = "1.26.4" }\n',
  );
  cli('index', 'add', 'lab', lab);

  mkdirSync(join(home, 'user')); // the person's home folder: a path in it is said from ~
  app = await electron.launch({
    args: [join(here, '..'), ...(process.env.CI ? ['--no-sandbox', '--disable-gpu'] : [])],
    env: {...env, PAPERBOAT_BIN: bin, XDG_DATA_HOME: join(home, 'xdg'), HOME: join(home, 'user')},
  });
  page = await app.firstWindow();
  await page.setViewportSize({width: 1440, height: 900});
});

test.afterAll(async () => {
  await closeLauncher(app);
  for (const args of [
    ['session', 'stop', '--all'],
    ['daemon', 'stop'],
  ])
    try {
      cli(...args);
    } catch {}
  removeHome(home);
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
  await page.getByRole('button', {name: 'Packages', exact: true}).click();
  await expect(page.getByText('No packages yet')).toBeVisible();
  await expect(page.getByRole('tab', {name: /Waiting/})).toHaveCount(0); // nothing waits
  await page.getByRole('tab', {name: /Available/}).click();
  await expect(page.locator('.pp-row')).toHaveCount(5);
  const search = page.getByRole('searchbox', {name: 'Search packages and examples'});
  await search.fill('observ');
  await expect(page.locator('.pp-row')).toHaveCount(1);
  await expect(page.locator('.pp-row')).toContainText('control');
  await expect(page.locator('.foot')).toContainText('lab · 5 packages');
  await shot('available');
  await search.press('Escape'); // takes the words out, the list whole again
  await expect(search).toHaveValue('');
  await expect(page.locator('.pp-row')).toHaveCount(5);
});

test('install from the page: one toast, with the words paperboatd sent back', async () => {
  await page.locator('.pp-row', {hasText: 'control'}).getByRole('button', {name: 'Install'}).click();
  await expect(page.locator('.toast', {hasText: 'control 0.3.1 installed'})).toContainText('from the Launcher');
  await expect(page.locator('.toast', {hasText: 'Installing control'})).toHaveCount(0); // the working one turned into it
  await expect(page.locator('.pp-row', {hasText: 'control'})).toContainText('installed');
  await page.getByRole('tab', {name: /Installed/}).click();
  await expect(page.getByRole('group', {name: 'Installed by you'})).toContainText('control');
});

test("the app's package: Developer's doctor finds it missing, Repair installs it, it comes with Demo", async () => {
  await page.getByRole('tab', {name: /Developer/}).click();
  // the loose app packages in the list; the doctor and the kinds beside it, each kind with who takes it
  await expect(page.locator('.bay .detail-card-head b')).toHaveText(['Doctor', 'Kinds']);
  await expect(page.locator('.packages-page > .panel .detail-card-head b')).toHaveText('Loose app packages');
  await expect(page.locator('.bay .pp-example', {hasText: 'demo-kit'}).locator('small')).toHaveText('Demo');
  // no icon column: a row's words stand under the card's title
  const title = (await page.locator('.bay .detail-card-head b', {hasText: 'Kinds'}).boundingBox())!;
  expect((await page.locator('.bay .pp-example b').first().boundingBox())!.x).toBeCloseTo(title.x, 0);
  await expect(page.locator('.bay .pp-doctor')).toContainText('plots');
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
  await expect(refused).toContainText('plots comes with Demo: it goes when Demo goes');
  await expect(refused.getByRole('button', {name: 'Details'})).toHaveCount(0); // one line, and the toast has it whole
  await page.getByRole('button', {name: /^Notifications/}).click();
  const notes = page.getByRole('dialog', {name: 'Notifications'});
  await expect(notes).toContainText('optim 0.2.0 installed');
  await expect(notes).toContainText('control 0.3.1 installed');
  await shot('bell');
  await page.keyboard.press('Escape');
});

test('a refused install says why, and Details has every line of what the CLI said', async () => {
  await page.getByRole('tab', {name: /Available/}).click();
  await page.getByRole('searchbox', {name: 'Search packages and examples'}).fill('swingup');
  await page.locator('.pp-row', {hasText: 'swingup'}).getByRole('button', {name: 'Install'}).click();
  const refused = page.locator('.toast.failed', {hasText: "swingup can't be installed"});
  await expect(refused).toContainText(`${CONFLICT[0]} · nothing was changed · from the Launcher`);
  await refused.getByRole('button', {name: 'Details'}).click();
  const details = page.getByRole('dialog', {name: "swingup can't be installed"});
  for (const line of CONFLICT) await expect(details).toContainText(line);
  await windowFits(app, page);
  await page.keyboard.press('Escape');
  await expect(details).toHaveCount(0);
  await page.getByRole('tab', {name: /Installed/}).click();
});

test('Updates: Update all stands over the list', async () => {
  kit('control', '0.4.0', 'Controllers and observers');
  cli('index', 'update', 'lab');
  await page.getByRole('tab', {name: /Available/}).click();
  await page.getByRole('button', {name: 'Update index'}).click();
  await page.getByRole('tab', {name: /Updates/}).click();
  await page.getByRole('button', {name: 'Update all'}).click();
  await expect(page.getByRole('button', {name: 'Update all'})).toHaveCount(0); // nothing left to update
  await expect(page.getByText('Everything is the newest its index has.')).toBeVisible();
  await page.getByRole('tab', {name: /Installed/}).click();
});

test('with counts on the tabs, Developer is whole inside the list column (pb#327)', async () => {
  cli('package', 'install', 'later');
  const tabs = page.getByRole('tablist', {name: 'Packages'});
  await expect(tabs.getByRole('tab', {name: /Waiting/})).toHaveCount(0); // a waiting part counts nowhere
  await expect(tabs.getByRole('tab', {name: /Installed/})).toContainText('4');
  const later = page.locator('.pp-row', {hasText: 'later'});
  await expect(later).toContainText('1.0.0 · waits for an app or runtime that takes nobody-takes'); // nothing of it works here
  await expect(later.locator('.pp-end')).toHaveCount(0);
  const strip = (await tabs.boundingBox())!,
    last = (await tabs.getByRole('tab', {name: /Developer/}).boundingBox())!;
  expect(last.x + last.width).toBeLessThanOrEqual(strip.x + strip.width);
  expect(await tabs.evaluate(el => el.scrollWidth <= el.clientWidth)).toBe(true);
  await shot('tabs');
  // two-digit counts on Installed and Updates still fit
  expect(
    await tabs.evaluate(el => {
      for (const b of el.querySelectorAll('button'))
        if (!/Available|Developer/.test(b.textContent ?? '')) {
          const n = b.querySelector('small') ?? b.appendChild(document.createElement('small'));
          n.textContent = '99';
        }
      const box = el.getBoundingClientRect(),
        dev = [...el.querySelectorAll('button')].at(-1)!.getBoundingClientRect();
      return dev.right <= box.right && el.scrollWidth <= el.clientWidth;
    }),
  ).toBe(true);
  await page.getByRole('tab', {name: /Installed/}).click();
});

test('remove from the page, once: a reload leaves no stream of the page before it (QA of 0.6.0, N9)', async () => {
  await page.reload();
  await page.getByRole('button', {name: 'Packages', exact: true}).click();
  await page.getByRole('tab', {name: /Installed/}).click();
  await page.locator('.pp-row', {hasText: 'optim'}).click();
  await page.locator('.bay').getByRole('button', {name: 'Remove'}).click();
  const removed = page.locator('.toast', {hasText: 'optim removed'});
  await expect(removed).toBeVisible();
  await page.waitForTimeout(1500); // the events of a stream left from before the reload come later
  await expect(removed).toHaveCount(1);
  await expect(page.getByRole('group', {name: 'Installed by you'})).not.toContainText('optim');
});

// the + at the end of the tabs
const add = async (item: string) => {
  await page.getByRole('button', {name: 'Add a package'}).click();
  await page.getByRole('menuitem', {name: item}).click();
};

// the system's folder dialog, answered in turn by the paths given (main's dialog: no window to click)
const answer = (...paths: string[]) =>
  app.evaluate(({dialog}, queue) => {
    dialog.showOpenDialog = (async () => ({canceled: false, filePaths: [queue.shift()!]})) as typeof dialog.showOpenDialog;
  }, paths);

test('Install from…: a .pbpkg is chosen with the file dialog, not typed', async () => {
  await page.getByRole('button', {name: 'Packages', exact: true}).click();
  await page.getByRole('button', {name: 'Add a package'}).click();
  const from = page.getByRole('menuitem', {name: 'Install from…'});
  await expect(from).toHaveAttribute('title', 'Install from a Git address, a folder or a .pbpkg file');
  await from.click();
  const d = page.getByRole('dialog', {name: 'Install from Git or disk'});
  await answer(join(home, 'tools.pbpkg'));
  await d.getByRole('button', {name: 'Choose a file…'}).click();
  await expect(d.getByRole('textbox', {name: 'Folder, file or Git URL'})).toHaveValue(join(home, 'tools.pbpkg'));
  await windowFits(app, page);
  // the two keys leave the path its own line
  expect((await d.getByRole('textbox', {name: 'Folder, file or Git URL'}).boundingBox())!.width).toBeGreaterThan(300);
  await d.getByRole('button', {name: 'Cancel'}).click();
});

test("Make a package…: a folder's selected files, preview, output and save", async () => {
  const work = join(home, 'work'),
    made = join(home, 'user/made');
  mkdirSync(join(work, 'lib'), {recursive: true});
  mkdirSync(join(work, 'data'), {recursive: true});
  writeFileSync(join(work, 'lib/level.kit'), 'one\n');
  writeFileSync(join(work, 'lib/tank.kit'), 'two\n');
  writeFileSync(join(work, 'data/flow.csv'), '1,2\n');
  await page.getByRole('button', {name: 'Packages', exact: true}).click();
  await page.getByRole('tab', {name: /Installed/}).click();
  await add('Make a package…');
  const d = page.getByRole('dialog', {name: 'Make a package'});
  await expect(d.getByRole('textbox', {name: 'Name'})).toBeFocused();
  await answer(work, made);
  await d.getByRole('button', {name: 'Choose a folder…'}).click();
  await expect(d.locator('.make-files')).toContainText('lib/level.kit');
  await expect(d.locator('.make-files')).toContainText('Demo kits');
  await expect(d.locator('.make-files')).toContainText('data/flow.csv');
  await expect(d.getByRole('checkbox', {name: /flow\.csv/})).toBeDisabled();
  await windowFits(app, page);
  await d.getByRole('checkbox', {name: /tank\.kit/}).uncheck();
  // a name the CLI refuses, refused here first with why: Make never on for one that then fails (review of #339)
  await d.getByRole('textbox', {name: 'Name'}).fill('My_Tools');
  await expect(d.getByRole('alert')).toHaveText("My_Tools isn't a package name: a-z, 0-9 and -");
  await expect(d.getByRole('button', {name: 'Make package'})).toBeDisabled();
  await d.getByRole('textbox', {name: 'Name'}).fill('mytools');
  await expect(d.getByRole('alert')).toHaveCount(0);
  await expect(d.locator('.make-becomes')).toContainText('mytools');
  await expect(d.locator('.make-becomes')).toContainText('level.kit');
  await expect(d.locator('.make-becomes')).not.toContainText('tank.kit');
  await expect(d.getByRole('button', {name: 'Make package'})).toBeDisabled(); // no folder to make it in yet
  await d.getByRole('button', {name: 'Choose…', exact: true}).click();
  await expect(d.locator('.make-where')).toContainText('~/made/mytools');
  await shot('make');
  await d.getByRole('button', {name: 'Make package'}).click();
  const toast = page.locator('.toast', {hasText: 'mytools 0.1.0 made'});
  await expect(toast).toContainText('in ~/made/mytools · installed for you · 1 app package');
  await expect(page.getByRole('dialog', {name: 'Make a package'})).toHaveCount(0);
  expect(existsSync(join(made, 'mytools/demo-kit/level.kit'))).toBe(true);
  expect(existsSync(join(made, 'mytools/demo-kit/tank.kit'))).toBe(false);
  await expect(page.getByRole('group', {name: 'Installed by you'})).toContainText('mytools');
  await shot('made');
  // Save as .pbpkg…: package pack, into the folder chosen
  const shared = join(home, 'shared');
  mkdirSync(shared, {recursive: true});
  await answer(shared);
  await toast.getByRole('button', {name: 'Save as .pbpkg…'}).click();
  // its toast shows while it packs: the file, once it says packed
  await expect(page.locator('.toast', {hasText: 'packed mytools 0.1.0'})).toBeVisible();
  await expect.poll(() => existsSync(join(shared, 'mytools-0.1.0.pbpkg'))).toBe(true);
  // a key used, its toast leaves; the bell keeps the note and its keys
  await expect(toast).toHaveCount(0);
  await page.getByRole('button', {name: /^Notifications/}).click();
  await page
    .getByRole('dialog', {name: 'Notifications'})
    .locator('li', {hasText: 'mytools 0.1.0 made'})
    .first()
    .getByRole('button', {name: 'Show in Packages'})
    .click();
  await expect(page.locator('.bay')).toContainText('mytools');
});

test('Make: a name an installed package from elsewhere has is warned, not refused', async () => {
  try {
    cli('package', 'install', 'control');
  } catch {}
  const source = join(home, 'warning-source');
  mkdirSync(source, {recursive: true});
  writeFileSync(join(source, 'warning.kit'), 'warning\n');
  await page.getByRole('button', {name: 'Packages', exact: true}).click();
  await add('Make a package…');
  const d = page.getByRole('dialog', {name: 'Make a package'});
  await answer(source);
  await d.getByRole('button', {name: 'Choose a folder…'}).click();
  await d.getByRole('textbox', {name: 'Name'}).fill('control');
  await expect(d.locator('.make-taken')).toContainText('A package named control is installed');
  await expect(d.locator('.make-taken')).toContainText('from lab');
  await d.getByRole('button', {name: 'Cancel'}).click();
  await expect(d).toHaveCount(0);
});

test('Make retries after a refused write without losing its selected files or source', async () => {
  // Start without the destination remembered by the earlier folder test.
  await page.evaluate(() => localStorage.removeItem('paperboat.make.folder'));
  const source = join(home, 'retry-source'),
    destination = join(home, 'retry-destination'),
    there = join(destination, 'retryable');
  mkdirSync(join(source, 'lib'), {recursive: true});
  mkdirSync(there, {recursive: true});
  writeFileSync(join(source, 'lib/valve.kit'), 'valve\n');
  await page.getByRole('button', {name: 'Packages', exact: true}).click();
  await add('Make a package…');
  const d = page.getByRole('dialog', {name: 'Make a package'});
  await answer(source, destination);
  await d.getByRole('button', {name: 'Choose a folder…'}).click();
  await expect(d.locator('.make-files')).toContainText('lib/valve.kit');
  await d.getByRole('textbox', {name: 'Name'}).fill('retryable');
  await d.getByRole('button', {name: 'Choose…', exact: true}).click();
  // the package's folder is there already: said before Make, which waits for another name or place
  const make = d.getByRole('button', {name: 'Make package'});
  await expect(make).toBeDisabled();
  rmSync(there, {recursive: true, force: true});
  await d.getByRole('textbox', {name: 'Name'}).fill('retryabl');
  await d.getByRole('textbox', {name: 'Name'}).fill('retryable');
  await expect(make).toBeEnabled();
  // a place that can't be written (a file has its name): the CLI refuses, and the dialog stays as it was
  rmSync(destination, {recursive: true, force: true});
  writeFileSync(destination, '');
  await make.click();
  await expect(page.locator('.toast.failed', {hasText: 'retryable'})).toBeVisible();
  await expect(d).toBeVisible();
  rmSync(destination);
  mkdirSync(destination);
  await make.click();
  await expect(page.locator('.toast', {hasText: 'retryable 0.1.0 made'})).toBeVisible();
  expect(existsSync(join(destination, 'retryable/demo-kit/valve.kit'))).toBe(true);
});

test("From your hubs: a hub's package in its own group, with the hub's name; it updates with the hub", async () => {
  await page.getByRole('button', {name: 'Packages', exact: true}).click();
  const hub = join(home, 'inventory-study'),
    mine = join(home, 'hubwork');
  mkdirSync(join(hub, '.paperboat'), {recursive: true});
  writeFileSync(join(hub, '.paperboat/hub.toml'), 'id = "h2"\nname = "Inventory study"\n');
  mkdirSync(mine, {recursive: true});
  writeFileSync(join(mine, 'pump.kit'), 'pump\n');
  cli('package', 'make', 'inventorykit', join(mine, 'pump.kit'), '--hub', hub);
  cli('package', 'install', '--from', join(hub, 'packages/inventorykit'), '--hub', hub);
  const group = page.getByRole('group', {name: 'From your hubs'});
  await expect(group).toContainText('inventorykit');
  await expect(group).toContainText('Inventory study');
  await group.locator('.pp-row', {hasText: 'inventorykit'}).click();
  const bay = page.locator('.bay');
  await expect(bay).toContainText('From hub Inventory study');
  await expect(bay.locator('.pp-hub-badge')).toHaveAttribute('title', 'It lives in the hub Inventory study: it updates with the hub');
  await expect(bay).toContainText('unverified');
  await expect(bay).toContainText('hub:Inventory study packages/inventorykit');
  await expect(bay).toContainText(', when the hub opened');
  await expect(bay.getByRole('button', {name: 'Remove'})).toBeVisible();
  await shot('from-hub');
});

test("Make from a hub: the hub's files, not its packages/; made in the hub and installed from it; back to a folder", async () => {
  await page.getByRole('button', {name: 'Packages', exact: true}).click();
  const hub = join(home, 'pump-study'),
    prior = join(home, 'hub-source');
  mkdirSync(join(hub, '.paperboat'), {recursive: true});
  writeFileSync(join(hub, '.paperboat/hub.toml'), 'id = "h1"\nname = "Pump study"\n');
  mkdirSync(prior, {recursive: true});
  writeFileSync(join(prior, 'pump.kit'), 'pump\n');
  cli('package', 'make', 'pumpkit', join(prior, 'pump.kit'), '--hub', hub);
  cli('package', 'install', '--from', join(hub, 'packages/pumpkit'), '--hub', hub);
  cli('hub', 'add', hub); // the hubs the Launcher lists are the CLI's own
  mkdirSync(join(hub, 'lib'), {recursive: true});
  writeFileSync(join(hub, 'lib/valve.kit'), 'valve\n');
  await add('Make a package…');
  const d = page.getByRole('dialog', {name: 'Make a package'});
  await expect(d.getByRole('button', {name: 'Hub'})).toHaveCount(1);
  await expect(d.getByRole('button', {name: 'Choose a folder…'})).toHaveCount(1);
  await d.getByRole('button', {name: 'Hub'}).click();
  await page.getByRole('menu', {name: 'Hub'}).getByText('Pump study').click();
  await expect(d.locator('.make-files')).toContainText('lib/valve.kit');
  await expect(d.getByRole('button', {name: 'Hub'})).toHaveCount(1);
  await expect(d.getByRole('button', {name: 'Choose a folder…'})).toHaveCount(1);
  await expect(d.locator('.make-files')).not.toContainText('pump.kit'); // packages/pumpkit: made before, not a file of yours
  await d.getByRole('textbox', {name: 'Name'}).fill('pumpkit');
  await expect(d.locator('.make-taken')).toHaveCount(0);
  await d.getByRole('textbox', {name: 'Name'}).fill('valves');
  await expect(d.locator('.make-where')).toContainText('Pump study');
  await shot('make-hub');
  await d.getByRole('button', {name: 'Make package'}).click();
  await expect(page.locator('.toast', {hasText: 'valves 0.1.0 made'})).toContainText(
    'in Pump study/packages/valves · installed for you · 1 app package',
  );
  expect(existsSync(join(hub, 'packages/valves/demo-kit/valve.kit'))).toBe(true);
  await expect(page.getByRole('group', {name: 'From your hubs'})).toContainText('valves');
  // A folder again: the hub's files go, and Make waits for yours
  await add('Make a package…');
  await d.getByRole('button', {name: 'Hub'}).click();
  await page.getByRole('menu', {name: 'Hub'}).getByText('Pump study').click();
  await expect(d.locator('.make-files')).toContainText('lib/valve.kit');
  await d.getByRole('button', {name: 'Hub'}).click();
  await page.getByRole('menu', {name: 'Hub'}).getByText('A folder').click();
  await expect(d.getByRole('group', {name: 'Files'}).getByRole('checkbox')).toHaveCount(0);
  await d.getByRole('button', {name: 'Cancel'}).click();
});

test('what a package brings the apps is app packages, under their app: the names of the list, any other kind as it was', async () => {
  const commit = `${'0123456789abcdef'.repeat(2)}01234567`;
  const brings = (kind: string, name: string) =>
    `[[addon]]\nkind = "${kind}"\nname = "${name}"\nsource = { git = "https://example.invalid/${name}.git", tag = "v1.0.0", commit = "${commit}" }\n`;
  mkdirSync(join(lab, 'packages', 'bundle'), {recursive: true});
  writeFileSync(
    join(lab, 'packages', 'bundle', '1.0.0.toml'),
    'paperboat-package = 1\n[package]\nname = "bundle"\nversion = "1.0.0"\ndescription = "A piece for several apps"\nlicense = "MIT"\n' +
      [
        ['toolkit', 'Pendulum'],
        ['julia-package', 'Plots'],
        ['modelica-library', 'Buildings'],
        ['python-package', 'numpy'],
        ['nobody-takes', 'weekly-report'],
        ['example', 'swing-up'],
      ]
        .map(([k, n]) => brings(k, n))
        .join(''),
  );
  cli('index', 'update', 'lab');
  await page.getByRole('tab', {name: /Available/}).click();
  await page.getByRole('button', {name: 'Update index'}).click();
  await page.locator('.pp-row', {hasText: 'bundle'}).click();
  const card = page.locator('.detail-card', {hasText: 'App packages'});
  await expect(card.locator('.detail-card-head b')).toHaveText('App packages');
  await expect(card.locator('.count')).toHaveText('5');
  await expect(card.locator('thead th').first()).toHaveText('For');
  // its example has its own card, and no row here
  await expect(card).not.toContainText('swing-up');
  await expect(page.locator('.detail-card', {has: page.locator('.detail-card-head b', {hasText: 'Examples'})})).toContainText('swing-up');
  const goes = card.locator('tbody tr td:first-child');
  // the app's file-tree mark, then toolkits, Julia packages, Modelica packages; Python's and a kind nothing takes keep their words
  await expect(goes).toHaveText([
    'toolkits · waiting', // no Simplicial installed here
    'Julia packages',
    'Modelica packages',
    'Python package · python',
    'Nobody takes · waiting',
  ]);
  await expect(goes.locator('[role=img]')).toHaveText(['', '', '']);
  await expect(goes.locator('[role=img]')).toHaveCount(3);
  await expect(goes.nth(0).locator('[role=img]')).toHaveAttribute('aria-label', 'Simplicial');
  await expect(goes.nth(1).locator('[role=img]')).toHaveAttribute('aria-label', 'Julix');
  await expect(goes.nth(2).locator('[role=img]')).toHaveAttribute('aria-label', 'Articula');
  await expect(goes.nth(1).locator('[role=img] svg')).toBeVisible();
  await expect(page.locator('.bay')).not.toContainText('Goes to');
  await expect(page.locator('.bay')).not.toContainText('It adds');
  await expect(page.locator('.bay')).not.toContainText('Modelica librar');
  await shot('app-packages');
  // an installed package's card says it too
  await page.getByRole('tab', {name: /Installed/}).click();
  await page.locator('.pp-row', {hasText: 'mytools'}).click();
  await expect(page.locator('.detail-card-head b', {hasText: 'App packages'})).toBeVisible();
  await expect(page.locator('.bay')).not.toContainText('Add-ons');
  await expect(page.locator('.pp-row', {hasText: 'mytools'})).toContainText('1 app package');
});

test('with a hub in use, Install puts the package in for you and lists it in the hub', async () => {
  const hub = join(home, 'tank-study'),
    file = join(hub, '.paperboat/hub.toml'),
    loose = join(home, 'loose');
  mkdirSync(join(hub, '.paperboat'), {recursive: true});
  writeFileSync(file, 'id = "h3"\nname = "Tank study"\n');
  cli('hub', 'add', hub);
  kit('levelview', '1.0.0', 'Level sensors for tanks', 'Level view');
  kit('filters', '2.1.0', 'Filters for tanks');
  cli('index', 'update', 'lab');
  mkdirSync(loose, {recursive: true});
  writeFileSync(join(loose, 'loose.kit'), 'loose\n');
  cli('package', 'make', 'loosekit', join(loose, 'loose.kit'), '--to', loose);
  const pill = page.locator('header.bar .pb-hub-pill');
  await pill.click();
  const hubs = page.getByRole('dialog', {name: 'Hubs'});
  await hubs.locator('.item-row', {hasText: 'Tank study'}).click();
  await hubs.getByRole('button', {name: 'Use this hub'}).click();
  await expect(pill).toContainText(/Tank study\s*·\s*local/);
  await page.keyboard.press('Escape');

  // the Packages page's Install
  await page.getByRole('button', {name: 'Packages', exact: true}).click();
  await page.getByRole('tab', {name: /Available/}).click();
  await page.getByRole('button', {name: 'Update index'}).click();
  await page.getByRole('searchbox', {name: 'Search packages and examples'}).fill('levelview');
  await page.locator('.pp-row', {hasText: 'levelview'}).getByRole('button', {name: 'Install'}).click();
  // the message calls it by its label
  await expect(page.locator('.toast', {hasText: 'Level view 1.0.0 installed'})).toContainText('added to Tank study');
  expect(readFileSync(file, 'utf8')).toContain('[packages]\nlevelview = "^1.0.0"\n');
  await shot('hub-install');

  // Ctrl K's
  await page.keyboard.press('ControlOrMeta+k');
  await page.locator('.search input').fill('filters');
  await page.locator('.search-row', {hasText: 'filters'}).first().click();
  const offer = page.getByRole('dialog', {name: 'Install filters?'});
  await windowFits(app, page);
  await offer.getByRole('button', {name: 'Install', exact: true}).click();
  await expect(page.locator('.toast', {hasText: 'filters 2.1.0 installed'})).toContainText('added to Tank study');
  expect(readFileSync(file, 'utf8')).toContain('filters = "^2.1.0"\n');

  // Install from… a folder that isn't the hub's: installed for you, and the hub's needs stay as they are
  const needs = readFileSync(file, 'utf8');
  await add('Install from…');
  const from = page.getByRole('dialog', {name: 'Install from Git or disk'});
  await from.getByRole('textbox', {name: 'Folder, file or Git URL'}).fill(join(loose, 'loosekit'));
  await from.getByRole('button', {name: 'Install', exact: true}).click();
  await expect(page.locator('.toast', {hasText: 'loosekit 0.1.0 installed'})).toBeVisible();
  expect(readFileSync(file, 'utf8')).toBe(needs);

  await pill.click();
  await hubs.locator('.item-row', {hasText: 'Tank study'}).click();
  await hubs.getByRole('button', {name: 'Close hub'}).click();
  await expect(pill).toContainText('connect');
  await page.keyboard.press('Escape');
});

// Last: it leaves a runtime that can't be asked.
test("Developer's doctor lists a runtime it couldn't check with what is wrong, so it doesn't say all is well", async () => {
  // a runtime whose list fails once `broken` is there, with one app package of yours on its record
  const broken = join(home, 'oldlang-broken'),
    manifest = join(home, 'oldlang.runtime.toml');
  writeFileSync(
    manifest,
    'name = "oldlang"\nversion = "1.0"\nprotocol = "paperboat-runtime/0"\nmodes = ["exec"]\n[native]\nrequires = "sh"\n' +
      '[packages]\nkind = "old-lib"\nrun = ["sh", "-c", "{script}"]\nstart = "true; "\nuser_start = "true; "\n' +
      `add = "true; "\nremove = "true; "\nlist = '[ ! -e "${broken}" ] || exit 7; echo "PKG Thing 1"'\n`,
  );
  cli('addon', 'add', 'runtime', manifest);
  cli('addon', 'add', 'old-lib', 'Thing');
  writeFileSync(broken, '');
  await page.getByRole('tab', {name: /Developer/}).click();
  await page.locator('.bay').getByRole('button', {name: 'Check again'}).click();
  const doctor = page.locator('.bay .pp-doctor');
  await expect(doctor).toContainText("oldlang's packages weren't checked");
  await expect(doctor).not.toContainText('Nothing to fix');
  await shot('unchecked');
});
