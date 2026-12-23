// The Launcher: the toolkits are listed (on Packages, Available, from paperboatlab's index since paperboat 0.3.0's P6,
// paperboat#305; on the Toolkits page before), and Check for updates shows its toast; Update to <version> runs the installer
// (a stand-in for pkexec: setup.ts) on the release's packages.
import {existsSync, readFileSync} from 'node:fs';
import {join} from 'node:path';
import {expect, home, root, shot, test} from './lib.ts';

test('Packages: Available lists the toolkits', async ({launcher}, info) => {
  const page = home(launcher);
  await page.setViewportSize({width: 1280, height: 800});
  const nav = page.getByRole('navigation', {name: 'Launcher pages'});
  const packages = nav.getByRole('button', {name: 'Packages'});
  await expect(packages.or(nav.getByRole('button', {name: 'Toolkits'}))).toBeVisible();
  const now = await packages.isVisible(); // paperboat 0.3.0 on; else the release before: the newest a pull request's run installs, until 0.3.1
  const list = now ? page.getByRole('region', {name: 'Packages'}).first() : page.getByRole('region', {name: 'Toolkits'});
  if (now) {
    await packages.click();
    await page.getByRole('tab', {name: /Available/}).click();
    await expect(list.locator('.pp-row').first()).toBeVisible({timeout: 60_000}); // the index is cloned on first use
  } else {
    await nav.getByRole('button', {name: 'Toolkits'}).click();
    await expect(list).toBeVisible();
  }
  for (const t of ['control', 'optimization', 'opencv']) await expect(list.getByText(t, {exact: false}).first()).toBeVisible();
  await shot(page, info);
});

test('Check for updates: the toast says what is out, and Update to it runs the installer', async ({launcher}, info) => {
  const page = home(launcher);
  await page.setViewportSize({width: 1280, height: 800});
  await page.keyboard.press('Alt+1'); // Apps: its top bar checks for updates
  // paperboat 0.13.0 on, the version part of the channel and version button; else the release before: the newest a pull
  // request's run installs, until 0.13.0
  await page.locator('header.bar :is(.launcher-check, .launcher-update)').click();
  const toast = page.locator('.toast').last();
  await expect(toast).toContainText('Paperboat 99.0.0 is out');
  await shot(page, info, 'check');
  // Update to <version> (paperboat#568), Update now before
  await toast.getByRole('button', {name: /^Update (to 99\.0\.0|now)$/}).click();
  await expect(toast).toContainText('Paperboat 99.0.0 is installed', {timeout: 60_000});
  const log = join(root, 'installer.log');
  const ran = existsSync(log) ? readFileSync(log, 'utf8') : '';
  expect(ran, 'the installer was not run').toMatch(/install -y .*paperboat-cli-99\.0\.0/);
  // since paperboat#140 root installs its own checked copies (`dnf install -y …`, setup.ts), never the user's cache
  if (/^dnf install -y /m.test(ran)) expect(ran, "dnf got the cache's files, not root's copies").not.toContain(join(root, 'home/cache'));
  await shot(page, info);
});
