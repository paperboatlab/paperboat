// Morph mode (paperboat-ui#116): an app's window that goes to another app's local page stays one window and
// follows it (its title, its origin); the app it left keeps running for the settings' keepMinutes, then stops as
// on close, unless the window came back. A named window.open (New window) still opens a second window. Two stand-in
// apps (python's http.server) and a stand-in CLI that writes down its `session stop`s.

import {_electron as electron, expect, test, type ElectronApplication} from '@playwright/test';
import {spawn, type ChildProcess} from 'node:child_process';
import {chmodSync, existsSync, mkdirSync, readFileSync, writeFileSync} from 'node:fs';
import {createServer} from 'node:net';
import {join} from 'node:path';
import {closeLauncher, tempHome, removeHome} from './home.ts';

const here = new URL('.', import.meta.url).pathname;
const home = tempHome('pb-morph-');
const stops = join(home, 'stops'),
  cli = join(home, 'paperboat');
const env = {...process.env, PAPERBOAT_BIN: cli, PAPERBOAT_HOME: home, PAPERBOAT_RUNTIME_DIR: join(home, 'run')};
const args = (...more: string[]) => [join(here, '..'), ...(process.env.CI ? ['--no-sandbox', '--disable-gpu'] : []), ...more];
test.describe.configure({mode: 'serial'});

const freePort = () =>
  new Promise<number>(done => {
    const s = createServer().listen(0, '127.0.0.1', () => {
      const {port} = s.address() as {port: number};
      s.close(() => done(port));
    });
  });
const servers: ChildProcess[] = [];
const ports: Record<string, number> = {};
const url = (app: string) => `http://127.0.0.1:${ports[app]}/`;
const stopped = () => (existsSync(stops) ? readFileSync(stops, 'utf8') : '');
const settings = (s: object) => writeFileSync(join(home, 'settings.json'), JSON.stringify({version: 1, ...s}));
let app: ElectronApplication;

test.beforeAll(async () => {
  for (const name of ['alpha', 'beta', 'dev', 'gamma']) ports[name] = await freePort();
  // the sessions on alpha's and beta's ports, as paperboat session list has them (dev is a server that is none); every
  // other call written down
  const list = JSON.stringify(['alpha', 'beta'].map(a => ({id: `${a}-${ports[a]}`, app: a, port: ports[a]})));
  writeFileSync(cli, `#!/bin/sh\ncase "$1 $2" in\n  "session list") echo '${list}' ;;\n  *) echo "$*" >> '${stops}'; echo '{}' ;;\nesac\n`);
  chmodSync(cli, 0o755);
  for (const name of ['alpha', 'beta', 'dev', 'gamma']) {
    const dir = join(home, name);
    mkdirSync(dir);
    // titled as the apps title themselves, the workspace first: the window's app is never read from it
    writeFileSync(
      join(dir, 'index.html'),
      `<!doctype html><meta charset="utf-8"><title>lab · ${name[0].toUpperCase() + name.slice(1)}</title><p>${name}</p>`,
    );
    servers.push(
      spawn('python3', ['-m', 'http.server', String(ports[name]), '--bind', '127.0.0.1', '--directory', dir], {stdio: 'ignore'}),
    );
  }
  for (const name of Object.keys(ports))
    await expect
      .poll(
        () =>
          fetch(url(name)).then(
            r => r.ok,
            () => false,
          ),
        {timeout: 15_000},
      )
      .toBe(true);
  settings({keepMinutes: 0.05}); // 3 s
  app = await electron.launch({args: args('--open', url('alpha'), '--title', 'Alpha'), env});
});

test.afterAll(async () => {
  await closeLauncher(app);
  for (const s of servers) s.kill();
  removeHome(home);
});

