// One shared hub: the apps' servers it starts for it, what the gateway is told of them, and its door for the host's own
// windows. `paperboat share <hub folder>` serves one, the service (service.ts) every hub of its list.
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
import type {Hub} from './gateway.ts';
import {installedJulix, startJulix, type Julix} from './julix.ts';
import {keep} from './keeper.ts';
import {PeopleStore} from './people.ts';
import {makeShareHome, removeShareHome} from './share-home.ts';
import {provision} from './station.ts';
import {installedStationHost, StationLifecycle} from './station-lifecycle.ts';
import {freePorts} from './ports.ts';

const host = '127.0.0.1';

const malachite = (name: string) => import(pathToFileURL(join(process.env.PAPERBOAT_HOME!, 'apps/malachite/server', name + '.ts')).href);

/** The hub in the folder `root`, as Malachite reads it. */
export async function peekHub(root: string): Promise<{id: string; name: string; author?: string}> {
  const {peek} = await malachite('hub');
  const hub = peek(root);
  if (!hub?.id || !hub.name) throw Error('Choose a registered hub folder.');
  return hub;
}

export type How = {
  /** Guests may run code: `--run-code`. */
  runCode: boolean;
  /** The operator's private station bindings (station.ts). */
  stations?: string;
  /** False: Julix is left out, the host still sets a setting that is gone. */
  julix: boolean;
  /** The public listener's port, never given to an app. */
  port: number;
  /** An app's server ended, or could not be started. */
  fault: (program: string) => void;
};

export class HubShare {
  readonly root: string;
  private readonly how: How;
  private readonly children = new Set<ChildProcess>();
  private julix: Julix | undefined;
  private articula: Articula | undefined;
  private stations: StationLifecycle | undefined;
  // The share's own socket, for the apps of the user who shares: their windows join the guests in an open file.
  private door: Door | undefined;
  private shareHome: string | undefined;
  private closing: Promise<void> | undefined;

  constructor(root: string, how: How) {
    this.root = realpathSync(root);
    this.how = how;
  }

  /** Starts the hub's apps and waits until each answers: what the gateway serves, and its developer code. */
  async open() {
    const {root, how} = this;
    const apps = join(process.env.PAPERBOAT_HOME!, 'apps');
    const mal = join(apps, 'malachite'),
      simp = join(apps, 'simplicial');
    const {peek, exampleAbove} = await malachite('hub');
    const {ensureCode, readCode, spoken, codeFile} = await malachite('shareCode');
    const hub = await peekHub(root);
    // taken before anything starts, and until everything is written: two shares would have two live copies of a file
    try {
      this.door = await openDoor({runtimeDir: runtimeDir(), hub: hub.id, root});
      process.once('exit', this.door.close);
    } catch (error) {
      if (error instanceof SharedAlready) throw Error('This hub is shared already. Stop that share first.');
      console.error("Your own windows don't join the live editing:", (error as Error).message);
    }
    // before anything starts: a file of who is in that can't be read is named, and left as it is
    const people = PeopleStore.open(process.env.PAPERBOAT_HOME!, hub.id);
    const packages = await provision(how.stations, root, hub.id);
    const shareHome = (this.shareHome = await makeShareHome(process.env.PAPERBOAT_HOME!));
    // on the way out, however the share ends; what can't be removed now goes at a later share's start
    process.once('exit', () => this.removeShareHome());
    const paperboatBin = process.env.PAPERBOAT_BIN;
    if (paperboatBin) {
      const engine = join(simp, 'bin/simplicial-engine');
      this.stations = new StationLifecycle(root, engine, installedStationHost(paperboatBin), simp, shareHome);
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
    const {runCode} = how;
    const example = exampleAbove(root);
    if (runCode && example) throw Error('A read-only example runs no code for guests.');
    // a read-only example is not shared in the apps that write its files through a server of their own
    const julixThere = how.julix && !example && existsSync(join(apps, 'julix/server/gateway.ts'));
    const installed = julixThere ? await installedJulix(apps) : undefined;
    if (julixThere && !installed) console.error('Julix is not shared. Update Julix to share it.');
    if (!example && articulaShares(apps)) {
      // a file has one live copy, and a .mo file's is Articula's: a Julix beside it has to leave them to it
      if (installed && !installed.leaves) console.error('Articula is not shared. Update Julix to share it too.');
      else this.articula = await startArticula(apps, root, hub.id, runCode, shareHome);
    }
    const articula = this.articula;
    const grant = {execute: runCode, home: shareHome, ...(articula ? {leave: ['mo']} : {})};
    if (installed) this.julix = await startJulix(installed, root, hub.id, grant);
    const julix = this.julix;
    const token = randomBytes(32).toString('hex');
    const [malachitePort, simplicial, station] = await freePorts(3, how.port);
    const ports = {malachite: malachitePort, simplicial};
    const run = (program: string, args: string[], backend: boolean, own?: NodeJS.ProcessEnv) => {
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
      this.children.add(child);
      keep(child);
      child.on('error', () => {
        this.children.delete(child);
        console.error('Could not start', program);
        how.fault(program);
      });
      child.once('exit', () => {
        this.children.delete(child);
        if (!this.closing) how.fault(program);
      });
    };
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
    // the folder is another hub's by now, or none: nothing that was loaded for this one answers
    const moved = () => !!(julix || articula || packages.length) && peek(root)?.id !== hub.id;
    const gatewayHub: Hub = {
      id: hub.id,
      name: hub.name,
      token,
      ports,
      station,
      packages,
      stations: this.stations,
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
    };
    const code: string = ensureCode(root);
    return {
      hub: gatewayHub,
      code: spoken(code) as string,
      codeFile: codeFile(root) as string,
      /** Which app has the live copy of which files. */
      live: {malachite: ['md'], simplicial: ['psf'], ...(articula ? {articula: ['mo']} : {}), ...(julix ? {julix: ['*']} : {})} as Record<
        string,
        string[]
      >,
      door: this.door,
    };
  }

  private removeShareHome() {
    if (!this.shareHome) return;
    try {
      removeShareHome(this.shareHome);
    } catch {}
  }

  /** Ends what it started; what hasn't ended after 4 s is killed. */
  close() {
    this.closing ??= (async () => {
      this.door?.end();
      this.julix?.close();
      this.articula?.close();
      const pending = [...this.children].map(child => {
        if (child.exitCode !== null || child.signalCode !== null) return Promise.resolve();
        const exited = once(child, 'exit').then(() => undefined);
        child.kill();
        return exited;
      });
      pending.push(this.stations?.close() ?? Promise.resolve());
      const late = new AbortController();
      await Promise.race([
        Promise.all(pending),
        delay(4000, undefined, {signal: late.signal}).then(
          () => {
            for (const child of this.children) child.kill('SIGKILL');
          },
          () => {},
        ),
      ]);
      late.abort();
      this.door?.close();
      this.removeShareHome();
    })();
    return this.closing;
  }
}
