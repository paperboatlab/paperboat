// The Apps page over apps as packages (P9, pb#261; mockup M1) on Electron against the real CLI (build/paperboat): an
// index of its own with two apps' packages, one installed from it (its archive from a folder standing in for https),
// one not, an app linked from a checkout, and apps of the built-in list: Paperboat's four, with the repositories
// apps.toml names, one installed from its release and one whose repository's name is longer than a card's line.
// Each card says where its app came from, for those of the list their repository's address, a link to the browser;
// an app the kit has no mark for shows its own icon, or the generic Apps icon; a card's package opens on the Packages
// page, where the app packages are first (Your apps) and one opens on the Apps page again.

import {_electron as electron, expect, test, type ElectronApplication, type Page} from '@playwright/test';
import {chmodSync, mkdirSync, readFileSync, writeFileSync} from 'node:fs';
import {createHash} from 'node:crypto';
import {join} from 'node:path';
import {execFileSync} from 'node:child_process';
import {parse} from 'smol-toml';
import {closeLauncher, tempHome, removeHome} from './home.ts';

const here = new URL('.', import.meta.url).pathname;
const bin = process.env.PAPERBOAT_BIN || join(here, '../../../build/paperboat');
const home = tempHome('pb-apps-');
const data = join(home, 'data'),
  lab = join(home, 'lab'),
  web = join(home, 'web'),
  gh = join(home, 'github');
// the built-in list here: the shipped apps.toml's apps (name, label and repository), one installed from its release
// (`owner/name` is GitHub's), and one whose repository's name is longer than a line
const ours = (parse(readFileSync(join(here, '../../../apps.toml'), 'utf8')) as {apps: {name: string; label: string; repo: string}[]}).apps;
const long = 'quay-a-workbench-with-a-long-repository-name';
const listed = [
  ...ours,
  {name: 'harbor', label: 'Harbor', repo: 'x/harbor'},
  {name: 'quay', label: 'Quay', repo: `https://github.com/paperboatlab/${long}`},
];
const address = (repo: string) => (repo.includes('://') ? repo.replace('https://', '') : `github.com/${repo}`);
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

const shot = (name: string) => page.screenshot({path: join(here, '../test-results', `apps-${name}.png`)}).catch(() => {});

// an app's release folder: its app.toml (its icon too, when it has one) and a server that answers on its port
function release(dir: string, name: string, label: string, port: number, icon: boolean) {
  mkdirSync(join(dir, 'bin'), {recursive: true});
  writeFileSync(
    join(dir, 'app.toml'),
    `name = "${name}"\nlabel = "${label}"\ndescription = "${label}, an app of the index"\nlaunch = "bin/serve"\nport = ${port}\n` +
      (icon ? 'icon = "icon.png"\n' : ''),
  );
  writeFileSync(join(dir, 'bin/serve'), '#!/bin/sh\nexec python3 -m http.server "$3" --bind 127.0.0.1 --directory "$1"\n');
  chmodSync(join(dir, 'bin/serve'), 0o755);
  // a 1×1 PNG: the card shows it as the app's mark
  // an example of its own, in the same archive
  mkdirSync(join(dir, 'examples/hello'), {recursive: true});
  writeFileSync(join(dir, 'examples/hello/example.toml'), `kind = "flow"\napp = "${name}"\nname = "Hello"\n`);
  if (icon)
    writeFileSync(
      join(dir, 'icon.png'),
      Buffer.from('iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8z8BQDwAEhQGAhKmMIQAAAABJRU5ErkJggg==', 'base64'),
    );
}

// an app's package in the index: the app from its archive at https://example.org/, its app.toml beside the entry
function appPackage(name: string, label: string, version: string, port: number, icon: boolean) {
  const rel = join(home, 'rel'),
    top = `${name}-${version}`;
  release(join(rel, top), name, label, port, icon);
  mkdirSync(web, {recursive: true});
  const file = join(web, 'example.org', `${top}.tar.gz`);
  mkdirSync(join(web, 'example.org'), {recursive: true});
  execFileSync('tar', ['czf', file, '-C', rel, top]);
  const sha = createHash('sha256').update(readFileSync(file)).digest('hex');
  mkdirSync(join(lab, 'packages', name), {recursive: true});
  writeFileSync(
    join(lab, 'packages', name, `${version}.toml`),
    `paperboat-package = 1\n[package]\nname = "${name}"\nversion = "${version}"\n` +
      `description = "The ${label} app"\nlicense = "MIT"\nrepo = "https://example.org/${name}"\n[[addon]]\nkind = "app"\nname = "${name}"\n` +
      `source = { url = "https://example.org/${top}.tar.gz", sha256 = "${sha}" }\n` +
      `[[addon]]\nkind = "example"\nname = "hello"\ndescription = "Hello"\napp = "${name}"\n` +
      `source = { url = "https://example.org/${top}.tar.gz", sha256 = "${sha}", subdir = "examples/hello" }\n`,
  );
  mkdirSync(join(lab, 'packages', name, version), {recursive: true});
  writeFileSync(join(lab, 'packages', name, version, 'app.toml'), readFileSync(join(rel, top, 'app.toml')));
}

