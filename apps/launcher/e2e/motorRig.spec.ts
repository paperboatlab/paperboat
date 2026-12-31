// What a package needs, checked where it is used (paperboat#1254), on Electron against the real CLI (build/paperboat):
// somebody with one app installs a package from the index, one of whose examples opens with a newer version of an app
// they don't have. Nothing says so until that example is opened; then one key installs the app, or updates it, and the
// example opens. A package nothing of which would work until their own app is newer says so on its page, with one key.

import {_electron as electron, expect, test, type ElectronApplication, type Page} from '@playwright/test';
import {chmodSync, mkdirSync, readFileSync, writeFileSync} from 'node:fs';
import {createHash} from 'node:crypto';
import {join} from 'node:path';
import {execFileSync} from 'node:child_process';
import {closeLauncher, tempHome, removeHome} from './home.ts';

const here = new URL('.', import.meta.url).pathname;
const bin = process.env.PAPERBOAT_BIN || join(here, '../../../build/paperboat');
const home = tempHome('pb-rig-');
const data = join(home, 'data'),
  lab = join(home, 'lab'),
  web = join(home, 'web');
const env = {
  ...process.env,
  PAPERBOAT_HOME: home,
  PAPERBOAT_RUNTIME_DIR: join(home, 'run'),
  PAPERBOAT_DATA_DIR: data,
  PAPERBOAT_BACKENDS: 'native',
  PAPERBOAT_TEST_HTTPS: `file://${web}`,
  PAPERBOAT_GITHUB_API: 'file:///nowhere',
  PAPERBOAT_TEST_PLATFORM: 'linux-x86_64', // its archives name no platforms: Linux x86_64's (pb#415)
};
const cli = (...args: string[]) => execFileSync(bin, args, {env, timeout: 60_000}).toString();
test.describe.configure({mode: 'serial'});
let app: ElectronApplication;
let page: Page;

const shot = async (name: string) => {
  for (const theme of ['light', 'dark']) {
    await page.evaluate(t => (document.documentElement.dataset.theme = t), theme);
    await page.waitForTimeout(600); // the theme's transition
    await page.screenshot({path: join(here, '../test-results', `rig-${name}-${theme}.png`)}).catch(() => {});
  }
};

// <web>/example.org/<top>.tar.gz of the folder <home>/rel/<top>, and its SHA-256
function archive(top: string) {
  const file = join(web, 'example.org', `${top}.tar.gz`);
  mkdirSync(join(web, 'example.org'), {recursive: true});
  execFileSync('tar', ['czf', file, '-C', join(home, 'rel'), top]);
  return `url = "https://example.org/${top}.tar.gz", sha256 = "${createHash('sha256').update(readFileSync(file)).digest('hex')}"`;
}

function entry(name: string, version: string, rest: string) {
  mkdirSync(join(lab, 'packages', name), {recursive: true});
  writeFileSync(
    join(lab, 'packages', name, `${version}.toml`),
    `paperboat-package = 1\n[package]\nname = "${name}"\nversion = "${version}"\ndescription = "${name} for the tests"\n` +
      `license = "MIT"\nrepo = "https://example.org/${name}"\n${rest}`,
  );
}

