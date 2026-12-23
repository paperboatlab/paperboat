// `paperboat launcher --page <page> [--runtime <name>]` (an app's Manage runtimes…, pb#69): a first start lands
// on that page and runtime; a second start hands its page to the running Launcher, which goes there. And
// `paperboat example open` from a terminal: the example in a window of the running Launcher, never the browser.

import {_electron as electron, expect, test, type ElectronApplication, type Page} from '@playwright/test';
import {execFileSync, spawn} from 'node:child_process';
import {chmodSync, existsSync, mkdirSync, readFileSync, writeFileSync} from 'node:fs';
import {createRequire} from 'node:module';
import {join} from 'node:path';
import {createConnection} from 'node:net';
import {closeLauncher, tempHome, removeHome} from './home.ts';

const here = new URL('.', import.meta.url).pathname;
const bin = process.env.PAPERBOAT_BIN || join(here, '../../../build/paperboat');
const home = tempHome('pb-goto-');
const env = {
  ...process.env,
  PAPERBOAT_BIN: join(home, 'paperboat'), // the CLI, its `runtime list`s written down
  PAPERBOAT_HOME: home,
  PAPERBOAT_RUNTIME_DIR: join(home, 'run'),
  PAPERBOAT_BACKENDS: 'native',
};
const args = (...more: string[]) => [join(here, '..'), ...(process.env.CI ? ['--no-sandbox', '--disable-gpu'] : []), ...more];
test.describe.configure({mode: 'serial'});
let app: ElectronApplication;
let page: Page;

// a second start, as `paperboat launcher` runs it: it hands its command line over and quits
const again = (...more: string[]) =>
  new Promise<number | null>(done =>
    spawn(createRequire(import.meta.url)('electron') as string, args(...more), {env, stdio: 'ignore'}).on('exit', done),
  );
// the rail's item: the bar has a Runtimes key of the same name
const on = (label: string) =>
  expect(page.getByRole('navigation', {name: 'Launcher pages'}).getByRole('button', {name: label, exact: true})).toHaveAttribute(
    'aria-current',
    'page',
  );

const listed = () => (existsSync(join(home, 'listed')) ? readFileSync(join(home, 'listed'), 'utf8').split('\n').length - 1 : 0);

test.beforeAll(async () => {
  writeFileSync(
    join(home, 'paperboat'),
    `#!/bin/sh\ncase " $* " in *" runtime list "*) echo x >> '${join(home, 'listed')}';; esac\nexec '${bin}' "$@"\n`,
  );
  chmodSync(join(home, 'paperboat'), 0o755);
  app = await electron.launch({args: args('--page', 'runtimes', '--runtime', 'omc'), env});
  page = await app.firstWindow();
});

test.afterAll(async () => {
  // the Launcher first: until it is gone it can start paperboatd again (its pages ask), then what it started
  await closeLauncher(app);
  for (const argv of [
    ['session', 'stop', '--all'],
    ['daemon', 'stop'],
  ])
    try {
      execFileSync(bin, argv, {env, timeout: 15_000});
    } catch {}
  removeHome(home);
});

test('a first start with --page runtimes --runtime omc lands there', async () => {
  await on('Runtimes');
  await expect(page.locator('.detail-name')).toContainText('omc');
});

test('a second start takes the running Launcher to its page and runtime', async () => {
  expect(await again('--page', 'console')).toBe(0);
  await on('Console');
  expect(await again('--page', 'runtimes', '--runtime', 'julia')).toBe(0);
  await on('Runtimes');
  await expect(page.locator('.detail-name')).toContainText('julia');
  expect(app.windows()).toHaveLength(1); // the same window, focused
});

test('Runtimes reads its list again back from another window, and opened again: an engine started meanwhile shows (#687)', async () => {
  for (const back of [
    () => page.evaluate(() => void dispatchEvent(new Event('focus'))),
    async () => {
      await page.getByRole('button', {name: 'Apps', exact: true}).click();
      await page.getByRole('navigation', {name: 'Launcher pages'}).getByRole('button', {name: 'Runtimes', exact: true}).click();
    },
  ]) {
    const before = listed();
    await back();
    await expect.poll(listed).toBeGreaterThan(before);
  }
});

