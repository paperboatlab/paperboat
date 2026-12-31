// `paperboat share --serve`: every hub of shared/hubs.json (shared.ts) at the address Paperboat's Tailscale gives this
// computer (address.ts), and the command's socket (control.ts). The user's systemd runs it (paperboat-share.service), or a
// terminal does. One that `paperboat share` starts in its own terminal (`--terminal`) serves what it is asked to and
// leaves the list alone. It ends when it is told to stop the last hub it shares, after a minute with nothing to serve, and
// with a fault when an app's server or Tailscale ends: the system starts it again. What it writes to its log never has a
// code in it.
import {execFile} from 'node:child_process';
import {once} from 'node:events';
import {chmodSync, realpathSync, rmSync} from 'node:fs';
import type http from 'node:http';
import {BlockList} from 'node:net';
import {hostname, networkInterfaces} from 'node:os';
import {basename, join} from 'node:path';
import {setTimeout as delay} from 'node:timers/promises';
import {promisify} from 'node:util';
import {isLocalNetworkHost} from '@paperboat/client';
import {runtimeDir} from '@paperboatlab/ui/app-server';
import {Tailnet} from './address.ts';
import {listenControl} from './control.ts';
import {gateway} from './gateway.ts';
import {HubShare, peekHub} from './hub-share.ts';
import {hubName, newHub, NotMade} from './make.ts';
import {PeopleStore} from './people.ts';
import {appsLog, say} from './say.ts';
import {hubId, readHubs, writeHubs, type Open, type SharedHub} from './shared.ts';
import {takeBindings} from './station.ts';

/** How long a hub that couldn't be shared waits for its next try. */
const retryMs = 30_000;

type Running = {
  entry: SharedHub;
  name: string;
  share?: HubShare;
  /** The gateway that serves it, while one does. */
  served?: ReturnType<typeof gateway>;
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

/** From a network of this computer's: an address that only such a network has, or one in the subnet of one of its
 *  interfaces, as where a university or a company gives its computers public addresses. */
export function fromNearby(address: string, interfaces = networkInterfaces()) {
  if (isLocalNetworkHost(address)) return true;
  const subnets = new BlockList();
  for (const {family, cidr} of Object.values(interfaces).flatMap(list => list ?? [])) {
    const [own, bits] = cidr?.split('/') ?? [];
    // a prefix of 0 would be the whole internet
    if (family === 'IPv4' && Number(bits) > 0) subnets.addSubnet(own, Number(bits));
  }
  return subnets.check(address);
}

/** The name this computer answers to on its network. avahi says which one it publishes, which is not the host name's
 *  where none is set (`linux.local`) or another computer has it already (`name-2.local`). With no avahi to ask, the host
 *  name's. */
async function localName() {
  const call = ['--system', '--timeout=5', 'call', 'org.freedesktop.Avahi', '/', 'org.freedesktop.Avahi.Server', 'GetHostNameFqdn'];
  const published = await promisify(execFile)('busctl', call).then(
    ({stdout}) => /^s "([^"]+\.local)"/.exec(stdout)?.[1],
    () => undefined,
  );
  return (published ?? hostname().split('.')[0] + '.local').toLowerCase();
}