test('a morph: the window goes to the other app and follows it; the one it left stops after keepMinutes', async () => {
  const w = await app.firstWindow();
  await expect(w).toHaveTitle('lab · Alpha');
  await w.evaluate(to => location.assign(`${to}?open=a.md&morph=beta`), url('beta'));
  await expect.poll(() => w.url()).toBe(`${url('beta')}?open=a.md&morph=beta`);
  await expect(w).toHaveTitle('lab · Beta');
  expect(app.windows()).toHaveLength(1);
  expect(stopped()).toBe(''); // kept running for now
  await expect.poll(stopped, {timeout: 15_000}).toBe(`session stop alpha-${ports.alpha}\n`);
});

test('back within keepMinutes: the app it left keeps running', async () => {
  writeFileSync(stops, '');
  const w = app.windows()[0];
  await w.evaluate(to => location.assign(`${to}?morph=alpha`), url('alpha'));
  await expect(w).toHaveTitle('lab · Alpha');
  await w.evaluate(to => location.assign(`${to}?morph=beta`), url('beta')); // beta left, then back before its 3 s
  await expect(w).toHaveTitle('lab · Beta');
  await new Promise(r => setTimeout(r, 4500));
  expect(stopped()).toBe(`session stop alpha-${ports.alpha}\n`); // alpha's stop, after its 3 s; beta's none
});

test('a plain link and Back, no morph named: the app left is the one on the port it left, stopped after keepMinutes', async () => {
  writeFileSync(stops, '');
  const w = app.windows()[0]; // on beta
  await w.evaluate(to => location.assign(to), url('alpha')); // a link to another app's page
  await expect(w).toHaveTitle('lab · Alpha');
  await expect.poll(stopped, {timeout: 15_000}).toBe(`session stop beta-${ports.beta}\n`);
  writeFileSync(stops, '');
  await w.goBack(); // Back: beta again
  await expect(w).toHaveTitle('lab · Beta');
  await expect.poll(stopped, {timeout: 15_000}).toBe(`session stop alpha-${ports.alpha}\n`);
});

test('New window: a named window.open still opens a second window', async () => {
  const w = app.windows()[0];
  const opened = app.waitForEvent('window');
  await w.evaluate(to => void window.open(to, 'Alpha'), url('alpha'));
  await expect(await opened).toHaveTitle('lab · Alpha');
  expect(app.windows()).toHaveLength(2);
});

test('closing the window stops the session on the port it shows now', async () => {
  writeFileSync(stops, '');
  const w = app.windows().find(x => x.url().startsWith(url('beta')))!; // the morphed window, on beta (morph=beta)
  await w.close();
  await expect.poll(stopped, {timeout: 15_000}).toBe(`session stop beta-${ports.beta}\n`);
});

test('a page still cannot navigate off to a site', async () => {
  await app.evaluate(({shell}) => {
    shell.openExternal = (async (u: string) => void ((globalThis as {browsed?: string}).browsed = u)) as typeof shell.openExternal;
  });
  const w = app.windows()[0],
    was = w.url();
  await w.evaluate(() => location.assign('https://example.org/'));
  await expect.poll(() => app.evaluate(() => (globalThis as {browsed?: string}).browsed)).toBe('https://example.org/');
  expect(w.url()).toBe(was);
});

test('a local port with no running session is given no window, and no app window goes to it (#225)', async () => {
  const browsed = () => app.evaluate(() => (globalThis as {browsed?: string}).browsed);
  const w = app.windows()[0],
    was = w.url(),
    open = app.windows().length;
  await w.evaluate(to => location.assign(to), url('dev'));
  await expect.poll(browsed).toBe(url('dev')); // to the browser, as any other link
  expect(w.url()).toBe(was);
  await w.evaluate(to => void window.open(to, 'Dev'), `${url('dev')}?new`);
  await expect.poll(browsed).toBe(`${url('dev')}?new`);
  expect(app.windows()).toHaveLength(open);
  // opened from the command line (`--open`), such a server has its window, and that one opens its own pages
  const next = app.waitForEvent('window');
  await app.evaluate(
    ({app}, to) => app.emit('second-instance', {}, [], '/', {argv: ['electron', '--open', to, '--title', 'Dev']}),
    url('dev'),
  );
  const dev = await next;
  await expect(dev).toHaveTitle('lab · Dev');
  const again = app.waitForEvent('window');
  await dev.evaluate(to => void window.open(to, 'Dev'), `${url('dev')}?again`);
  await expect(await again).toHaveTitle('lab · Dev');
});

