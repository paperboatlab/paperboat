// Paperboat updating itself from the Launcher (pb#94, pb#61, pb#63), against the real CLI (build/paperboat) and a
// release of the test's own (GitHub is a folder, the packages file:// URLs). The CLI's install command is run by a
// stand-in that records it ($PAPERBOAT_UPDATE_RUNNER): nothing asks for a password or installs anything, and the
// relaunch is recorded in the main process instead of starting a second Launcher.

import {_electron as electron, expect, test, type ElectronApplication, type Page} from '@playwright/test';
import {createHash} from 'node:crypto';
import {chmodSync, existsSync, mkdirSync, readFileSync, rmSync, writeFileSync} from 'node:fs';
import {connect, type Socket} from 'node:net';
import {join} from 'node:path';
import {execFileSync, spawn} from 'node:child_process';
import {closeLauncher, tempHome, removeHome} from './home.ts';
import {windowFits} from './windows.ts';

const here = new URL('.', import.meta.url).pathname;
const bin = process.env.PAPERBOAT_BIN || join(here, '../../../build/paperboat');
const home = tempHome('pb-update-');
const rel = join(home, 'release'),
  said = join(home, 'stub-said'),
  exitFile = join(home, 'stub-exit'),
  newer = join(home, 'newer'),
  checks = join(home, 'checks'), // a line per `update --check`
  project = join(home, 'lab');
const env = {
  ...process.env,
  PAPERBOAT_HOME: home,
  PAPERBOAT_RUNTIME_DIR: join(home, 'run'),
  PAPERBOAT_DATA_DIR: join(home, 'data'),
  XDG_DATA_HOME: join(home, 'xdg'),
};
test.describe.configure({mode: 'serial'});
let app: ElectronApplication;
let page: Page;
let holder: Socket | undefined;

const shot = (name: string) => page.screenshot({path: join(here, '../test-results', `update-${name}.png`)}).catch(() => {});
const version = execFileSync(bin, ['--version'])
  .toString()
  .trim()
  .replace(/^paperboat /, '');
const toast = () => page.locator('.toast').last();
// the top bar's version button and channel part (src/VersionButton.tsx)
const button = () => page.locator('header.bar .launcher-check');
const channelKey = () => page.locator('header.bar .launcher-channel');
const checked = () => (existsSync(checks) ? readFileSync(checks, 'utf8').trim().split('\n').length : 0);
const daemonPid = () => {
  try {
    return JSON.parse(execFileSync(bin, ['daemon', 'status', '--json'], {env}).toString()).pid as number;
  } catch {
    return 0;
  }
};

// what the toast shows stays inside the window (pb#63)
async function inWindow() {
  const box = (await toast().boundingBox())!,
    size = page.viewportSize()!;
  expect(box.x).toBeGreaterThanOrEqual(0);
  expect(box.x + box.width).toBeLessThanOrEqual(size.width);
}

