// An app's card on each update channel (the owner, 2026-12-13; hub note "Launcher self-update"), on Electron against
// the real CLI (build/paperboat) and GitHub's releases as a folder: the owner's example, Demo installed at release K
// (0.5.1), its newest release J (0.6.0), its newest beta K beta (0.5.1-beta.2), and main at I, last night's nightly.
// Release offers J; beta J too, the newest of beta and release (owner, 2026-12-13, after QA; K beta is older than K, and
// a nightly is never on beta); dev I, which Update installs. The channel is changed in Settings, and the card follows at
// once, with no reload. The card's key is the one Check for updates shows too (src/channel.ts).

import {_electron as electron, expect, test, type ElectronApplication, type Page} from '@playwright/test';
import {createHash} from 'node:crypto';
import {chmodSync, mkdirSync, readFileSync, rmSync, writeFileSync} from 'node:fs';
import {join} from 'node:path';
import {execFileSync} from 'node:child_process';
import {closeLauncher, tempHome, removeHome} from './home.ts';

const here = new URL('.', import.meta.url).pathname;
const bin = process.env.PAPERBOAT_BIN || join(here, '../../../build/paperboat');
const home = tempHome('pb-channel-');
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

const shot = (name: string) => page.screenshot({path: join(here, '../test-results', `channel-${name}.png`)}).catch(() => {});
const K = '0.5.1',
  J = '0.6.0',
  K_beta = '0.5.1-beta.2',
  I = '0.6.1-nightly.202612130215.g1a2b3c4';

// a GitHub release of Demo: its tarball (one top folder, an app.toml and a server) and the release's entry
function release(tag: string, version: string, prerelease: boolean) {
  const top = `demo-${version}`,
    dir = join(rel, top);
  mkdirSync(join(dir, 'bin'), {recursive: true});
  writeFileSync(
    join(dir, 'app.toml'),
    `name = "demo"\nlabel = "Demo"\ndescription = "Demo, on every channel"\nlaunch = "bin/serve"\nport = 30490\n`,
  );
  writeFileSync(join(dir, 'bin/serve'), '#!/bin/sh\nexec python3 -m http.server "$3" --bind 127.0.0.1 --directory "$1"\n');
  chmodSync(join(dir, 'bin/serve'), 0o755);
  const file = join(rel, `${top}.tar.gz`);
  execFileSync('tar', ['czf', file, '-C', rel, top]);
  const digest = `sha256:${createHash('sha256').update(readFileSync(file)).digest('hex')}`;
  return {
    tag_name: tag,
    name: version,
    prerelease,
    html_url: `https://example.org/${tag}`,
    assets: [{name: `${top}.tar.gz`, browser_download_url: `file://${file}`, digest, size: 1}],
  };
}
const releases = (list: object[]) => {
  mkdirSync(join(gh, 'repos/x/demo'), {recursive: true});
  writeFileSync(join(gh, 'repos/x/demo/releases'), JSON.stringify(list));
  rmSync(join(home, 'cache/releases'), {recursive: true, force: true});
};

test.beforeAll(async () => {
  mkdirSync(data, {recursive: true});
  writeFileSync(
    join(data, 'apps.toml'),
    '[[apps]]\nname = "demo"\nlabel = "Demo"\ndescription = "Demo, on every channel"\nrepo = "x/demo"\nlaunch = "bin/serve"\nport = 30490\n',
  );
  // Paperboat with no release: the Launcher's own check asks for it, and one not answered would hold back the other asks
  mkdirSync(join(gh, 'repos/paperboatlab/paperboat'), {recursive: true});
  writeFileSync(join(gh, 'repos/paperboatlab/paperboat/releases'), '[]');
  const k = release(`v${K}`, K, false);
  releases([k]);
  cli('app', 'install', 'demo'); // at K
  releases([release('nightly', I, true), release(`v${J}`, J, false), k, release(`v${K_beta}`, K_beta, true)]);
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
// the channel as a user changes it: Settings › Launcher › Update channel, no reload (P4 of the channels' QA)
async function on(channel: 'Release' | 'Beta' | 'Dev') {
  await page.getByRole('button', {name: 'Settings', exact: true}).click();
  const settings = page.getByRole('dialog', {name: 'Settings'});
  await settings.getByRole('button', {name: 'Launcher'}).click();
  await settings.getByRole('radiogroup', {name: 'Update channel'}).getByRole('radio', {name: channel}).click();
  await expect(page.locator('header.bar .launcher-channel')).toHaveText(channel.toLowerCase());
  await page.keyboard.press('Escape');
  await expect(settings).toHaveCount(0);
  await expect(card()).toContainText('Demo');
  expect(cli('channel', '--json')).toContain(channel.toLowerCase());
}

test('release offers J, the newest release', async () => {
  await expect(card()).toContainText('Demo');
  await expect(offered()).toHaveText(`→ ${J}`);
  await expect(card().locator('.af')).toContainText(K);
  await shot('release');
});

test('beta offers J too: the newest of beta and release (K beta is older than K)', async () => {
  await on('Beta');
  await expect(card().locator('.af')).toContainText(K);
  await expect(offered()).toHaveText(`→ ${J}`);
  await shot('beta');
});

test("dev offers I, last night's nightly of main, at once after the switch, and Update installs it", async () => {
  await on('Dev');
  await expect(offered()).toContainText('1a2b3c4');
  await shot('dev');
  await updateKey().click();
  await expect(card().locator('.af')).toContainText(I);
  await expect(updateKey()).toHaveCount(0);
  expect(JSON.parse(cli('app', 'list', '--json'))[0].installed.version).toBe(I);
  await shot('dev-updated');
});

test('back on release and beta, nothing older is offered in place of the nightly', async () => {
  await on('Release');
  await expect(card().locator('.af')).toContainText(I);
  await expect(updateKey()).toHaveCount(0);
  await on('Beta');
  await expect(updateKey()).toHaveCount(0);
  await shot('release-after-nightly');
});

test("a nightly's version stays in its card at every width, alone and beside the version it updates to (#954)", async () => {
  // what goes past the card's inner edge, or takes more than two lines
  const past = () =>
    card().evaluate(c => {
      const edge = c.getBoundingClientRect().right - parseFloat(getComputedStyle(c).paddingRight);
      return [...c.querySelectorAll('.af dd .mono')]
        .flatMap(e => {
          const text = document.createRange();
          text.selectNodeContents(e);
          const lines = new Set([...text.getClientRects()].map(r => Math.round(r.top))).size;
          return [e.getBoundingClientRect().right > edge + 0.5 && `${e.textContent}: out`, lines > 2 && `${e.textContent}: ${lines} lines`];
        })
        .filter(Boolean);
    });
  const everyWidth = async (what: string) => {
    for (let width = 960; width <= 1920; width += 60) {
      await page.setViewportSize({width, height: 700});
      await expect.poll(past, `${what} at ${width} px`).toEqual([]);
    }
    await page.setViewportSize({width: 1100, height: 700});
  };
  await expect(card().locator('.af')).toContainText(I);
  await expect(offered()).toHaveCount(0);
  await everyWidth('alone');
  await shot('nightly');
  const next = '0.16.0';
  releases([release(`v${next}`, next, false)]);
  await on('Release');
  await expect(offered()).toHaveText(`→ ${next}`);
  await expect(card().locator('.af')).toContainText(I);
  await everyWidth(`beside → ${next}`);
  await shot('nightly-newer');
});