test('paperboat example open from a terminal: a window of the running Launcher, through its socket at its known path', async () => {
  // an app of the test's own (its server serves the folder), an example of it; a terminal's CLI has no
  // PAPERBOAT_LAUNCHER_SOCKET, and its Launcher can't start again (as on a runner): the socket is the only way in
  const data = join(home, 'data'),
    checkout = join(home, 'demo-src'),
    ex = join(home, 'examples/demo/tank');
  for (const d of [data, join(checkout, 'bin'), ex, join(home, 'stub')]) mkdirSync(d, {recursive: true});
  writeFileSync(join(data, 'apps.toml'), '[[apps]]\nname = "demo"\nlabel = "Demo"\nlaunch = "bin/serve"\nport = 47420\n');
  writeFileSync(join(checkout, 'bin/serve'), '#!/bin/sh\nexec python3 -m http.server "$3" --bind 127.0.0.1 --directory "$1"\n');
  writeFileSync(join(ex, 'example.toml'), 'kind = "demo"\napp = "demo"\nname = "Tank"\ndescription = "d"\n');
  writeFileSync(join(ex, 'index.html'), '<title>tank example</title>');
  // the browser, were it used: xdg-open writes down that it was, and the Launcher's own openExternal too
  writeFileSync(join(home, 'stub/xdg-open'), `#!/bin/sh\necho "$*" > '${join(home, 'browsed')}'\n`);
  for (const f of [join(checkout, 'bin/serve'), join(home, 'stub/xdg-open')]) chmodSync(f, 0o755);
  await app.evaluate(({shell}) => {
    shell.openExternal = (async (u: string) => void ((globalThis as {browsed?: string}).browsed = u)) as typeof shell.openExternal;
  });
  const cli = {
    ...env,
    PAPERBOAT_DATA_DIR: data,
    PAPERBOAT_EXAMPLES_DIR: join(home, 'examples'),
    PAPERBOAT_LAUNCHER: '/bin/false',
    PATH: `${join(home, 'stub')}:${process.env.PATH}`,
  };
  execFileSync(bin, ['app', 'install', 'demo', '--from', checkout], {env: cli});
  const opened = app.waitForEvent('window');
  execFileSync(bin, ['example', 'open', 'demo/tank'], {env: cli, timeout: 30_000});
  const w = await opened;
  await expect.poll(() => w.url()).toMatch(/^http:\/\/127\.0\.0\.1:47420\/\?example=demo\/tank&name=Tank/);
  await expect(w).toHaveTitle('tank example');
  expect(app.windows()).toHaveLength(2); // the Launcher's and the example's
  expect(await app.evaluate(() => (globalThis as {browsed?: string}).browsed)).toBeUndefined();
  expect(existsSync(join(home, 'browsed'))).toBe(false);
  await w.close();
});

test("an app's server, started by this Launcher, opens an example through its socket: no second start (journeys, beta.13)", async () => {
  // on a CI runner the Launcher's second start dies at once (no setuid sandbox helper, no user namespaces): here a
  // Launcher that can't start at all. The CLI the app's server runs has this Launcher's socket in its environment.
  const sock = await app.evaluate(() => process.env.PAPERBOAT_LAUNCHER_SOCKET);
  expect(sock).toBe(join(home, 'launcher', 'launcher.sock'));
  const cli = {
    ...env,
    PAPERBOAT_DATA_DIR: join(home, 'data'),
    PAPERBOAT_EXAMPLES_DIR: join(home, 'examples'),
    PAPERBOAT_LAUNCHER: '/bin/false',
    PAPERBOAT_LAUNCHER_SOCKET: sock!,
    PATH: `${join(home, 'stub')}:${process.env.PATH}`,
  };
  // the last window's session is stopped as it closed (detached): gone before the next opens (paperboat#99)
  await expect
    .poll(() => JSON.parse(execFileSync(bin, ['session', 'list', '--json'], {env: cli, encoding: 'utf8'})).length, {timeout: 15_000})
    .toBe(0);
  const opened = app.waitForEvent('window');
  execFileSync(bin, ['example', 'open', 'demo/tank'], {env: cli, timeout: 30_000});
  const w = await opened;
  await expect.poll(() => w.url()).toMatch(/^http:\/\/127\.0\.0\.1:47420\/\?example=demo\/tank&name=Tank/);
  await expect(w).toHaveTitle('tank example');
  expect(app.windows()).toHaveLength(2);
  expect(await app.evaluate(() => (globalThis as {browsed?: string}).browsed)).toBeUndefined();
  expect(existsSync(join(home, 'browsed'))).toBe(false);
  await w.close();
});

test('a malformed request on the socket gets an error, never a throw in the main process (its modal dialog blocks it)', async () => {
  const sock = (await app.evaluate(() => process.env.PAPERBOAT_LAUNCHER_SOCKET))!;
  const lines = [
    'null',
    '[]',
    '"open"',
    '{"op":"open","args":null}',
    '{"op":"open"}',
    '{"op":"open","args":{"url":"file:///etc/passwd"}}',
    'not json',
  ];
  const replies = await new Promise<string[]>((done, fail) => {
    let got = '';
    const c = createConnection(sock, () => c.write(lines.join('\n') + '\n'));
    c.setEncoding('utf8')
      .on('data', (d: string) => {
        got += d;
        if (got.split('\n').length > lines.length) c.end(), done(got.trim().split('\n'));
      })
      .on('error', fail);
  });
  expect(replies.map(r => JSON.parse(r).ok)).toEqual(lines.map(() => false));
  // a line that never ends: the connection is closed, past 64 KiB
  await new Promise<void>(done => {
    const c = createConnection(sock, () => c.write('x'.repeat(70_000)));
    c.on('close', () => done()).on('error', () => {});
  });
  expect(await app.evaluate(() => 1 + 1)).toBe(2); // the main process answers: no dialog holds it
  expect(app.windows()).toHaveLength(1);
});