test.beforeAll(async () => {
  mkdirSync(rel, {recursive: true});
  mkdirSync(project);
  // no apps: the stand-in GitHub has no releases of theirs, and the toast that says so would come in below the ones read here
  writeFileSync(join(home, 'data/apps.toml'), '');
  const files = {
    'paperboat-cli-99.0.0-1.x86_64.rpm': 'cli',
    'paperboat-devel-99.0.0-1.x86_64.rpm': 'devel',
    'paperboat-launcher-99.0.0.x86_64.rpm': 'x'.repeat(4_000_000),
  };
  const assets = Object.entries(files).map(([name, body]) => {
    writeFileSync(join(rel, name), body);
    return {
      name,
      browser_download_url: `file://${join(rel, name)}`,
      size: body.length,
      digest: `sha256:${createHash('sha256').update(body).digest('hex')}`,
    };
  });
  mkdirSync(join(home, 'github/repos/paperboatlab/paperboat'), {recursive: true});
  writeFileSync(
    join(home, 'github/repos/paperboatlab/paperboat/releases'),
    JSON.stringify([{tag_name: 'v99.0.0', html_url: 'https://example.org/v99', assets}]),
  );
  // the stand-in for pkexec: records the package manager and the packages (pkexec /bin/sh -c <script> sh dnf <file> <sha>…),
  // exits with what stub-exit says (126: the password dialog dismissed)
  writeFileSync(join(home, 'stub'), `#!/bin/sh\necho "$1 $6 $7 $9 \${11}" >> ${said}\nexit $(cat ${exitFile} 2>/dev/null || echo 0)\n`);
  chmodSync(join(home, 'stub'), 0o755);
  // the CLI, saying it is 99.0.1 once `newer` is there: an update installed from a terminal while the Launcher runs;
  // and counting the checks
  writeFileSync(
    join(home, 'paperboat'),
    `#!/bin/sh\ncase "$*" in *'update --check'*) echo check >> '${checks}';; esac\ncase " $* " in *" about "*) [ -f '${newer}' ] && { '${bin}' "$@" | sed -E 's/("paperboat": *")[^"]*/\\199.0.1/'; exit; };; esac\nexec '${bin}' "$@"\n`,
  );
  chmodSync(join(home, 'paperboat'), 0o755);
  app = await electron.launch({
    args: [join(here, '..'), ...(process.env.CI ? ['--no-sandbox', '--disable-gpu'] : [])],
    env: {
      ...env,
      PAPERBOAT_BIN: join(home, 'paperboat'),
      PAPERBOAT_BACKENDS: 'native',
      PAPERBOAT_GITHUB_API: `file://${join(home, 'github')}`,
      PAPERBOAT_UPDATE_SYSTEM: 'rpm x86_64 cli devel launcher',
      PAPERBOAT_UPDATE_RUNNER: join(home, 'stub'),
    },
  });
  page = await app.firstWindow();
  await page.setViewportSize({width: 1100, height: 700});
});

test.afterAll(async () => {
  holder?.destroy();
  // the Launcher first: it starts a new paperboatd after the restart's stop (its next ask), and could again
  app?.process().kill(); // its quit is the test's stand-in by now
  await closeLauncher(app);
  try {
    execFileSync(bin, ['daemon', 'stop'], {env, timeout: 15_000});
  } catch {}
  removeHome(home);
});

test('the quiet check: with Automatic updates off the button learns of a release shortly after the start, with no toast', async () => {
  await expect(button()).toHaveClass(/is-outdated/, {timeout: 60_000});
  await expect(button()).toHaveAttribute('aria-label', `Version ${version} is outdated, 99.0.0 is out. Check for updates`);
  // a dev build's hint names its commit too
  await expect(button()).toHaveAttribute(
    'data-tip',
    new RegExp(`^Latest on release: 99\\.0\\.0\nYou have ${version.replaceAll('.', '\\.')}(, commit [0-9a-f]{7})?$`),
  );
  await expect(page.locator('.toast')).toHaveCount(0);
  expect(checked()).toBe(1);
  expect(existsSync(said)).toBe(false);
  expect(existsSync(join(home, 'cache/updates'))).toBe(false);
  await shot('quiet');
});

test('"Check and ask": one check for the offer and the button', async () => {
  const turn = async (to: 'Off' | 'Check and ask') => {
    await page.getByRole('button', {name: 'Settings', exact: true}).click();
    const settings = page.getByRole('dialog', {name: 'Settings'});
    await settings.getByRole('button', {name: 'Launcher'}).click();
    await settings.getByRole('radiogroup', {name: 'Automatic updates'}).getByRole('radio', {name: to}).click();
    await page.keyboard.press('Escape');
    await expect(settings).toHaveCount(0);
  };
  const before = checked();
  await turn('Check and ask');
  await expect(toast()).toContainText('Paperboat 99.0.0 is out', {timeout: 60_000});
  await page.waitForTimeout(3000); // a second check beside it would have been counted by now
  expect(checked()).toBe(before + 1);
  await expect(button()).toHaveClass(/is-outdated/);
  await toast().getByRole('button', {name: 'Dismiss'}).click();
  await turn('Off');
});

