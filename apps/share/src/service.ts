// `paperboat share --serve`: every hub of shared/hubs.json (shared.ts) on one loopback listener, and the command's socket
// (control.ts). The user's systemd runs it (paperboat-share.service), or a terminal does. One that `paperboat share` starts
// in its own terminal (`--terminal`) serves what it is asked to and leaves the list alone. It ends when it is told to stop
// the last hub it shares, after a minute with nothing to serve (its port is free again, however a share was given up), and
// with a fault when an app's server ends: the system starts it again. What it writes to its log never has a code in it.
import {once} from 'node:events';
import {realpathSync} from 'node:fs';
import http from 'node:http';
import type {AddressInfo} from 'node:net';
import {basename} from 'node:path';
import {runtimeDir} from '@paperboatlab/ui/app-server';
import {listenControl} from './control.ts';
import {gateway} from './gateway.ts';
import {HubShare, peekHub} from './hub-share.ts';
import {PeopleStore} from './people.ts';
import {hubId, readHubs, writeHubs, type Open, type SharedHub} from './shared.ts';
import {takeBindings} from './station.ts';

const host = '127.0.0.1';
/** How long a hub that couldn't be shared waits for its next try. */
const retryMs = 30_000;

type Running = {
  entry: SharedHub;
  name: string;
  share?: HubShare;
  /** The gateway serves it. */
  served?: boolean;
  /** Who is in: what a host link is made in. */
  people?: PeopleStore;
  error?: string;
  retry?: NodeJS.Timeout;
};

/** A path as a shell takes it in a command. */
const quoted = (path: string) => (/^[\w./-]+$/.test(path) ? path : "'" + path.replaceAll("'", "'\\''") + "'");

const holds = (folder: string, id: string) =>
  peekHub(folder).then(
    hub => hub.id === id,
    () => false,
  );

