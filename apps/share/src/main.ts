// One loopback listener per shared hub. Backends have dedicated private ports and
// must reject a direct browser request before we send them any participant data.
import {spawn, type ChildProcess} from 'node:child_process';
import {randomBytes} from 'node:crypto';
import {once} from 'node:events';
import {existsSync, realpathSync} from 'node:fs';
import {join} from 'node:path';
import {setTimeout as delay} from 'node:timers/promises';
import {pathToFileURL} from 'node:url';
import {openDoor, SharedAlready, type Door} from '@paperboatlab/collab/share';
import {runtimeDir} from '@paperboatlab/ui/app-server';
import {articulaShares, startArticula, type Articula} from './articula.ts';
import {installedJulix, startJulix, type Julix} from './julix.ts';
import {keep} from './keeper.ts';
import {makeShareHome, removeShareHome} from './share-home.ts';
import {provision, takeBindings} from './station.ts';
import {installedStationHost, StationLifecycle} from './station-lifecycle.ts';
import {gateway} from './gateway.ts';
import {PeopleStore} from './people.ts';
import {freePorts} from './ports.ts';

const host = '127.0.0.1';
const children = new Set<ChildProcess>();
let julix: Julix | undefined;
let articula: Articula | undefined;
let stations: StationLifecycle | undefined;
// The share's own socket, for the apps of the user who shares: their windows join the guests in an open file.
let door: Door | undefined;
let stopping = false;
function stop(status: number) {
  if (stopping) return;
  stopping = true;
  door?.end();
  julix?.close();
  articula?.close();
  const pending = [...children].map(child => {
    if (child.exitCode !== null || child.signalCode !== null) return Promise.resolve();
    const exited = once(child, 'exit').then(() => undefined);
    child.kill();
    return exited;
  });
  pending.push(stations?.close() ?? Promise.resolve());
  const timer = setTimeout(() => {
    for (const child of children) child.kill('SIGKILL');
    process.exit(status);
  }, 4000);
  void Promise.all(pending).then(() => {
    clearTimeout(timer);
    process.exit(status);
  });
}
process.once('SIGTERM', () => stop(0));
process.once('SIGINT', () => stop(0));
async function start() {
  const root = realpathSync(process.argv[2]);
  const apps = join(process.env.PAPERBOAT_HOME!, 'apps');
  const mal = join(apps, 'malachite'),
    simp = join(apps, 'simplicial');
  const moduleAt = (name: string) => import(pathToFileURL(join(mal, 'server', name + '.ts')).href);
  const {peek, exampleAbove} = await moduleAt('hub');
  const {ensureCode, readCode, spoken, codeFile} = await moduleAt('shareCode');
  const hub = peek(root);
  if (!hub?.id || !hub.name) throw Error('Choose a registered hub folder.');
  // taken before anything starts, and until everything is written: two shares would have two live copies of a file
  try {
    door = await openDoor({runtimeDir: runtimeDir(), hub: hub.id, root});
    process.once('exit', door.close);
  } catch (error) {
    if (error instanceof SharedAlready) throw Error('This hub is shared already. Stop that share first.');
    console.error("Your own windows don't join the live editing:", (error as Error).message);
  }
  // before anything starts: a file of who is in that can't be read is named, and left as it is
  const people = PeopleStore.open(process.env.PAPERBOAT_HOME!, hub.id);
  const packages = await provision(takeBindings(process.env), root, hub.id);
  const shareHome = await makeShareHome(process.env.PAPERBOAT_HOME!);
  // on the way out, however the share ends; what can't be removed now goes at a later share's start
  process.once('exit', () => {
    try {
      removeShareHome(shareHome);
    } catch {}
  });
  const paperboatBin = process.env.PAPERBOAT_BIN;
  if (paperboatBin) {
    const engine = join(simp, 'bin/simplicial-engine');
    stations = new StationLifecycle(root, engine, installedStationHost(paperboatBin), simp, shareHome);
  }
  for (const packageStation of packages) {
    const url = 'http://' + host + ':' + packageStation.port + '/paperboat/station.js';
    for (const authenticated of [false, true]) {
      const reply = await fetch(url, {
        redirect: 'manual',
        signal: AbortSignal.timeout(2000),
        headers: authenticated ? {'X-Paperboat-Station-Token': packageStation.token} : {},
      });
      await reply.body?.cancel();
      if (reply.status !== (authenticated ? 200 : 403) || !packageStation.current())
        throw Error('Expected a current private token-protected station');
    }
  }
  // Only `paperboat share --run-code` lets guests run code, in Julix and in Malachite's cells: no setting, hub file or
  // request does. The settings that did are taken out of what the apps are given. Simplicial's server is told of the flag
  // too, for what a guest does there that builds code.
  const runCode = process.argv.slice(3).includes('--run-code');
  const list = process.env.PAPERBOAT_SHARE_JULIX,
    cells = process.env.PAPERBOAT_SHARE_CELLS;
  delete process.env.PAPERBOAT_SHARE_JULIX;
  delete process.env.PAPERBOAT_SHARE_CELLS;
  const example = exampleAbove(root);
  if (runCode && example) throw Error('A read-only example runs no code for guests.');
  if (cells !== undefined)
    console.error('PAPERBOAT_SHARE_CELLS is gone: only --run-code lets guests run code, any code on this computer. Unset it.');
  if (list !== undefined)
    console.error(
      'Julix is not shared: the script list is gone. Unset PAPERBOAT_SHARE_JULIX to share the whole hub, and add --run-code only if guests may run any code on this computer.',
    );
  // a read-only example is not shared in the apps that write its files through a server of their own
  const julixThere = list === undefined && !example && existsSync(join(apps, 'julix/server/gateway.ts'));
  const installed = julixThere ? await installedJulix(apps) : undefined;
  if (julixThere && !installed) console.error('Julix is not shared. Update Julix to share it.');
  if (!example && articulaShares(apps)) {
    // a file has one live copy, and a .mo file's is Articula's: a Julix beside it has to leave them to it
    if (installed && !installed.leaves) console.error('Articula is not shared. Update Julix to share it too.');
    else articula = await startArticula(apps, root, hub.id, runCode, shareHome);
  }
  const grant = {execute: runCode, home: shareHome, ...(articula ? {leave: ['mo']} : {})};
  if (installed) julix = await startJulix(installed, root, hub.id, grant);
  const port = Number(process.env.PAPERBOAT_SHARE_PORT ?? 30470);
  const token = randomBytes(32).toString('hex');
  const [malachite, simplicial, station] = await freePorts(3, port);
  const ports = {malachite, simplicial};
  const origin = 'http://' + host + ':' + port;
  // the folder is another hub's by now, or none: nothing that was loaded for this one answers
  const moved = () => !!(julix || articula || packages.length) && peek(root)?.id !== hub.id;
  const server = gateway(
    [
      {
        id: hub.id,
        name: hub.name,
        token,
        ports,
        station,
        packages,
        stations,
        julix,
        articula,
        launcher: {
          root,
          bin: process.env.PAPERBOAT_BIN,
          scrubRoots: [root, ...(process.env.PAPERBOAT_HOME ? [process.env.PAPERBOAT_HOME] : [])],
        },
        author: hub.author,
        people,
        runCode,
        locked: moved,
        readCode: () => (moved() ? null : readCode(root)),
      },
    ],
    origin,
  );
  function run(program: string, args: string[], backend: boolean, own?: NodeJS.ProcessEnv) {
    const child = spawn(program, args, {
      cwd: root,
      env: {
        ...process.env,
        ...own,
        PAPERBOAT_ROOT: simp,
        PAPERBOAT_NO_SCRATCHPAD: '1',
        PAPERBOAT_SHARE_HOME: shareHome,
        PAPERBOAT_STATION_TOKEN: backend ? undefined : token,
        PAPERBOAT_GATEWAY_TOKEN: backend ? token : undefined,
      },
      stdio: ['ignore', 'ignore', 'inherit'],
    });
    children.add(child);
    keep(child);
    child.on('error', () => {
      children.delete(child);
      console.error('Could not start', program);
      stop(1);
    });
    child.once('exit', () => {
      children.delete(child);
      if (!stopping) stop(1);
    });
  }
  run(process.execPath, [join(mal, 'server/main.ts'), root, '--port', String(ports.malachite)], true, {
    PAPERBOAT_SHARE_CELLS: runCode ? JSON.stringify({root, hub: hub.id, execute: 'julia'}) : undefined,
  });
  run(join(simp, 'bin/simplicial-engine'), ['web', 'start', '--host', host, '--port', String(ports.simplicial), '--folder', root], true, {
    PAPERBOAT_SHARE_RUN_CODE: runCode ? '1' : undefined,
  });
  run(join(simp, 'bin/paperboat-scratchpad'), ['--port', String(station)], false);
  for (const address of [...Object.values(ports), station]) {
    for (let i = 0; ; i++) {
      const reply = await fetch('http://' + host + ':' + address + '/', {redirect: 'manual', signal: AbortSignal.timeout(1000)}).catch(
        () => null,
      );
      if (reply?.status === 403) break;
      if (reply || i >= 100) throw Error('Both installed apps must support shared hub sign-in.');
      await delay(100);
    }
  }
  const code = ensureCode(root);
  server.listen(port, host);
  await once(server, 'listening');
  const live = {malachite: ['md'], simplicial: ['psf'], ...(articula ? {articula: ['mo']} : {}), ...(julix ? {julix: ['*']} : {})};
  door?.open({live, ...server.door(hub.id)});
  console.log('Shared hub', origin + '/h/' + hub.id + '/');
  if (runCode) {
    console.log('Running code is on: anyone who signs in can run any code on this computer, as your user.');
    console.log('Give the code only to people you trust with this computer.');
  }
  console.log('Developer code', process.stdout.isTTY ? spoken(code) : 'in ' + codeFile(root));
}
start().catch(e => {
  console.error('paperboat share:', e.message);
  stop(1);
});