test('the channel part opens Settings on the channel selector, with its focus ring', async () => {
  await expect(channelKey()).toHaveText('release');
  await channelKey().click();
  const settings = page.getByRole('dialog', {name: 'Settings'});
  const picked = settings.getByRole('radiogroup', {name: 'Update channel'}).getByRole('radio', {name: 'Release'});
  await expect(picked).toBeFocused();
  expect(await picked.evaluate(el => el.matches(':focus-visible'))).toBe(true);
  await shot('channel');
  await page.keyboard.press('Escape');
  await expect(settings).toHaveCount(0);
  await expect(channelKey()).toBeFocused();
});

test('settings: automatic updates are off until asked, and never install on their own', async () => {
  await page.getByRole('button', {name: 'Settings', exact: true}).click();
  const settings = page.getByRole('dialog', {name: 'Settings'});
  await settings.getByRole('button', {name: 'Launcher'}).click();
  // each group says what is in it: the kit's Updates, and the Launcher's own
  await expect(settings.getByRole('heading', {level: 3})).toHaveText(['Updates', 'Channel and version']);
  const auto = settings.getByRole('radiogroup', {name: 'Automatic updates'});
  await expect(auto.getByRole('radio', {name: 'Off'})).toBeChecked();
  await expect(settings).toContainText('Nothing installs on its own');
  await expect(settings).toContainText('Off: still looks for a newer version, only to show it on the version button');
  await shot('settings');
  await page.keyboard.press('Escape');
});

test('check: the newest release in words, inside the window, with one key; nothing downloads before it', async () => {
  await button().click();
  await expect(toast()).toContainText('Paperboat 99.0.0 is out');
  await expect(toast()).toContainText(`you have ${version} · release channel`);
  // one key, as an app's card has (the owner, 2026-12-13)
  await expect(toast().locator('.toast-acts .key')).toHaveCount(1);
  await expect(toast().getByRole('button', {name: 'Update to 99.0.0'})).toBeVisible();
  await inWindow();
  await shot('check');
  await toast().getByRole('button', {name: 'Dismiss'}).click();
  await expect(page.locator('.toast')).toHaveCount(0);
  expect(existsSync(said)).toBe(false);
  expect(existsSync(join(home, 'cache/updates'))).toBe(false);
});

// the selected channel's rule (src/channel.ts, the owner, 2026-12-13): beta offers the newest of beta and release, never
// the nightly; dev names main's newest commit, as Paperboat has no nightly, and its key opens it on GitHub. The channel
// is changed in Settings, and an offer on screen is checked again in place (P5 of the channels' QA)
test("channels: beta offers the newest release, no nightly; dev names main's newest commit", async () => {
  const gh = join(home, 'github/repos/paperboatlab/paperboat');
  const releases = readFileSync(join(gh, 'releases'), 'utf8');
  writeFileSync(
    join(gh, 'releases'),
    JSON.stringify([
      ...JSON.parse(releases),
      {
        tag_name: 'nightly',
        name: '99.0.1-nightly.202612130215.gabcdef0',
        prerelease: true,
        html_url: 'https://example.org/nightly',
        assets: [],
      },
    ]),
  );
  const sha = '0123456789abcdef0123456789abcdef01234567';
  mkdirSync(join(gh, 'commits'), {recursive: true});
  writeFileSync(
    join(gh, 'commits/main'),
    JSON.stringify({
      sha,
      html_url: `https://github.com/paperboatlab/paperboat/commit/${sha}`,
      commit: {committer: {date: '2026-12-13T02:15:00Z'}},
    }),
  );
  const channel = async (c: 'Release' | 'Beta' | 'Dev') => {
    await page.getByRole('button', {name: 'Settings', exact: true}).click();
    const settings = page.getByRole('dialog', {name: 'Settings'});
    await settings.getByRole('button', {name: 'Launcher'}).click();
    await settings.getByRole('radiogroup', {name: 'Update channel'}).getByRole('radio', {name: c}).click();
    await expect(channelKey()).toHaveText(c.toLowerCase());
    await page.keyboard.press('Escape');
    await expect(settings).toHaveCount(0);
  };
  try {
    await channel('Beta');
    await button().click();
    await expect(toast()).toContainText('Paperboat 99.0.0 is out');
    await expect(toast()).toContainText(`you have ${version} · beta channel`);
    await expect(toast().locator('.toast-acts .key')).toHaveCount(1);
    await expect(toast().getByRole('button', {name: 'Update to 99.0.0'})).toBeVisible();
    await shot('beta');

    // the offer still on screen, the channel changes: the same toast checks again, on dev
    await channel('Dev');
    await expect(page.locator('.toast')).toHaveCount(1);
    await expect(toast()).toContainText('main 0123456 is on GitHub');
    await expect(toast()).toContainText(`you have ${version} · dev channel`);
    await expect(toast().locator('.toast-acts .key')).toHaveCount(1);
    await expect(toast().getByRole('button', {name: 'Update to main 0123456'})).toBeVisible();
    await inWindow();
    await shot('dev');
    await toast().getByRole('button', {name: 'Dismiss'}).click();
    // not in the finally: after a failure its own click meets the dialog left open and hides what went wrong
    await channel('Release');
  } finally {
    writeFileSync(join(gh, 'releases'), releases);
  }
});

