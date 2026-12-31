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
import {GRACE, keep} from './keeper.ts';
import {checkDoor, hold} from './lock.ts';
import type {Older} from './older.ts';
import {answered, ended} from './restart.ts';
import {PeopleStore} from './people.ts';
import {appsLog, say} from './say.ts';
import {makeShareHome, removeShareHome} from './share-home.ts';
import {provision} from './station.ts';
import {installedStationHost, StationLifecycle} from './station-lifecycle.ts';
import {freePorts, keepPort, lastPort} from './ports.ts';

const host = '127.0.0.1';

const malachite = (name: string) => import(pathToFileURL(join(process.env.PAPERBOAT_HOME!, 'apps/malachite/server', name + '.ts')).href);

// programs that could not be started: each is said once, however often it is tried, and once when it starts again
const unstarted = new Set<string>();

/**
 * A socket of the share, which one process holds at a time; `taken` is what a second one says. Without it nothing would
 * keep a second share out, so it doesn't go on.
 */
async function take<T>(socket: () => Promise<T>, taken: string) {
  try {
    return await socket();
  } catch (error) {
    if (error instanceof SharedAlready) throw Error(taken);
    throw Error(`This hub can't be shared: the share's socket can't be made: ${(error as Error).message}`);
  }
}

/** The hub in the folder `root`, as Malachite reads it. */
export async function peekHub(root: string): Promise<{id: string; name: string; author?: string}> {
  const {peek} = await malachite('hub');
  const hub = peek(root);
  if (!hub?.id || !hub.name) throw Error('Choose a registered hub folder.');
  return hub;
}

export type How = {
  /** Somebody may be given the right to run code: `--run-code`, and the service. Nobody in a read-only example. */
  runCode: boolean;
  /** Who comes in with the developer code has that right: `--run-code`. */
  codeRuns: boolean;
  /** There is a developer code to come in with: `paperboat share <hub folder>`. A hub the service shares has links alone. */
  developerCode: boolean;
  /** The operator's private station bindings (station.ts). */
  stations?: string;
  /** False: Julix is left out, the host still sets a setting that is gone. */
  julix: boolean;
  /** The public listener's port, never given to an app. */
  port: number;
  /** An app's server ended, or could not be started: which one, and how. */
  fault: (program: string, how: string) => void;
};

export class HubShare {
  readonly root: string;
  private readonly how: How;
  private readonly children = new Set<ChildProcess>();
  // stopped to be started again: their end is not a fault
  private readonly replaced = new WeakSet<ChildProcess>();
  private julix: Julix | undefined;
  private articula: Articula | undefined;
  private stations: StationLifecycle | undefined;
  // The share's own socket, for the apps of the user who shares: their windows join the guests in an open file.
  private door: Door | undefined;
  // and what holds the folder of the hub's people, so that one share alone writes them
  private peopleLock: {close: () => void} | undefined;
  private shareHome: string | undefined;
  private closing: Promise<void> | undefined;
  // what is done if the process ends before `close` has
  private readonly atExit: (() => void)[] = [];

  constructor(root: string, how: How) {
    this.root = realpathSync(root);
    this.how = how;
  }