// a version of an app in the index; with `kits`, it takes <name>-kits and keeps their names in <home>/<name>-kits
function release(name: string, label: string, port: number, version: string, kits = false) {
  const top = `${name}-${version}`,
    dir = join(home, 'rel', top);
  mkdirSync(join(dir, 'bin'), {recursive: true});
  const manifest = `name = "${name}"\nlabel = "${label}"\ndescription = "${label}, an app of the index"\nlaunch = "bin/serve"\nport = ${port}\n`;
  writeFileSync(join(dir, 'app.toml'), manifest);
  writeFileSync(join(dir, 'bin/serve'), '#!/bin/sh\nexec python3 -m http.server "$3" --bind 127.0.0.1 --directory "$1"\n');
  chmodSync(join(dir, 'bin/serve'), 0o755);
  if (kits) {
    writeFileSync(join(dir, 'commands.toml'), 'cli = "bin/kits"\n');
    writeFileSync(
      join(dir, 'addons.toml'),
      `[[handles]]\nkind = "${name}-kit"\nlabel = "${label} kits"\nscope = "user"\n` +
        'install = ["kit", "install", "{name}", "--path", "{dir}"]\nremove = ["kit", "uninstall", "{name}"]\nlist = ["kit", "list", "--json"]\n',
    );
    writeFileSync(
      join(dir, 'bin/kits'),
      `#!/bin/sh\nhave='${join(home, `${name}-kits`)}'; touch "$have"\ncase "$2" in\n` +
        'install) echo "$3" >> "$have" ;;\n' +
        'uninstall) grep -vx "$3" "$have" > "$have.new"; mv "$have.new" "$have" ;;\n' +
        'list) printf \'[\'; sep=; while read -r k; do printf \'%s{"name":"%s"}\' "$sep" "$k"; sep=,; done < "$have"; printf \']\' ;;\n' +
        'esac\n',
    );
    chmodSync(join(dir, 'bin/kits'), 0o755);
  }
  entry(name, version, `[[addon]]\nkind = "app"\nname = "${name}"\nsource = { ${archive(top)} }\n`);
  mkdirSync(join(lab, 'packages', name, version), {recursive: true});
  writeFileSync(join(lab, 'packages', name, version, 'app.toml'), manifest);
}

// `arduino`: Blink, a kit for Patio, and the example Motor rig, which opens with Rig 0.2.0 or later
function arduino() {
  const top = 'arduino-1.0.0',
    dir = join(home, 'rel', top);
  mkdirSync(join(dir, 'motor-rig'), {recursive: true});
  writeFileSync(join(dir, 'kit.toml'), 'name = "blink"\n');
  writeFileSync(join(dir, 'motor-rig/example.toml'), 'kind = "flow"\napp = "rig"\nname = "Motor rig"\n');
  const source = archive(top);
  entry(
    'arduino',
    '1.0.0',
    `[[addon]]\nkind = "patio-kit"\nname = "blink"\nsource = { ${source} }\n` +
      `[[addon]]\nkind = "example"\nname = "motor-rig"\ndescription = "Motor rig"\napp = "rig"\nhost = ">=0.2.0"\nsource = { ${source}, subdir = "motor-rig" }\n`,
  );
}

// `pond`: one kit, which only Patio 1.1.0 or later takes
function pond() {
  const top = 'pond-1.0.0',
    dir = join(home, 'rel', top);
  mkdirSync(dir, {recursive: true});
  writeFileSync(join(dir, 'kit.toml'), 'name = "duck"\n');
  entry('pond', '1.0.0', `[[addon]]\nkind = "patio-kit"\nname = "duck"\nhost = ">=1.1.0"\nsource = { ${archive(top)} }\n`);
}

type Listed = {name: string; installed: {version: string} | null};
const rigVersion = () => (JSON.parse(cli('app', 'list', '--json')) as Listed[]).find(a => a.name === 'rig')?.installed?.version ?? '';
const opened = () => (JSON.parse(cli('session', 'list', '--json')) as {id: string; example: string}[]).filter(s => s.example);

test.beforeAll(async () => {
  mkdirSync(data, {recursive: true});
  writeFileSync(join(data, 'apps.toml'), '');
  mkdirSync(join(lab, 'packages'), {recursive: true});
  writeFileSync(join(lab, 'index.toml'), 'paperboat-index = 1\nname = "lab"\ndescription = "The tests\' index"\n');
  release('patio', 'Patio', 30481, '1.0.0', true);
  release('patio', 'Patio', 30481, '1.1.0', true);
  pond();
  release('rig', 'Rig', 30482, '0.1.0');
  release('rig', 'Rig', 30482, '0.2.0');
  arduino();
  cli('index', 'add', 'lab', lab);
  cli('app', 'install', 'patio@1.0.0');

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
    cli('session', 'stop', '--all');
    cli('daemon', 'stop');
  } catch {}
  execFileSync('chmod', ['-R', 'u+w', home]);
  removeHome(home);
});

