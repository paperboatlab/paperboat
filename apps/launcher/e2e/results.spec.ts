// A results file handed to the Launcher (paperboat#512, electron/results.ts): `paperboat-launcher step.pbr`, as the
// desktop's Open with runs it, opens the app that wrote it (the manifest's origin.app) on the file's folder, the file
// opened there; a script's opens in Julix; with no app installed that views it, the Launcher says so. A stand-in CLI
// (its app list from a file, its app open written down) and a stand-in app page (python's http.server).

import {_electron as electron, expect, test, type ElectronApplication} from '@playwright/test';
import {spawn, type ChildProcess} from 'node:child_process';
import {chmodSync, copyFileSync, existsSync, mkdirSync, readFileSync, writeFileSync} from 'node:fs';
import {createServer} from 'node:net';
import {join} from 'node:path';
import {closeLauncher, tempHome, removeHome} from './home.ts';

const here = new URL('.', import.meta.url).pathname;
const fixtures = join(here, '../../../tests/pbr/read');
const home = tempHome('pb-results-');
const calls = join(home, 'calls'),
  list = join(home, 'apps.json'),
  cli = join(home, 'paperboat'),
  lab = join(home, 'lab', 'runs');
const env = {...process.env, PAPERBOAT_BIN: cli, PAPERBOAT_HOME: home, PAPERBOAT_RUNTIME_DIR: join(home, 'run')};
const args = (...more: string[]) => [join(here, '..'), ...(process.env.CI ? ['--no-sandbox', '--disable-gpu'] : []), ...more];
test.describe.configure({mode: 'serial'});

let port = 0,
  server: ChildProcess | undefined,
  app: ElectronApplication | undefined;
const page = () => `http://127.0.0.1:${port}/`;
const said = () => (existsSync(calls) ? readFileSync(calls, 'utf8') : '');
const installed = (...names: string[]) =>
  writeFileSync(
    list,
    JSON.stringify(
      // every field the CLI's app list always has: the Apps page reads them (an app's runtimes, its sessions)
      ['malachite', 'julix', 'articula', 'simplicial'].map(name => ({
        name,
        label: name[0].toUpperCase() + name.slice(1),
        description: '',
        installed: names.includes(name) ? {version: '1.0.0', from: ''} : null,
        sessions: 0,
        runtimes: [],
        repo: '',
        opens: [],
        views: ['pbr'],
      })),
    ),
  );

test.beforeAll(async () => {
  port = await new Promise<number>(done => {
    const s = createServer().listen(0, '127.0.0.1', () => {
      const a = s.address() as {port: number};
      s.close(() => done(a.port));
    });
  });
  mkdirSync(lab, {recursive: true});
  copyFileSync(join(fixtures, 'results/minimal/file.pbr'), join(lab, 'motor-step.pbr')); // origin.app = "simplicial"
  copyFileSync(join(fixtures, 'container/unknown-kind/file.pbr'), join(lab, 'fit.pbr')); // origin.app = "script"
  writeFileSync(join(lab, 'broken.pbr'), 'not a zip');
  // app open answers with the stand-in page; every app open written down; what the Launcher's page reads, empty in
  // the CLI's own shapes (an {} where it maps a list breaks the page, its toast with it); the about the page reads
  // too (#543); anything else an empty answer
  const empty: Record<string, string> = {
    'help --json': '[]',
    'session list': '[]',
    'package search': '[]',
    'index list': '[]',
    'runtime ps': '[]',
    'package status': '{"packages": [], "loose": [], "waiting": [], "kinds": []}',
    'runtime list': '{"runtimes": [], "errors": [], "backends": []}',
  };
  const answers = Object.entries(empty).map(([c, j]) => `  "${c}") echo '${j}' ;;\n`);
  // the list that is kept answers at once; one that asks the network hangs (paperboat#994)
  writeFileSync(
    cli,
    `#!/bin/sh\ncase "$1 $2" in\n  "app list") case "$*" in *--kept*) cat '${list}' ;; *) exec sleep 20 ;; esac ;;\n  "app open") echo "$*" >> '${calls}'; echo '{"url": "${page()}"}' ;;\n${answers.join('')}` +
      `  "about "*) echo '{"paperboat": "0.0.0", "channel": "stable", "home": "${home}", "daemon": null, "apps": [], "toolkits": []}' ;;\n` +
      `  *) echo '{}' ;;\nesac\n`,
  );
  chmodSync(cli, 0o755);
  const dir = join(home, 'page');
  mkdirSync(dir);
  writeFileSync(join(dir, 'index.html'), '<!doctype html><meta charset="utf-8"><title>lab · The app</title><p>app</p>');
  server = spawn('python3', ['-m', 'http.server', String(port), '--bind', '127.0.0.1', '--directory', dir], {stdio: 'ignore'});
  await expect
    .poll(
      () =>
        fetch(page()).then(
          r => r.ok,
          () => false,
        ),
      {timeout: 15_000},
    )
    .toBe(true);
});

test.afterEach(async () => {
  await closeLauncher(app);
  app = undefined;
  writeFileSync(calls, '');
});

test.afterAll(async () => {
  server?.kill();
  removeHome(home);
});

test('a .pbr opens in the app that wrote it, on its folder, the file opened there', async () => {
  installed('malachite', 'julix', 'simplicial');
  app = await electron.launch({args: args(join(lab, 'motor-step.pbr')), env});
  const w = await app.firstWindow();
  await expect(w).toHaveTitle('lab · The app');
  expect(w.url()).toBe(`${page()}?open=motor-step.pbr`);
  expect(said()).toBe(`app open simplicial ${lab} --no-open --json\n`);
  expect(app.windows()).toHaveLength(1); // the app's window only: no Launcher window
});

test("a script's results open in Julix; the desktop's file:// URL is a file too", async () => {
  installed('malachite', 'julix', 'simplicial');
  app = await electron.launch({args: args(`file://${join(lab, 'fit.pbr')}`), env});
  await expect(await app.firstWindow()).toHaveTitle('lab · The app');
  expect(said()).toBe(`app open julix ${lab} --no-open --json\n`);
});

test('a file whose manifest cannot be read, its app not installed: the first installed app that views pbr', async () => {
  installed('julix', 'articula');
  app = await electron.launch({args: args(join(lab, 'broken.pbr')), env});
  await expect(await app.firstWindow()).toHaveTitle('lab · The app');
  expect(said()).toBe(`app open julix ${lab} --no-open --json\n`);
});

test('no app installed that views it: the Launcher says so', async () => {
  installed();
  app = await electron.launch({args: args(join(lab, 'motor-step.pbr')), env});
  const w = await app.firstWindow();
  await expect(w.getByText('No app to open motor-step.pbr in')).toBeVisible();
  expect(said()).toBe('');
});