test('closing a window gives back at once what it had gone on from', async () => {
  settings({keepMinutes: 10});
  writeFileSync(stops, '');
  const w = app.windows().find(x => x.url().startsWith(url('alpha')))!;
  await w.evaluate(to => location.assign(to), url('beta'));
  await expect(w).toHaveTitle('lab · Beta');
  expect(stopped()).toBe(''); // alpha is kept for ten minutes
  await w.close(); // other windows stay: nothing is quit
  await expect
    .poll(() => stopped().trim().split('\n').sort(), {timeout: 5000})
    .toEqual([`session stop alpha-${ports.alpha}`, `session stop beta-${ports.beta}`]);
  expect(app.windows().length).toBeGreaterThan(0);
});

test('the time over, a server that still counts a window is left running until it no longer does', async () => {
  settings({keepMinutes: 0.02}); // 1.2 s
  const listed = join(home, 'listed');
  const say = (windows: number) =>
    writeFileSync(
      listed,
      JSON.stringify([
        {id: `alpha-${ports.alpha}`, app: 'alpha', port: ports.alpha, windows},
        {id: `beta-${ports.beta}`, app: 'beta', port: ports.beta},
      ]),
    );
  say(1);
  writeFileSync(
    cli,
    `#!/bin/sh\ncase "$1 $2" in\n  "session list") cat '${listed}' ;;\n  *) echo "$*" >> '${stops}'; echo '{}' ;;\nesac\n`,
  );
  const next = app.waitForEvent('window');
  await app.evaluate(
    ({app}, to) => app.emit('second-instance', {}, [], '/', {argv: ['electron', '--open', to, '--title', 'Alpha']}),
    url('alpha'),
  );
  const w = await next;
  await expect(w).toHaveTitle('lab · Alpha');
  writeFileSync(stops, '');
  await w.evaluate(to => location.assign(to), url('beta'));
  await expect(w).toHaveTitle('lab · Beta');
  await new Promise(r => setTimeout(r, 4000)); // well past its time
  expect(stopped()).toBe('');
  say(0); // what ran there is done
  await expect.poll(stopped, {timeout: 20_000}).toBe(`session stop alpha-${ports.alpha}\n`);
});

test('a closed window stops the session it was opened on, not the one that has its port by then', async () => {
  const listed = join(home, 'listed'),
    asked = join(home, 'asked');
  const say = (key: string) => writeFileSync(listed, JSON.stringify([{id: `gamma-${ports.gamma}`, app: 'gamma', port: ports.gamma, key}]));
  say('the-first');
  await app.firstWindow(); // (run alone: the one the Launcher was started with is there)
  writeFileSync(
    cli,
    `#!/bin/sh\ncase "$1 $2" in\n  "session list") cat '${listed}'; echo >> '${asked}' ;;\n  *) echo "$*" >> '${stops}'; echo '{}' ;;\nesac\n`,
  );
  const next = app.waitForEvent('window');
  await app.evaluate(
    ({app}, to) => app.emit('second-instance', {}, [], '/', {argv: ['electron', '--open', to, '--title', 'Gamma']}),
    url('gamma'),
  );
  const w = await next;
  await expect(w).toHaveTitle('lab · Gamma');
  await expect.poll(() => existsSync(asked)).toBe(true); // the window has asked what runs on its port
  say('the-second'); // that server went, and another has its port
  writeFileSync(stops, '');
  await w.close();
  await expect.poll(stopped, {timeout: 5000}).toBe('session stop the-first\n');
});