const detail = () => page.getByRole('region', {name: 'arduino'});
const openRig = () => detail().getByRole('button', {name: 'Open', exact: true}).click();

test('the package goes in and nothing speaks of the app its Motor rig wants', async () => {
  await page.getByRole('button', {name: 'Packages', exact: true}).click();
  await page.getByRole('tab', {name: /^Available/}).click();
  await page.getByRole('option', {name: /^arduino/}).click();
  await detail().getByRole('button', {name: 'Install', exact: true}).click();
  await expect(detail().getByRole('button', {name: 'Remove'})).toBeVisible({timeout: 60_000});
  expect(readFileSync(join(home, 'patio-kits'), 'utf8')).toBe('blink\n');
  await expect(detail()).not.toContainText('0.2.0');
  await expect(page.getByRole('dialog')).toHaveCount(0);
  expect((JSON.parse(cli('package', 'doctor', '--json')) as {problems: unknown[]}).problems).toEqual([]);
  expect(rigVersion()).toBe('');
});

test('where that version of the app wants a newer Paperboat, its update is named first, with its key', async () => {
  const file = join(lab, 'packages', 'rig', '0.2.0.toml'),
    had = readFileSync(file, 'utf8');
  writeFileSync(file, had.replace('repo = ', 'paperboat = ">=99.0.0"\nrepo = '));
  await openRig();
  const asked = page.getByRole('dialog', {name: 'Update Paperboat first'});
  await expect(asked).toContainText('Motor rig opens with Rig 0.2.0, which needs Paperboat 99.0.0.');
  await expect(asked.getByRole('button', {name: 'Update Paperboat'})).toBeVisible();
  await shot('paperboat-first');
  await asked.getByRole('button', {name: /^Cancel/}).click();
  writeFileSync(file, had);
  expect(rigVersion()).toBe('');
});

test('opening the Motor rig offers the app, and one key installs it and opens the rig', async () => {
  await openRig();
  const asked = page.getByRole('dialog', {name: 'Install Rig?'});
  await expect(asked).toContainText("Motor rig opens with Rig 0.2.0, which you don't have.");
  await shot('install');
  await asked.getByRole('button', {name: /^Cancel/}).click();
  expect(rigVersion()).toBe('');

  await openRig();
  await asked.getByRole('button', {name: 'Install and open'}).click();
  await expect.poll(() => opened().map(s => s.example), {timeout: 90_000}).toEqual(['arduino/motor-rig']);
  expect(rigVersion()).toBe('0.2.0');
});

test('with an older one, the update', async () => {
  cli('session', 'stop', '--all');
  cli('app', 'uninstall', 'rig');
  cli('app', 'install', 'rig@0.1.0');
  await openRig();
  const asked = page.getByRole('dialog', {name: 'Update Rig?'});
  await expect(asked).toContainText('Motor rig opens with Rig 0.2.0; you have 0.1.0.');
  await shot('update');
  await asked.getByRole('button', {name: 'Update and open'}).click();
  await expect.poll(() => opened().map(s => s.example), {timeout: 90_000}).toEqual(['arduino/motor-rig']);
  expect(rigVersion()).toBe('0.2.0');
});

test('a package nothing of which would work yet: one key updates its app and installs it', async () => {
  cli('session', 'stop', '--all');
  const row = page.getByRole('option', {name: /^pond/});
  await page.getByRole('tab', {name: /^Available/}).click();
  await expect(row.getByRole('button')).toHaveCount(0); // it is installed from its page, which says why
  await row.click();
  const pond = page.getByRole('region', {name: 'pond'});
  await expect(pond).toContainText('needs Patio 1.1.0: 1.0.0 → 1.1.0, offered with the install');
  await shot('one-key');
  await pond.getByRole('button', {name: 'Install and update Patio'}).click();
  await expect(pond.getByRole('button', {name: 'Remove'})).toBeVisible({timeout: 90_000});
  expect(readFileSync(join(home, 'patio-kits'), 'utf8')).toContain('duck\n');
  expect((JSON.parse(cli('app', 'list', '--json')) as Listed[]).find(a => a.name === 'patio')?.installed?.version).toBe('1.1.0');
});