export async function serve(terminal = false) {
  const home = process.env.PAPERBOAT_HOME!;
  // the unit says that it is the computer's service
  const runs = process.env.PAPERBOAT_SHARE_UNIT ? 'systemd' : 'terminal';
  delete process.env.PAPERBOAT_SHARE_UNIT;
  // once a start, in its log; a service of a terminal has it from the command that started it
  if (!terminal && process.geteuid?.() === 0)
    say.error(
      'paperboat share: running as root: a guest who may run code works with the rights of root on this computer. To share with fewer rights, share as an ordinary user.',
    );
  // what `paperboat share <hub folder>` takes from the shell it runs in is no setting of a service
  takeBindings(process.env);
  delete process.env.PAPERBOAT_SHARE_JULIX;
  delete process.env.PAPERBOAT_SHARE_CELLS;
  const hubs = new Map<string, Running>();
  let ending = false;
  // with no hub it waits this long for a share before it ends; the tests wait less
  const idleMs = Number(process.env.PAPERBOAT_SHARE_IDLE_MS ?? 60_000);
  let idle: NodeJS.Timeout | undefined;
  // how long an address that was asked for stays without a hub: the command asks twice a second while it waits for one
  const askedMs = Number(process.env.PAPERBOAT_SHARE_ASKED_MS ?? 5000);
  const asking = new Map<Open, NodeJS.Timeout>();
  // the requests that are being worked on: it doesn't end under them
  let busy = 0;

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

  const runtime = runtimeDir();
  const tailnet = new Tailnet(home, runtime, () => {
    say.error('paperboat share: Tailscale ended');
    void shutdown(1);
  });
  const socketOf = (open: Open) => join(runtime, 'serve-' + open + '.sock');

  /** Whether a link's code is good for a hub of the list that isn't served yet: its people are in Paperboat's home. */
  const away = (open: Open) => (code: string) =>
    [...hubs.values()].some(running => {
      try {
        return running.entry.open === open && !running.served && !!PeopleStore.linkIn(home, running.entry.id, code);
      } catch {
        return false; // a file that can't be read knows no code
      }
    });

  // One gateway serves every hub open to the same people: Funnel reaches the gateway of the hubs that are open to anyone,
  // and no other.
  type Front = {gate: ReturnType<typeof gateway>; listener: http.Server; address: string};
  const fronts = new Map<Open, Front>();
  /** What the gateway of `open` asks about a hub it doesn't serve: whether it is on the list, to be served there. */
  const unserved = (open: Open) => (id: string) => {
    const running = hubs.get(id);
    if (ending || !running || running.served || running.entry.open !== open) return undefined;
    return running.error ? 'failed' : 'starting';
  };

  // A hub that is stopped, or goes with the service, signs nobody out. One that is shared another way is not reached here,
  // and whoever asks for it hears no.
  const kept = (open: Open) => (id: string, hash: string) => {
    const running = hubs.get(id);
    if (running && running.entry.open !== open) return false;
    try {
      return PeopleStore.keeps(home, id, hash);
    } catch {
      return false; // a file that can't be read knows nobody
    }
  };

  const gatewayAt = (open: Open, address: string) =>
    gateway([], address, {away: away(open), unserved: unserved(open), kept: kept(open), make: (name, maker) => make(open, name, maker)});

  /** A gateway at `address`, on the socket of its own that Tailscale hands on to. */
  async function listening(open: Open, address: string): Promise<Front> {
    const gate = gatewayAt(open, address);
    const listener = gate.proxied();
    // the name the browser asked for: for a socket, Tailscale puts `localhost` in Host
    for (const event of ['request', 'upgrade'])
      listener.prependListener(event, (req: http.IncomingMessage) => {
        req.headers.host = req.headers['x-forwarded-host'] as string | undefined;
      });
    // a socket of its own, for what Tailscale hands on: who speaks there is from away, and signs in
    rmSync(socketOf(open), {force: true});
    listener.listen(socketOf(open));
    await once(listener, 'listening');
    chmodSync(socketOf(open), 0o600);
    const front = {gate, listener, address};
    fronts.set(open, front);
    return front;
  }

  const nearbyPort = () => Number(process.env.PAPERBOAT_SHARE_PORT ?? 30470);
  const nearbyAddress = async () => 'http://' + (await localName()) + ':' + nearbyPort();

  /** For this network only: served by this computer itself, under its name on the network, over plain http. */
  async function nearby(): Promise<Front> {
    const port = nearbyPort(),
      address = await nearbyAddress();
    await renamed('network', address);
    const made = fronts.get('network');
    if (made) return made;
    const gate = gatewayAt('network', address);
    // from this network alone: a port that a router forwards brings nobody in from outside
    gate.on('connection', socket => {
      if (!fromNearby(socket.remoteAddress ?? '')) socket.destroy();
    });
    gate.listen(port, '0.0.0.0');
    await once(gate, 'listening').catch((error: NodeJS.ErrnoException) => {
      gate.emit('close');
      throw error.code === 'EADDRINUSE' ? Error('Port ' + port + ' is in use on this computer.') : error;
    });
    const next = {gate, listener: gate, address};
    fronts.set('network', next);
    return next;
  }

  /**
   * Where hubs open to `open` are served. It fails, saying why, while the address isn't there. `last`: the address a hub
   * was served at before the service started again, which is listened at before Tailscale hands anything on there.
   */
  async function front(open: Open, name: string, last?: string): Promise<Front> {
    // never through Tailscale: that is more people than were asked for
    if (open === 'network') return nearby();
    // what a page asks meanwhile waits (gateway.ts): a socket that isn't there yet would be a 502, which ends what it
    // listens on
    if (last && !fronts.has(open)) await listening(open, last);
    let step = await tailnet.step(open, name, socketOf(open));
    for (const late = Date.now() + 30_000; step.state === 'starting' && !ending && Date.now() < late; ) {
      await delay(200);
      step = await tailnet.step(open, name, socketOf(open));
    }
    if (step.state !== 'ready')
      throw Error(
        step.state === 'starting'
          ? 'Paperboat’s Tailscale isn’t ready yet.'
          : 'Tailscale waits for you: run `paperboat share` to see what it asks.',
      );
    await renamed(open, step.address);
    return fronts.get(open) ?? listening(open, step.address);
  }

  /** A front's listener and its socket go. */
  function shut(open: Open, {gate, listener}: Front) {
    listener.close();
    listener.closeAllConnections();
    gate.emit('close'); // ends its timer, and what waits for an app
    rmSync(socketOf(open), {force: true});
  }

  /** Taken out where it is served: whoever is in is let go, and stays in People, and its apps end. */
  async function unserve(running: Running) {
    running.served?.remove(running.entry.id);
    delete running.served;
    delete running.people;
    await running.share?.close();
    delete running.share;
  }

  /**
   * The node may go by another name than when `open`'s front was made: renamed, or signed in to another network. The front
   * answers to the old one, as do the links of its hubs, so it goes, and they are served anew.
   */
  async function renamed(open: Open, address: string) {
    const old = fronts.get(open);
    if (!old || old.address === address) return;
    fronts.delete(open);
    for (const running of hubs.values())
      if (running.served === old.gate) {
        await unserve(running);
        void serial(() => attempt(running));
      }
    shut(open, old);
  }

  /** With no hub open to `open`, nothing is handed on for it, and no port of this computer stays open. */
  async function unwanted(open: Open) {
    if ([...hubs.values()].some(running => running.entry.open === open)) return;
    if (open !== 'network') return tailnet.off(open);
    const made = fronts.get(open);
    if (!made) return;
    fronts.delete(open);
    shut(open, made);
  }

  /** Starts the wait again: a request, or a share that is over. */
  function rest() {
    clearTimeout(idle);
    if (!hubs.size && !busy && !ending) idle = setTimeout(() => void shutdown(0), idleMs);
  }

  async function held<T>(work: () => Promise<T>) {
    busy++;
    clearTimeout(idle);
    try {
      return await work();
    } finally {
      busy--;
      rest();
    }
  }

  /** Ends everything; a status other than 0 has the system start the service again. */
  async function shutdown(status: number) {
    if (ending) return;
    ending = true;
    control.close();
    // what is being changed is done first: a hub that is being made is made, or taken back, never left half
    await last;
    // the address first: from then on a page reaches nothing, and asks again, where a socket that is gone would be a 502
    await tailnet.close();
    for (const [open, front] of fronts) shut(open, front);
    await Promise.all([
      ...[...hubs.values()].map(running => {
        clearTimeout(running.retry);
        return running.share?.close();
      }),
    ]);
    process.exit(status);
  }

  async function start(running: Running) {
    const {entry} = running;
    const {id, name} = await peekHub(entry.folder);
    running.name = name;
    if (id !== entry.id) throw Error('Its folder holds another hub now.');
    const {gate, address} = await front(entry.open, name, entry.address || undefined);
    let up = false;
    const share = new HubShare(entry.folder, {
      // who may run code is People's to say, and people come in by links
      runCode: true,
      codeRuns: false,
      developerCode: false,
      julix: true,
      // no TCP listener of the service's own to keep the apps off
      port: 0,
      // while it starts, open() says what is wrong
      fault: program => {
        if (!up) return;
        say.error('paperboat share: an app of ' + running.name + ' ended: ' + program);
        if (appsLog) say.error('What the apps printed is in ' + appsLog);
        void shutdown(1);
      },
    });
    running.share = share;
    try {
      const opened = await share.open();
      gate.add(opened.hub);
      opened.door?.open({live: opened.live, ...gate.door(id)});
      running.served = gate;
      running.entry.address = address;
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
      save(); // the address it is served at now
    } catch (error) {
      const {message} = error as Error;
      if (message !== running.error) say.error('paperboat share: ' + running.name + " isn't shared: " + message);
      running.error = message;
      later(running);
    }
  }

  /** No longer shared: its apps end. */
  async function drop(running: Running) {
    const {id, open} = running.entry;
    clearTimeout(running.retry);
    hubs.delete(id);
    await unserve(running);
    await unwanted(open);
  }

  /** Run one at a time (`serial`). */
  async function shareNow(folder: string, open: Open, path?: string) {
    // the apps started from now on look where the caller does; the ones that run are left alone
    if (path) process.env.PATH = path;
    const root = realpathSync(folder);
    const {id, name} = await peekHub(root);
    if (!hubId.test(id))
      throw Error(name + " can't be shared: its id isn't one the list of shared hubs holds (letters, digits, - and _, 64 at most).");
    const known = hubs.get(id);
    const worked = !!known?.served;
    const elsewhere = known && known.entry.folder !== root ? known : undefined;
    if (elsewhere) {
      const {folder} = elsewhere.entry;
      if (await holds(folder, id))
        throw Error(
          elsewhere.name + ' is shared from ' + folder + ' already. End that share first: paperboat share --stop ' + quoted(folder),
        );
      await drop(elsewhere); // its folder was moved: this one takes its place
    }
    let running: Running = (!elsewhere && known) || {entry: {id, folder: root, open, address: ''}, name};
    // the address for the others is had first: a hub that is served is not taken down for one that can't be
    if (running.served && running.entry.open !== open)
      await front(open, name).catch(async error => {
        await unwanted(open);
        throw error;
      });
    // open to others than before: taken out where it is served, and served anew
    if (running.entry.open !== open) {
      await drop(running);
      running = {entry: {...running.entry, open, address: ''}, name};
    }
    if (!running.served) {
      clearTimeout(running.retry);
      hubs.set(id, running);
      // a hub that is the only one shared stays at its address, whoever it is now open to
      // the network's address is this computer's own, and takes no part in that
      const was =
        known && ![known.entry.open, open].includes('network') && known.entry.open !== open && hubs.size === 1
          ? known.entry.open
          : undefined;
      try {
        if (was) {
          await tailnet.trade(was, open);
          save(); // who it is open to and on which port go together, should the service end here
        }
        await start(running);
      } catch (error) {
        // one that was in the list stays, open to whom it was before; a new one leaves nothing behind
        if (known) {
          running.entry.open = known.entry.open;
          if (was) await tailnet.trade(was, open);
          save();
          // one that was served is served again before the command hears of it; any other is tried again as it was
          if (worked) await attempt(running);
          else later(running);
        } else hubs.delete(id);
        await unwanted(open); // nothing came of it, so what was switched on for it goes off
        throw error;
      }
    }
    save();
    return {id, name, address: running.entry.address};
  }

  /**
   * A new hub for the host of one that is open to `open`, shared the same way, with `maker` its host. What fails leaves no
   * hub behind: not in the list of shared hubs, not in the list of hubs, and no folder that nothing else was written into.
   */
  const make = (open: Open, typed: string, maker: string) =>
    held(() =>
      serial(async () => {
        // one that had not begun is not begun: what is under way is made or taken back before the service ends
        if (ending) throw new NotMade(409, 'The share on the server is ending just now. Try again in a moment.');
        const {folder, takeBack} = await newHub(hubName(typed));
        try {
          const {id, name, address} = await shareNow(folder, open);
          const people = hubs.get(id)!.people!;
          people.makeHost(maker);
          return {id, name, url: address + '/h/' + id + '/', code: people.hostLink(60_000).code};
        } catch (error) {
          const running = [...hubs.values()].find(one => one.entry.folder === folder);
          if (running) {
            await drop(running);
            save();
          }
          await takeBack();
          throw error;
        }
      }),
    );

  const control = await listenControl(runtime, {
    status: () => {
      rest();
      return {
        version: 1,
        paperboat: process.env.PAPERBOAT_SHARE_VERSION ?? '',
        service: runs,
        hubs: [...hubs.values()].map(({entry, name, served, error}) => {
          const here = served?.present(entry.id);
          return {...entry, name, running: !!served, ...(here ? {here} : {}), ...(error ? {error} : {})};
        }),
      };
    },
    share: (folder: string, open: Open, path?: string) => held(() => serial(() => shareNow(folder, open, path))),
    address: async (open: Open, name: string) => {
      // this computer's own name is the network's address: nothing is set up for it, or waited for
      if (open === 'network') return {state: 'ready', address: await nearbyAddress()};
      clearTimeout(asking.get(open));
      try {
        // someone is at the terminal, on the way to a share
        const step = await held(() => tailnet.step(open, name, socketOf(open)));
        if (step.state === 'ready') {
          const made = fronts.get(open);
          if (made && made.address !== step.address) await serial(() => renamed(open, step.address));
          // a hub that waited for the address is tried at once
          for (const running of hubs.values())
            if (running.entry.open === open && !running.served && running.error) {
              clearTimeout(running.retry);
              delete running.error;
              void serial(() => attempt(running));
            }
        }
        return step;
      } finally {
        // one who stopped waiting asks no more, and what was set up for no hub goes off: the yes too, if it comes later
        clearTimeout(asking.get(open));
        asking.set(
          open,
          setTimeout(() => void serial(() => unwanted(open)), askedMs),
        );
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
    if (!terminal) {
      const list = readHubs(home);
      unused = list.unused;
      for (const row of unused) {
        const {folder, id} = (row ?? {}) as Record<string, unknown>;
        const which = [folder, id].find(word => typeof word === 'string' && word) ?? 'one without a folder or an id';
        say.error("paperboat share: shared/hubs.json has an entry that can't be used, left out: " + which);
      }
      for (const entry of list.hubs) hubs.set(entry.id, {entry, name: basename(entry.folder)});
    }
    for (const running of hubs.values()) await attempt(running);
    if (hubs.size) save(); // the address they are served at now
    rest();
  }).catch(error => {
    say.error('paperboat share:', (error as Error).message);
    return shutdown(1);
  });
}