test.beforeAll(async () => {
  mkdirSync(data, {recursive: true});
  writeFileSync(
    join(data, 'apps.toml'),
    listed.map(a => `[[apps]]\nname = "${a.name}"\nlabel = "${a.label}"\ndescription = "${a.label}"\nrepo = "${a.repo}"\n`).join(''),
  );
  for (const repo of [...listed.map(a => address(a.repo).replace('github.com/', '')), 'paperboatlab/paperboat']) {
    mkdirSync(join(gh, 'repos', repo), {recursive: true});
    writeFileSync(join(gh, 'repos', repo, 'releases'), '[]');
  }
  // harbor as installed from its release: its folder, and its marker with the version and no record
  release(join(home, 'apps/harbor'), 'harbor', 'Harbor', 30481, false);
  writeFileSync(join(home, 'apps/harbor.toml'), 'version = "0.3.0"\n');
  writeFileSync(join(data, 'indexes.toml'), '');
  mkdirSync(join(lab, 'packages'), {recursive: true});
  writeFileSync(join(lab, 'index.toml'), 'paperboat-index = 1\nname = "lab"\ndescription = "The tests\' index"\n');
  appPackage('patio', 'Patio', '0.1.0', 30475, true);
  appPackage('tidal', 'Tidal', '0.2.0', 30476, false);
  cli('index', 'add', 'lab', lab);
  cli('app', 'install', 'patio');
  const checkout = join(home, 'src/mine');
  release(checkout, 'mine', 'Mine', 30480, false);
  cli('app', 'install', 'mine', '--from', checkout);

  app = await electron.launch({
    args: [join(here, '..'), ...(process.env.CI ? ['--no-sandbox', '--disable-gpu'] : [])],
    env: {...env, PAPERBOAT_BIN: bin, XDG_DATA_HOME: join(home, 'xdg')},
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
  execFileSync('chmod', ['-R', 'u+w', home]); // a package's examples are installed read-only
  removeHome(home);
});

test('cards name their source and show their own or a generic app icon', async () => {
  const patio = page.locator('.acard.app-patio'),
    tidal = page.locator('.acard.app-tidal'),
    mine = page.locator('.acard.app-mine');
  await expect(patio).toContainText('Patio');
  // installed from the index: its index, unsigned (the tests' index has no key), and its package
  await expect(patio.locator('.af')).toContainText('lab · unsigned');
  await expect(patio.locator('.af')).toContainText('patio 0.1.0');
  await expect(patio.locator('.af .more')).toHaveText('· 1 example'); // its package's second part (M1)
  await expect(patio.locator('img.app-mark')).toHaveAttribute('src', /\/apps\/patio\/icon\.png\?v=0\.1\.0$/);
  await expect(patio.locator('img.app-mark')).toHaveClass(/\bown\b/);
  await expect(patio.getByRole('button', {name: /^Update/})).toHaveCount(0); // 0.1.0 is the index's newest (QA of 0.6.0, N6)
  // in the index, not installed: Install, the index's version, and the generic app icon
  await expect(tidal).toContainText('in the index');
  await expect(tidal.locator('.af')).toContainText('lab · unsigned');
  await expect(tidal.locator('.af')).toContainText('tidal 0.2.0');
  await expect(tidal.locator('.af .more')).toHaveText('· 1 example'); // from the index, before install
  await expect(tidal.getByRole('button', {name: 'Install'})).toBeVisible();
  await expect(tidal.locator('.app-mark.still').getByRole('img', {name: 'Tidal'})).toBeVisible();
  // a checkout: yours, no package, no Update; it changes with your git
  await expect(mine.locator('.af')).toContainText('your checkout');
  await expect(mine.locator('.af')).toContainText('~/src/mine'.replace('~', home.replace(/^\/(home|Users)\/[^/]+/, '~')));
  await expect(mine).toContainText('updates with git, not the index');
  await expect(mine.locator('.af')).toContainText('Version'); // its Version row stays: your checkout
  await expect(mine.locator('.af')).toContainText('your checkout');
  // an app with no release yet says it once, in its tag: no Version row says it again
  const julix = page.locator('.acard.app-julix');
  await expect(julix.getByText('no release yet')).toHaveCount(1);
  await expect(julix.locator('.af')).not.toContainText('Version');
  // the cards are the whole page: no strip of counts over them
  await expect(page.locator('.acard')).toHaveCount(9);
  await expect(page.locator('.phead')).toHaveCount(0);
  await expect(mine.getByRole('button', {name: /^Update/})).toHaveCount(0);
  await shot('cards');
});

test("an app of the built-in list says its repository's address, whole in the card, a link to the browser", async () => {
  const link = (name: string) => page.locator(`.acard.app-${name} .af`).getByRole('link');
  // the browser, stood in for: what the Launcher hands it
  await app.evaluate(({shell}) => {
    const g = globalThis as {opened?: string[]};
    g.opened = [];
    shell.openExternal = async url => void g.opened!.push(url);
  });
  for (const a of listed) {
    await expect(link(a.name)).toHaveText(address(a.repo));
    await expect(link(a.name)).toHaveAttribute('title', address(a.repo));
  }
  await link('harbor').click();
  await link('julix').click();
  await expect
    .poll(() => app.evaluate(() => (globalThis as {opened?: string[]}).opened))
    .toEqual(['https://github.com/x/harbor', 'https://github.com/paperboatlab/julix']);
  expect(app.windows()).toHaveLength(1); // no window of its own
  // each part of an address (to its slash): on one line, cut or not, and inside its card
  const parts = (name: string) =>
    link(name)
      .locator('span')
      .evaluateAll(spans =>
        spans.map(e => {
          const card = e.closest('.acard')!.getBoundingClientRect(),
            box = e.getBoundingClientRect();
          return {
            text: e.textContent,
            top: Math.round(box.top),
            oneLine: box.height < 2 * parseFloat(getComputedStyle(e).fontSize),
            inside: box.left >= card.left && box.right <= card.right,
            cut: e.scrollWidth > e.clientWidth && getComputedStyle(e).textOverflow === 'ellipsis',
          };
        }),
      );
  // at the window's smallest, at the tests' middle width and at a wide one
  for (const width of [960, 1100, 1440]) {
    await page.setViewportSize({width, height: 900});
    for (const a of ours) {
      const got = await parts(a.name);
      expect(got.at(-1)?.text, `${width} px`).toBe(a.name);
      expect(
        got.map(p => [p.text, p.oneLine, p.inside, p.cut]),
        `${width} px`,
      ).toEqual(got.map(p => [p.text, true, true, false])); // all of it, no part broken
      // two lines at most where a line holds "github.com/paperboatlab/"; the narrowest cards take three
      if (width > 960) expect(new Set(got.map(p => p.top)).size, `${a.name} at ${width} px: its lines`).toBeLessThanOrEqual(2);
    }
    // a part longer than the line is the one that is cut
    expect(
      (await parts('quay')).map(p => [p.text, p.inside, p.cut]),
      `${width} px`,
    ).toEqual([
      ['github.com/', true, false],
      ['paperboatlab/', true, false],
      [long, true, true],
    ]);
    expect(await page.locator('.bay .scroll').evaluate(e => e.scrollWidth - e.clientWidth), `${width} px`).toBe(0);
    await shot(`from-${width}`);
  }
});

test("a card's package opens on the Packages page, the packages with an app first (Your apps); Open on the Apps page comes back", async () => {
  await page.locator('.acard.app-patio .af').getByRole('button', {name: 'patio 0.1.0'}).click();
  const row = page.locator('.pp-row[data-package="patio"]');
  await expect(row).toHaveAttribute('aria-selected', 'true');
  await expect(row).toContainText('0.1.0 · the app');
  await expect(row.locator('img.app-mark')).toHaveAttribute('src', /\/apps\/patio\/icon\.png\?v=0\.1\.0$/);
  await expect(page.locator('.pp-group').first()).toHaveText('Your apps');
  // M1's tags: its app, its license, where it came from (QA of 0.6.0, N9)
  const head = page.locator('section.panel[aria-label="patio"] .tag');
  await expect(head.filter({hasText: 'App · Patio'})).toHaveCount(1);
  await expect(head.filter({hasText: 'Free · MIT'})).toHaveCount(1);
  // its index on the name; that it is unsigned stays in view
  await expect(head.filter({hasText: /^lab$/})).toHaveCount(1);
  await expect(page.locator('section.panel[aria-label="patio"] .pb-name-tags > .tag')).toHaveText('unsigned');
  await shot('packages');
  await page.getByRole('button', {name: 'Open on the Apps page'}).click();
  await expect(page.locator('.acard.app-patio')).toBeVisible();
  await expect(page.locator('.acard.app-patio')).toHaveClass(/\bpicked\b/);
});
