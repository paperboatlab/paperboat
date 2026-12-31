// What a package needs of an app (paperboat#1254), on Electron against the real CLI (build/paperboat). An update that
// would leave a part of a package waiting asks first and names it: Cancel changes nothing, and after the update the
// package is still there with that part waiting. A package whose newest version needs a newer app is listed at the one
// the app takes, with the sentence on the newer one and the key that updates the app.

import {_electron as electron, expect, test, type ElectronApplication, type Page} from '@playwright/test';
import {chmodSync, mkdirSync, readFileSync, writeFileSync} from 'node:fs';
import {createHash} from 'node:crypto';
import {join} from 'node:path';
import {execFileSync} from 'node:child_process';
import {closeLauncher, tempHome, removeHome} from './home.ts';

const here = new URL('.', import.meta.url).pathname;
const bin = process.env.PAPERBOAT_BIN || join(here, '../../../build/paperboat');
const home = tempHome('pb-leaves-');
const data = join(home, 'data'),
  lab = join(home, 'lab'),
  web = join(home, 'web'),
  garden = join(home, 'garden');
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
    await page.screenshot({path: join(here, '../test-results', `leaves-${name}-${theme}.png`)}).catch(() => {});
  }
};

// a version of Patio in the index, which takes patio-kits: its CLI keeps their names in <home>/patio-kits
function patio(version: string) {
  const top = `patio-${version}`,
    dir = join(home, 'rel', top),
    file = join(web, 'example.org', `${top}.tar.gz`);
  mkdirSync(join(dir, 'bin'), {recursive: true});
  const manifest = 'name = "patio"\nlabel = "Patio"\ndescription = "Patio, an app of the index"\nlaunch = "bin/serve"\nport = 30477\n';
  writeFileSync(join(dir, 'app.toml'), manifest);
  writeFileSync(join(dir, 'commands.toml'), 'cli = "bin/kits"\n');
  writeFileSync(
    join(dir, 'addons.toml'),
    '[[handles]]\nkind = "patio-kit"\nlabel = "Patio kits"\nscope = "user"\n' +
      'install = ["kit", "install", "{name}", "--path", "{dir}"]\nremove = ["kit", "uninstall", "{name}"]\nlist = ["kit", "list", "--json"]\n',
  );
  writeFileSync(join(dir, 'bin/serve'), '#!/bin/sh\nexec python3 -m http.server "$3" --bind 127.0.0.1 --directory "$1"\n');
  writeFileSync(
    join(dir, 'bin/kits'),
    `#!/bin/sh\nhave='${join(home, 'patio-kits')}'; touch "$have"\ncase "$2" in\n` +
      'install) echo "$3" >> "$have" ;;\n' +
      'uninstall) grep -vx "$3" "$have" > "$have.new"; mv "$have.new" "$have" ;;\n' +
      'list) printf \'[\'; sep=; while read -r k; do printf \'%s{"name":"%s"}\' "$sep" "$k"; sep=,; done < "$have"; printf \']\' ;;\n' +
      'esac\n',
  );
  for (const f of ['bin/serve', 'bin/kits']) chmodSync(join(dir, f), 0o755);
  mkdirSync(join(web, 'example.org'), {recursive: true});
  execFileSync('tar', ['czf', file, '-C', join(home, 'rel'), top]);
  const sha = createHash('sha256').update(readFileSync(file)).digest('hex');
  mkdirSync(join(lab, 'packages/patio', version), {recursive: true});
  writeFileSync(
    join(lab, 'packages/patio', `${version}.toml`),
    `paperboat-package = 1\n[package]\nname = "patio"\nversion = "${version}"\nlabel = "Patio"\n` +
      'description = "The Patio app"\nlicense = "MIT"\nrepo = "https://example.org/patio"\n' +
      `[[addon]]\nkind = "app"\nname = "patio"\nsource = { url = "https://example.org/${top}.tar.gz", sha256 = "${sha}" }\n`,
  );
  writeFileSync(join(lab, 'packages/patio', version, 'app.toml'), manifest);
}

// a version of the package `pond` in the index, a kit for Patio; `host`: the versions of Patio it works with
function pond(version: string, host: string) {
  const top = `pond-${version}`,
    dir = join(home, 'rel', top),
    file = join(web, 'example.org', `${top}.tar.gz`);
  mkdirSync(dir, {recursive: true});
  writeFileSync(join(dir, 'kit.toml'), 'name = "lily"\n');
  execFileSync('tar', ['czf', file, '-C', join(home, 'rel'), top]);
  const sha = createHash('sha256').update(readFileSync(file)).digest('hex');
  mkdirSync(join(lab, 'packages/pond'), {recursive: true});
  writeFileSync(
    join(lab, 'packages/pond', `${version}.toml`),
    `paperboat-package = 1\n[package]\nname = "pond"\nversion = "${version}"\ndescription = "A lily pond for Patio"\n` +
      'license = "MIT"\nrepo = "https://example.org/pond"\n' +
      `[[addon]]\nkind = "patio-kit"\nname = "lily"\n${host && `host = "${host}"\n`}` +
      `source = { url = "https://example.org/${top}.tar.gz", sha256 = "${sha}" }\n`,
  );
}

