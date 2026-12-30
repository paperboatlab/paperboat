// Two servers that share a hub id (a hub folder copied or synced to both) are two hubs: each is reached and keeps its own
// sign-in. Both run on 127.0.0.1, where their cookies have one name and one path: a shared session would lose one.

import {_electron as electron, expect, test, type ElectronApplication} from '@playwright/test';
import {execFile, execFileSync} from 'node:child_process';
import {once} from 'node:events';
import {mkdirSync, writeFileSync} from 'node:fs';
import http from 'node:http';
import type {AddressInfo} from 'node:net';
import {join} from 'node:path';
import {promisify} from 'node:util';
import {gateway} from '../../share/src/gateway.ts';
import {PeopleStore} from '../../share/src/people.ts';
import {closeLauncher, removeHome, tempHome} from './home.ts';

const here = new URL('.', import.meta.url).pathname;
const bin = process.env.PAPERBOAT_BIN || join(here, '../../../build/paperboat');
const home = tempHome('pb-remote-twins-');
const env = {
  ...process.env,
  HOME: join(home, 'h'),
  PAPERBOAT_BIN: bin,
  PAPERBOAT_HOME: home,
  PAPERBOAT_RUNTIME_DIR: join(home, 'run'),
  PAPERBOAT_DATA_DIR: join(home, 'data'),
  PAPERBOAT_BACKENDS: 'native',
  XDG_DATA_HOME: join(home, 'xdg'),
};
const code = 'abcde-fghij-klmno-pqrst-uvwxy';
// the share asks `paperboat hub show` for the overview; what else it asks gets an empty answer. Not `execFileSync`: it
// holds up the test's own steps
const runCli = async (argv: string[]) =>
  argv[0] === 'hub' ? JSON.parse((await promisify(execFile)(bin, [...argv, '--json'], {env, timeout: 30_000})).stdout) : [];

let app: ElectronApplication;
const servers: http.Server[] = [];
const listen = async (s: http.Server) => {
  servers.push(s);
  s.listen(0, '127.0.0.1');
  await once(s, 'listening');
  return (s.address() as AddressInfo).port;
};

/** A share of its own folder under the hub id `lab`, holding one note named after it. */
async function share(name: string) {
  const root = join(home, name);
  mkdirSync(join(root, '.paperboat'), {recursive: true});
  mkdirSync(join(root, 'notes'));
  writeFileSync(join(root, '.paperboat/hub.toml'), `id = "lab"\nname = "${name}"\nauthor = "Ada"\ncreated = "2026-12-10T00:00:00Z"\n`);
  writeFileSync(join(root, `notes/${name}.md`), `# ${name}\n`);
  const backend = () => listen(http.createServer((_q, r) => void r.end('ok')));
  const ports = {malachite: await backend(), simplicial: await backend()};
  const free = http.createServer();
  free.listen(0, '127.0.0.1');
  await once(free, 'listening');
  const {port} = free.address() as AddressInfo;
  free.close();
  await once(free, 'close');
  const server = gateway(
    [
      {
        id: 'lab',
        name,
        token: 'z'.repeat(64),
        ports,
        readCode: () => code,
        people: PeopleStore.open(join(home, name + ' kept'), 'lab'),
        launcher: {root, scrubRoots: [root, home], runCli},
      },
    ],
    `http://127.0.0.1:${port}`,
  );
  servers.push(server);
  server.listen(port, '127.0.0.1');
  await once(server, 'listening');
  return `http://127.0.0.1:${port}/h/lab`;
}

test.afterAll(async () => {
  await closeLauncher(app);
  for (const s of servers.filter(s => s.listening)) {
    s.close();
    s.closeAllConnections();
  }
  try {
    execFileSync(bin, ['daemon', 'stop'], {env, timeout: 30_000, stdio: 'ignore'});
  } catch {}
  removeHome(home);
});

test('two servers with one hub id: each is reached and keeps its own sign-in', async () => {
  const hubs = [
    {name: 'North Bench', url: await share('North Bench')},
    {name: 'South Bench', url: await share('South Bench')},
  ];
  app = await electron.launch({args: [join(here, '..'), ...(process.env.CI ? ['--no-sandbox', '--disable-gpu'] : [])], env});
  const page = await app.firstWindow();
  await page.locator('header.bar .pb-hub-pill').click();
  const dialog = page.getByRole('dialog', {name: 'Hubs'});
  for (const hub of hubs) {
    await dialog.getByRole('button', {name: 'Connect to remote hub…'}).click();
    const connect = page.getByRole('dialog', {name: 'Connect to remote hub'});
    await connect.getByRole('textbox', {name: 'Remote hub URL'}).fill(hub.url);
    await connect.getByRole('textbox', {name: 'Label (optional)'}).fill(hub.name);
    await connect.getByLabel('Developer code (optional)').fill(code);
    await connect.getByRole('textbox', {name: 'Your name'}).fill('Ada');
    await connect.getByRole('button', {name: 'Connect'}).click();
    await expect(connect).toHaveCount(0);
    await expect(dialog.locator('.pb-hub-overview')).toContainText(`${hub.name}.md`);
  }
  // back and forth: each one's own files, and no sign-in asked again
  for (const hub of [hubs[0]!, hubs[1]!, hubs[0]!]) {
    await dialog.locator('.item-row', {hasText: hub.name}).click();
    await expect(dialog.locator('.pb-hub-overview')).toContainText(`${hub.name}.md`);
    await expect(dialog.locator('.remote-trouble')).toHaveCount(0);
  }
});