  /** Starts the hub's apps and waits until each answers: what the gateway serves, and its developer code where it has one. */
  async open() {
    const {root, how} = this;
    const apps = join(process.env.PAPERBOAT_HOME!, 'apps');
    const mal = join(apps, 'malachite'),
      simp = join(apps, 'simplicial');
    const {peek, exampleAbove} = await malachite('hub');
    const {ensureCode, readCode, spoken, codeFile} = await malachite('shareCode');
    const hub = await peekHub(root);
    // taken before anything starts, and until everything is written: two shares would have two live copies of a file
    this.onExit(() => {
      this.door?.close();
      this.peopleLock?.close();
    });
    const taken = 'This hub is shared already. Stop that share first.';
    this.door = await take(() => (checkDoor(runtimeDir(), root), openDoor({runtimeDir: runtimeDir(), hub: hub.id, root})), taken);
    // That socket is in the runtime folder, and of the folder alone. What keeps the people lies with them: a share that
    // looks elsewhere, or one of a copy of the folder, which has its id, writes the same file of who is in.
    const [, kept] = PeopleStore.folders(process.env.PAPERBOAT_HOME!, hub.id);
    this.peopleLock = await take(
      () => hold(hub.id, kept),
      'A hub with this id is shared already, perhaps from a copy of its folder. Stop that share first.',
    );
    // before anything starts: a file of who is in that can't be read is named, and left as it is
    const people = PeopleStore.open(process.env.PAPERBOAT_HOME!, hub.id);
    const packages = await provision(how.stations, root, hub.id);
    const shareHome = (this.shareHome = await makeShareHome(process.env.PAPERBOAT_HOME!));
    // on the way out, however the share ends; what can't be removed now goes at a later share's start
    this.onExit(() => this.removeShareHome());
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
    const example = exampleAbove(root);
    if (how.codeRuns && example) throw Error('A read-only example runs no code for guests.');
    const runCode = how.runCode && !example;
    // An app that doesn't know each person's right has what it is started with for everybody: the right to run only while
    // everybody in People may run.
    const execute = runCode && people.everyGuestMayRun();
    // a read-only example is not shared in the apps that write its files through a server of their own
    const julixThere = how.julix && !example && existsSync(join(apps, 'julix/server/gateway.ts'));
    const installed = julixThere ? await installedJulix(apps) : undefined;
    if (julixThere && !installed) say.error('Julix is not shared. Update Julix to share it.');
    if (!example && articulaShares(apps)) {
      // a file has one live copy, and a .mo file's is Articula's: a Julix beside it has to leave them to it
      if (installed && !installed.leaves) say.error('Articula is not shared. Update Julix to share it too.');
      else this.articula = await startArticula(apps, root, hub.id, execute, shareHome);
    }
    const articula = this.articula;
    const grant = {execute, home: shareHome, ...(articula ? {leave: ['mo']} : {})};
    if (installed) this.julix = await startJulix(installed, root, hub.id, grant);
    const julix = this.julix;
    const token = randomBytes(32).toString('hex');
    const [malachitePort, simplicial, free] = await freePorts(3, how.port);
    // A guest's page is told the station's port and stays open while the share is started again, after an update say.
    const stationPort = join(kept, 'station-port');
    const scratchpadPort = await lastPort(stationPort, free, [how.port, malachitePort, simplicial]);
    const ports = {malachite: malachitePort, simplicial};
    let station = scratchpadPort;
    const run = (program: string, args: string[], backend: boolean, own?: NodeJS.ProcessEnv) => {
      // Node's own path says nothing of which app's server it runs
      const app = program === process.execPath ? args[0] : program;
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
      child.once('spawn', () => {
        if (unstarted.delete(program)) say.error('Started again:', program);
      });
      child.on('error', () => {
        this.children.delete(child);
        if (!unstarted.has(program)) say.error('Could not start', program);
        unstarted.add(program);
        if (!this.replaced.has(child)) how.fault(app, 'could not be started');
      });
      child.once('exit', (code, signal) => {
        this.children.delete(child);
        if (!this.closing && !this.replaced.has(child)) how.fault(app, signal ? 'was ended by ' + signal : 'ended with exit code ' + code);
      });
      return child;
    };
    const starts = {
      malachite: (execute: boolean) =>
        run(process.execPath, [join(mal, 'server/main.ts'), root, '--port', String(ports.malachite)], true, {
          PAPERBOAT_SHARE_CELLS: execute ? JSON.stringify({root, hub: hub.id, execute: 'julia'}) : undefined,
        }),
      simplicial: (execute: boolean) =>
        run(
          join(simp, 'bin/simplicial-engine'),
          ['web', 'start', '--host', host, '--port', String(ports.simplicial), '--folder', root],
          true,
          {PAPERBOAT_SHARE_RUN_CODE: execute ? '1' : undefined},
        ),
      scratchpad: () => run(join(simp, 'bin/paperboat-scratchpad'), ['--port', String(station)], false),
    };
    const running = {malachite: starts.malachite(execute), simplicial: starts.simplicial(execute), scratchpad: starts.scratchpad()};
    // A port found free may be another program's by the time a server listens there. So one that does not come up is given
    // another port, none of those the others have.
    const move = async (name: keyof typeof running) => {
      let port: number;
      do [port] = await freePorts(1, how.port);
      while (port === ports.malachite || port === ports.simplicial || port === station);
      if (name === 'scratchpad') station = port;
      else ports[name] = port;
    };
    // the end of one while it first starts is no fault: it is started again
    for (const child of Object.values(running)) this.replaced.add(child);
    const says = {malachite: 'Malachite', simplicial: 'Simplicial', scratchpad: "Simplicial's station"};
    /** Waits for a server's first start, which is made three times at most. Whether it knows each person's right. */
    const first = async (name: keyof typeof running) => {
      for (let tries = 1; ; tries++) {
        const child = running[name];
        try {
          const rights = await answered(name === 'scratchpad' ? station : ports[name], child);
          if (child.exitCode !== null || child.signalCode !== null) throw Error('its server ended');
          this.replaced.delete(child);
          return rights;
        } catch (error) {
          await ended(child);
          if (this.closing || tries === 3)
            throw Error(says[name] + ' did not start: ' + (error as Error).message + (appsLog ? '. It printed why to ' + appsLog : ''));
          await move(name);
          if (this.closing) throw error;
          this.replaced.add((running[name] = starts[name](execute)));
        }
      }
    };
    // those that don't know each person's right are started again whenever who may run code changes
    const older: Older[] = [];
    for (const name of ['malachite', 'simplicial'] as const) {
      if (await first(name)) continue;
      older.push({
        name,
        execute,
        restart: async execute => {
          this.replaced.add(running[name]);
          await ended(running[name]);
          if (this.closing) return;
          const child = (running[name] = starts[name](execute));
          // its end while it starts fails this start alone, which is tried again
          this.replaced.add(child);
          try {
            await answered(ports[name], child);
          } catch (error) {
            await ended(child);
            await move(name); // for the next try
            throw error;
          }
          this.replaced.delete(child);
          if (child.exitCode !== null || child.signalCode !== null) throw Error('its server ended');
        },
      });
    }
    await first('scratchpad');
    // the port it was started on is the one kept, also when the last one was taken before it listened
    keepPort(stationPort, station);
    if (julix && !julix.rights)
      older.push({
        name: 'julix',
        execute,
        restart: async execute => {
          julix.close();
          Object.assign(julix, await startJulix(installed!, root, hub.id, {...grant, execute}));
          if (this.closing) julix.close();
        },
      });
    if (articula && !articula.rights)
      older.push({
        name: 'articula',
        execute,
        restart: async execute => {
          articula.close();
          Object.assign(articula, await startArticula(apps, root, hub.id, execute, shareHome));
          if (this.closing) articula.close();
        },
      });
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
      codeRuns: how.codeRuns,
      older,
      locked: moved,
      readCode: how.developerCode ? () => (moved() ? null : readCode(root)) : undefined,
    };
    const code: string | undefined = how.developerCode ? ensureCode(root) : undefined;
    return {
      hub: gatewayHub,
      ...(code ? {code: spoken(code) as string, codeFile: codeFile(root) as string} : {}),
      /** Which app has the live copy of which files. */
      live: {malachite: ['md'], simplicial: ['psf'], ...(articula ? {articula: ['mo']} : {}), ...(julix ? {julix: ['*']} : {})} as Record<
        string,
        string[]
      >,
      door: this.door,
    };
  }

  private onExit(run: () => void) {
    process.once('exit', run);
    this.atExit.push(run);
  }

  private removeShareHome() {
    if (!this.shareHome) return;
    try {
      removeShareHome(this.shareHome);
    } catch {}
  }

  /** Ends what it started; what hasn't ended after GRACE is killed. */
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
        delay(GRACE, undefined, {signal: late.signal}).then(
          () => {
            for (const child of this.children) child.kill('SIGKILL');
          },
          () => {},
        ),
      ]);
      late.abort();
      this.peopleLock?.close();
      this.door?.close();
      this.removeShareHome();
      // a share that was closed leaves the process nothing to hold on to
      for (const run of this.atExit.splice(0)) process.off('exit', run);
    })();
    return this.closing;
  }
}