const kits = () => readFileSync(join(home, 'patio-kits'), 'utf8');

test.beforeAll(async () => {
  mkdirSync(data, {recursive: true});
  writeFileSync(join(data, 'apps.toml'), '');
  mkdirSync(join(lab, 'packages'), {recursive: true});
  writeFileSync(join(lab, 'index.toml'), 'paperboat-index = 1\nname = "lab"\ndescription = "The tests\' index"\n');
  patio('0.1.0');
  cli('index', 'add', 'lab', lab);
  cli('app', 'install', 'patio');
  // your own package: one part works with Patio before 0.2.0 only
  mkdirSync(join(garden, 'kit'), {recursive: true});
  writeFileSync(join(garden, 'kit/kit.toml'), 'name = "kit"\n');
  const part = (name: string, more = '') => `[[addon]]\nkind = "patio-kit"\nname = "${name}"\n${more}source = { path = "kit" }\n`;
  writeFileSync(
    join(garden, 'paperboat-package.toml'),
    'paperboat-package = 1\n[package]\nname = "garden"\nversion = "1.0.0"\n' + part('path', 'host = "<0.2.0"\n') + part('fence'),
  );
  cli('package', 'install', '--from', garden);
  patio('0.2.0'); // published since
  pond('1.0.0', '');
  pond('2.0.0', '>=0.2.0');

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

test('Update asks first and names what would wait; Cancel changes nothing', async () => {
  const card = page.locator('.acard.app-patio');
  await card.getByRole('button', {name: 'Update', exact: true}).click();
  const asked = page.getByRole('dialog', {name: 'Update Patio?'});
  await expect(asked).toContainText(
    "Part of garden doesn't work with Patio 0.2.0 yet: patio-kit path. It is switched off until garden has a version that fits. Everything else stays.",
  );
  await shot('asked');
  await asked.getByRole('button', {name: /^Cancel/}).click();
  await expect(asked).toHaveCount(0);
  await expect(card.getByRole('button', {name: 'Update', exact: true})).toBeVisible();
  expect(kits()).toBe('path\nfence\n');
});

test('a package page says what its newer version needs, with the key that updates the app', async () => {
  await page.getByRole('button', {name: 'Packages', exact: true}).click();
  await page.getByRole('tab', {name: /^Available/}).click();
  await page.getByRole('option', {name: /^pond/}).click();
  const detail = page.getByRole('region', {name: 'pond'});
  await expect(detail).toContainText('pond 2.0.0 needs Patio 0.2.0: paperboat app update patio gets it');
  await expect(detail).toContainText('1.0.0');
  await shot('needs');
  await detail.getByRole('button', {name: 'Update Patio'}).click();
  const asked = page.getByRole('dialog', {name: 'Update Patio?'});
  await expect(asked).toContainText("Part of garden doesn't work with Patio 0.2.0 yet");
  await asked.getByRole('button', {name: /^Cancel/}).click();
  await page.getByRole('button', {name: 'Apps', exact: true}).click();
});

test('Update goes on, and the package stays with that part waiting', async () => {
  const card = page.locator('.acard.app-patio');
  await card.getByRole('button', {name: 'Update', exact: true}).click();
  await page.getByRole('dialog', {name: 'Update Patio?'}).getByRole('button', {name: 'Update', exact: true}).click();
  await expect(card.getByRole('button', {name: 'Update', exact: true})).toHaveCount(0, {timeout: 60_000});
  await expect(card).toContainText('0.2.0');
  await expect.poll(kits, {timeout: 60_000}).toBe('fence\n');
  const garden = (JSON.parse(cli('package', 'list', '--json')) as {name: string; pending: number}[]).find(p => p.name === 'garden');
  expect(garden?.pending).toBe(1);
  expect((JSON.parse(cli('package', 'doctor', '--json')) as {problems: unknown[]}).problems).toEqual([]);
  // with Patio updated, pond's newest is the one listed, and nothing more is said
  await page.getByRole('button', {name: 'Packages', exact: true}).click();
  await page.getByRole('tab', {name: /^Available/}).click();
  await page.getByRole('option', {name: /^pond/}).click();
  const detail = page.getByRole('region', {name: 'pond'});
  await expect(detail).toContainText('2.0.0');
  await expect(detail).not.toContainText('needs Patio');
  await expect(detail.getByRole('button', {name: 'Update Patio'})).toHaveCount(0);
});
