// A test's Launcher ends with what it started: a program that kept its stdout and stderr (xdg-open's browser) held
// Playwright's close, and the worker's teardown, five minutes after the last test (closeLauncher in home.ts).

import {_electron as electron, expect, test, type ElectronApplication} from '@playwright/test';
import {execFileSync} from 'node:child_process';
import {chmodSync, existsSync, mkdirSync, readFileSync, writeFileSync} from 'node:fs';
import {join} from 'node:path';
import {closeLauncher, tempHome, removeHome} from './home.ts';

const here = new URL('.', import.meta.url).pathname;
const bin = process.env.PAPERBOAT_BIN || join(here, '../../../build/paperboat');
const home = tempHome('pb-close-');
const browser = join(home, 'browser.pid');
const alive = (pid: number) => {
  try {
    return process.kill(pid, 0);
  } catch {
    return false;
  }
};
let app: ElectronApplication;

test.beforeAll(async () => {
  // the browser xdg-open starts: it stays, with the Launcher's stdout and stderr
  mkdirSync(join(home, 'bin'));
  writeFileSync(join(home, 'bin/xdg-open'), `#!/bin/sh\necho $$ > ${browser}\nexec sleep 600\n`);
  chmodSync(join(home, 'bin/xdg-open'), 0o755);
  app = await electron.launch({
    args: [join(here, '..'), ...(process.env.CI ? ['--no-sandbox', '--disable-gpu'] : [])],
    env: {
      ...process.env,
      PAPERBOAT_BIN: bin,
      PAPERBOAT_HOME: home,
      PAPERBOAT_RUNTIME_DIR: join(home, 'run'),
      PATH: `${join(home, 'bin')}:${process.env.PATH}`,
    },
  });
  await app.firstWindow();
});

test.afterAll(async () => {
  await closeLauncher(app); // again if the test didn't get there: closing twice is a no-op
  try {
    execFileSync(bin, ['daemon', 'stop'], {
      env: {...process.env, PAPERBOAT_HOME: home, PAPERBOAT_RUNTIME_DIR: join(home, 'run')},
      timeout: 15_000,
    });
  } catch {}
  removeHome(home);
});

test('a program the Launcher started that kept its output is stopped with it, so the worker can end', async () => {
  test.skip(process.platform !== 'linux', 'xdg-open: Linux');
  test.setTimeout(90_000);
  await app.evaluate(({shell}) => void shell.openExternal('https://example.org/'));
  await expect.poll(() => existsSync(browser) && readFileSync(browser, 'utf8').trim() !== '').toBe(true);
  const pid = Number(readFileSync(browser, 'utf8'));
  expect(alive(pid)).toBe(true);
  await closeLauncher(app);
  await expect.poll(() => alive(pid)).toBe(false);
});