test('update now, the password refused: nothing changed, and it says so', async () => {
  writeFileSync(exitFile, '126');
  await button().click();
  await toast().getByRole('button', {name: 'Update to 99.0.0'}).click();
  await expect(toast()).toContainText('Paperboat was not updated');
  await expect(toast()).toContainText(`nothing changed: you still have ${version}`);
  await inWindow();
  await shot('cancelled');
  const cache = join(home, 'cache/updates/99.0.0');
  expect(readFileSync(said, 'utf8').trim()).toBe(
    `pkexec dnf ${['paperboat-cli-99.0.0-1.x86_64.rpm', 'paperboat-devel-99.0.0-1.x86_64.rpm', 'paperboat-launcher-99.0.0.x86_64.rpm'].map(f => join(cache, f)).join(' ')}`,
  );
  rmSync(said);
  await toast().getByRole('button', {name: 'Dismiss'}).click();
});

test('update now, installed: the restart says what it ends, then restarts paperboatd and the Launcher', async () => {
  writeFileSync(exitFile, '0');
  // a runtime at work in paperboatd (an app's kernel): restarting the old paperboatd ends it
  execFileSync(bin, ['runtime', 'list'], {env: {...env, PAPERBOAT_BACKENDS: 'native'}});
  holder = connect(join(home, 'run', 'control.sock'))
    .on('data', () => {})
    .on('error', () => {});
  holder.write(
    JSON.stringify({id: 1, op: 'acquire', args: {runtime: 'demo@1.0', mode: 'session', backend: 'native', owner: 'demo', project}}) + '\n',
  );
  await page.keyboard.press('Alt+3');
  await expect(page.getByRole('banner').getByRole('button', {name: /^Running runtimes: 1 session/})).toBeVisible();
  await page.keyboard.press('Alt+1');

  const pid = daemonPid();
  expect(pid).toBeGreaterThan(0);
  await button().click();
  await toast().getByRole('button', {name: 'Update to 99.0.0'}).click();
  await expect(toast()).toContainText('Paperboat 99.0.0 is installed');
  await expect(toast()).toContainText('restart to use it');
  await inWindow();
  await shot('installed');
  expect(existsSync(join(home, 'cache/updates/99.0.0'))).toBe(false); // the packages go once installed

  await app.evaluate(({app: a}) => {
    const g = globalThis as {relaunched?: boolean};
    a.relaunch = () => void (g.relaunched = true);
    a.quit = () => {};
  });
  await toast().getByRole('button', {name: 'Restart'}).click();
  const ask = page.getByRole('dialog', {name: 'Restart for Paperboat 99.0.0'});
  await expect(ask).toContainText('paperboatd still runs the version before');
  await expect(ask).toContainText(`demo 1.0 for demo on ${project}`);
  await expect(ask.getByRole('button', {name: 'Cancel'})).toBeFocused(); // Enter ends nothing (pb#687)
  await windowFits(app, page);
  for (const theme of ['dark', 'light']) {
    await page.evaluate(t => (document.documentElement.dataset.theme = t), theme);
    await page.waitForTimeout(600); // the theme's transition, for the picture
    await shot(`restart-${theme}`);
  }
  await ask.getByRole('button', {name: 'Cancel'}).click();
  await expect(ask).toHaveCount(0);
  expect(await app.evaluate(() => (globalThis as {relaunched?: boolean}).relaunched ?? false)).toBe(false);

  await page.getByRole('button', {name: /^Notifications/}).click();
  await page.getByRole('dialog', {name: 'Notifications'}).getByRole('button', {name: 'Restart'}).first().click();
  await ask.getByRole('button', {name: 'Restart now'}).click();
  await expect.poll(() => app.evaluate(() => (globalThis as {relaunched?: boolean}).relaunched ?? false)).toBe(true);
  // the old paperboatd stopped (the Launcher's next ask starts a new one), and with it the runtime it ran
  await expect.poll(() => daemonPid()).not.toBe(pid);
  await expect
    .poll(() => JSON.parse(execFileSync(bin, ['runtime', 'ps', '--json'], {env: {...env, PAPERBOAT_BACKENDS: 'native'}}).toString()).length)
    .toBe(0);
});