export async function serve(terminal = false) {
  const home = process.env.PAPERBOAT_HOME!;
  // the unit says that it is the computer's service
  const runs = process.env.PAPERBOAT_SHARE_UNIT ? 'systemd' : 'terminal';
  delete process.env.PAPERBOAT_SHARE_UNIT;
  // what `paperboat share <hub folder>` takes from the shell it runs in is no setting of a service
  takeBindings(process.env);
  delete process.env.PAPERBOAT_SHARE_JULIX;
  delete process.env.PAPERBOAT_SHARE_CELLS;
  const hubs = new Map<string, Running>();
  let port = Number(process.env.PAPERBOAT_SHARE_PORT ?? 30470);
  let origin = '';
  let ending = false;
  // with no hub it waits this long for a share before it ends; the tests wait less
  const idleMs = Number(process.env.PAPERBOAT_SHARE_IDLE_MS ?? 60_000);
  let idle: NodeJS.Timeout | undefined;
  let shares = 0;

  // one change at a time
  let last: Promise<unknown> = Promise.resolve();
  const serial = <T>(change: () => Promise<T>) => {
    const done = last.then(change);
    last = done.catch(() => {});
    return done;
  };
  // the list's entries that can't be used, as they were read
  let unused: unknown[] = [];
  const save = () => {
    if (!terminal)
      writeHubs(
        home,
        [...hubs.values()].map(running => running.entry),
        unused,
      );
  };

  // One gateway serves every hub, so that the address, a link and the count of wrong codes are one for all of them. It is
  // made when the address is known, before anything can be asked of it.
  let gate: ReturnType<typeof gateway> | undefined;
  const front = http.createServer((req, res) => void gate!.emit('request', req, res));
  front.on('upgrade', (req, socket, head) => void gate!.emit('upgrade', req, socket, head));

  /** Whether a link's code is good for a hub of the list that isn't served yet: its people are in Paperboat's home. */
  const away = (code: string) =>
    [...hubs.values()].some(running => {
      try {
        return !running.served && !!PeopleStore.linkIn(home, running.entry.id, code);
      } catch {
        return false; // a file that can't be read knows no code
      }
    });

  /** Starts the wait again: a request, or a share that is over. */
  function rest() {
    clearTimeout(idle);
    if (!hubs.size && !shares && !ending) idle = setTimeout(() => void shutdown(0), idleMs);
  }

  /** Ends everything; a status other than 0 has the system start the service again. */
  async function shutdown(status: number) {
    if (ending) return;
    ending = true;
    control.close();
    front.close();
    front.closeAllConnections();
    gate?.emit('close'); // ends its timer, and what waits for an app
    await Promise.all(
      [...hubs.values()].map(running => {
        clearTimeout(running.retry);
        return running.share?.close();
      }),
    );
    process.exit(status);
  }

  async function start(running: Running) {
    const {entry} = running;
    const {id, name} = await peekHub(entry.folder);
    running.name = name;
    if (id !== entry.id) throw Error('Its folder holds another hub now.');
    let up = false;
    const share = new HubShare(entry.folder, {
      // who may run code is People's to say, and people come in by links
      runCode: true,
      codeRuns: false,
      developerCode: false,
      julix: true,
      port,
      // while it starts, open() says what is wrong
      fault: program => {
        if (!up) return;
        console.error('paperboat share: an app of ' + running.name + ' ended: ' + program);
        void shutdown(1);
      },
    });
    running.share = share;
    try {
      const opened = await share.open();
      gate!.add(opened.hub);
      opened.door?.open({live: opened.live, ...gate!.door(id)});
      running.served = true;
      running.people = opened.hub.people;
      delete running.error;
      up = true;
    } catch (error) {
      await share.close();
      delete running.share;
      throw error;
    }
  }

  function later(running: Running) {
    clearTimeout(running.retry);
    running.retry = setTimeout(() => void serial(() => attempt(running)), retryMs);
  }

  /** A hub of the list: one that can't be shared now says why, once, and is tried again. */
  async function attempt(running: Running) {
    if (ending || hubs.get(running.entry.id) !== running || running.served) return;
    try {
      await start(running);
    } catch (error) {
      const {message} = error as Error;
      if (message !== running.error) console.error('paperboat share: ' + running.name + " isn't shared: " + message);
      running.error = message;
      later(running);
    }
  }

  /** No longer shared: its apps end. */
  async function drop(running: Running) {
    clearTimeout(running.retry);
    hubs.delete(running.entry.id);
    gate?.remove(running.entry.id); // whoever is in is let go, and stays in People
    await running.share?.close();
  }

  const share = (folder: string, open: Open, path?: string) =>
    serial(async () => {
      // the apps started from now on look where the caller does; the ones that run are left alone
      if (path) process.env.PATH = path;
      const root = realpathSync(folder);
      const {id, name} = await peekHub(root);
      if (!hubId.test(id))
        throw Error(name + " can't be shared: its id isn't one the list of shared hubs holds (letters, digits, - and _, 64 at most).");
      const known = hubs.get(id);
      const elsewhere = known && known.entry.folder !== root ? known : undefined;
      if (elsewhere) {
        const {folder} = elsewhere.entry;
        if (await holds(folder, id))
          throw Error(
            elsewhere.name + ' is shared from ' + folder + ' already. End that share first: paperboat share --stop ' + quoted(folder),
          );
        await drop(elsewhere); // its folder was moved: this one takes its place
      }
      const running = (!elsewhere && known) || {entry: {id, folder: root, open, address: origin}, name};
      if (!running.served) {
        clearTimeout(running.retry);
        hubs.set(id, running);
        try {
          await start(running);
        } catch (error) {
          // one that was in the list stays and is tried again; a new one leaves nothing behind
          if (known) {
            save();
            later(running);
          } else hubs.delete(id);
          throw error;
        }
      }
      running.entry.open = open;
      save();
      return {id, name, address: running.entry.address};
    });

  const control = await listenControl(runtimeDir(), {
    status: () => {
      rest();
      return {
        version: 1,
        paperboat: process.env.PAPERBOAT_SHARE_VERSION ?? '',
        service: runs,
        hubs: [...hubs.values()].map(({entry, name, served, error}) => ({
          ...entry,
          name,
          running: !!served,
          ...(error ? {error} : {}),
        })),
      };
    },
    share: async (folder: string, open: Open, path?: string) => {
      shares++;
      clearTimeout(idle);
      try {
        return await share(folder, open, path);
      } finally {
        shares--;
        rest();
      }
    },
    hostLink: (id: string) => {
      const running = hubs.get(id);
      if (!running) return undefined;
      if (!running.served) throw Error(running.name + " isn't served yet.");
      const {code, until} = running.people!.hostLink();
      return {link: running.entry.address + '/join#' + code, until, people: running.people!.summary().people};
    },
    stop: (id?: string) =>
      serial(async () => {
        const picked = [...hubs.values()].filter(running => id === undefined || running.entry.id === id);
        if (id !== undefined && !picked.length) return undefined;
        for (const running of picked) await drop(running);
        save();
        return () => {
          if (!hubs.size) void shutdown(0);
        };
      }),
  });

  for (const signal of ['SIGTERM', 'SIGINT', 'SIGHUP'] as const) process.once(signal, () => void shutdown(0));

  await serial(async () => {
    front.listen(port, host);
    try {
      await once(front, 'listening');
    } catch (error) {
      // another share holds Paperboat's port
      if (process.env.PAPERBOAT_SHARE_PORT !== undefined || (error as NodeJS.ErrnoException).code !== 'EADDRINUSE') throw error;
      front.listen(0, host);
      await once(front, 'listening');
    }
    port = (front.address() as AddressInfo).port;
    origin = 'http://' + host + ':' + port;
    gate = gateway([], origin, {away});
    if (!terminal) {
      const list = readHubs(home);
      unused = list.unused;
      for (const row of unused) {
        const {folder, id} = (row ?? {}) as Record<string, unknown>;
        const which = [folder, id].find(word => typeof word === 'string' && word) ?? 'one without a folder or an id';
        console.error("paperboat share: shared/hubs.json has an entry that can't be used, left out: " + which);
      }
      for (const entry of list.hubs) hubs.set(entry.id, {entry: {...entry, address: origin}, name: basename(entry.folder)});
    }
    for (const running of hubs.values()) await attempt(running);
    if (hubs.size) save(); // the address they are served at now
    rest();
  }).catch(error => {
    console.error('paperboat share:', (error as Error).message);
    return shutdown(1);
  });
}