test('a check GitHub does not answer: why, said once, and a restart that waits offered beside it', async () => {
  // the restart of the test before stays (nothing relaunched), and so may a word that came up during it: all go
  await expect(async () => {
    const left = page.locator('.toast').getByRole('button', {name: 'Dismiss'});
    if (await left.count()) await left.last().click({timeout: 1000});
    await expect(page.locator('.toast')).toHaveCount(0, {timeout: 1000});
  }).toPass();
  rmSync(join(home, 'github'), {recursive: true});
  writeFileSync(newer, '');
  await button().click();
  const failed = page.locator('.toast', {hasText: 'Could not check for updates'});
  await expect(failed).toContainText('GitHub is out of reach');
  expect((await failed.innerText()).match(/could not check for updates/gi)).toHaveLength(1);
  const waits = page.locator('.toast', {hasText: 'Paperboat 99.0.1 is installed'});
  await expect(waits.getByRole('button', {name: 'Restart'})).toBeVisible();
  await expect(failed).toBeVisible();
  for (const theme of ['light', 'dark']) {
    await page.evaluate(t => (document.documentElement.dataset.theme = t), theme);
    await page.waitForTimeout(600); // the toasts' and the theme's transitions, for the picture
    await shot(`failed-${theme}`);
  }
});

test('"When none run" with a hub in use: the restart comes once the last app window has ended', async () => {
  // a session as `app open` records it, on the app's Start page (no folder): a process that runs until it is ended
  const window_ = spawn('sleep', ['300']);
  mkdirSync(join(home, 'run/sessions'), {recursive: true});
  writeFileSync(
    join(home, 'run/sessions/demo-30600.json'),
    JSON.stringify({id: 'demo-30600', app: 'demo', project: '', port: 30600, pid: window_.pid, url: 'http://127.0.0.1:30600/', started: 0}),
  );
  await app.evaluate(() => void ((globalThis as {relaunched?: boolean}).relaunched = false));
  type Api = {paperboat: {hubStateSetActive: (scope: unknown) => Promise<unknown>}};
  await page.evaluate(
    path => (window as unknown as Api).paperboat.hubStateSetActive({kind: 'local', hub: {id: 'lab', name: 'lab', path}}),
    project,
  );
  const before = checked();
  await page.reload();
  // the quiet check 10 s after the start reads the lists again: it has to be over before the window ends
  await expect.poll(checked).toBeGreaterThan(before);

  await button().click(); // GitHub still doesn't answer: the restart that waits is offered
  await page.locator('.toast', {hasText: 'Paperboat 99.0.1 is installed'}).getByRole('button', {name: 'Restart'}).click();
  const ask = page.getByRole('dialog', {name: 'Restart for Paperboat 99.0.1'});
  await expect(ask.locator('li')).toHaveText(['the demo window']); // no folder, none named
  await ask.getByRole('button', {name: 'When none run'}).click();
  await page.waitForTimeout(3000); // the checks' own reads of the lists are over
  window_.kill();
  await expect.poll(() => app.evaluate(() => (globalThis as {relaunched?: boolean}).relaunched ?? false), {timeout: 45_000}).toBe(true);
});
