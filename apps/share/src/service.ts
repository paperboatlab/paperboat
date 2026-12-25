// `paperboat share --serve`: every hub of shared/hubs.json (shared.ts) on one loopback listener, and the command's socket
// (control.ts). The user's systemd runs it (paperboat-share.service), or the terminal that asked. It ends when it is told
// to stop the last hub it shares, and with a fault when an app's server ends: the system starts it again. What it writes
// to its log never has a code in it.
import {once} from 'node:events';
import {realpathSync} from 'node:fs';
import http from 'node:http';
import type {AddressInfo} from 'node:net';
import {basename} from 'node:path';
import {runtimeDir} from '@paperboatlab/ui/app-server';
import {listenControl} from './control.ts';
import {gateway} from './gateway.ts';
import {HubShare, peekHub} from './hub-share.ts';
import {readHubs, writeHubs, type Open, type SharedHub} from './shared.ts';
import {takeBindings} from './station.ts';

const host = '127.0.0.1';
/** How long a hub that couldn't be shared waits for its next try. */
const retryMs = 30_000;

type Running = {
  entry: SharedHub;
  name: string;
  share?: HubShare;
  server?: ReturnType<typeof gateway>;
  code?: string;
  codeFile?: string;
  error?: string;
  retry?: NodeJS.Timeout;
};

export async function serve() {
  const home = process.env.PAPERBOAT_HOME!;
  // what `paperboat share <hub folder>` takes from the shell it runs in is no setting of a service
  takeBindings(process.env);
  delete process.env.PAPERBOAT_SHARE_JULIX;
  delete process.env.PAPERBOAT_SHARE_CELLS;
  const hubs = new Map<string, Running>();
  let port = Number(process.env.PAPERBOAT_SHARE_PORT ?? 30470);
  let origin = '';
  let ending = false;

  // one change at a time
  let last: Promise<unknown> = Promise.resolve();
  const serial = <T>(change: () => Promise<T>) => {
    const done = last.then(change);
    last = done.catch(() => {});
    return done;
  };
  const save = () =>
    writeHubs(
      home,
      [...hubs.values()].map(running => running.entry),
    );

  const at = (url = '') => hubs.get(/^\/h\/([A-Za-z0-9_-]+)(?=[/?]|$)/.exec(url)?.[1] ?? '')?.server;
  const front = http.createServer((req, res) => {
    const server = at(req.url);
    if (server) server.emit('request', req, res);
    else res.writeHead(403).end();
  });
  front.on('upgrade', (req, socket, head) => {
    const server = at(req.url);
    if (server) server.emit('upgrade', req, socket, head);
    else socket.destroy();
  });

  /** Ends everything; a status other than 0 has the system start the service again. */
  async function shutdown(status: number) {
    if (ending) return;
    ending = true;
    control.close();
    front.close();
    front.closeAllConnections();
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
      runCode: false,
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
      running.server = gateway([opened.hub], origin);
      opened.door?.open({live: opened.live, ...running.server.door(id)});
      running.code = opened.code;
      running.codeFile = opened.codeFile;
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
    if (ending || hubs.get(running.entry.id) !== running || running.server) return;
    try {
      await start(running);
    } catch (error) {
      const {message} = error as Error;
      if (message !== running.error) console.error('paperboat share: ' + running.name + " isn't shared: " + message);
      running.error = message;
      later(running);
    }
  }

  const control = await listenControl(runtimeDir(), {
    status: () => ({
      version: 1,
      paperboat: process.env.PAPERBOAT_SHARE_VERSION ?? '',
      hubs: [...hubs.values()].map(({entry, name, server, error}) => ({
        ...entry,
        name,
        running: !!server,
        ...(error ? {error} : {}),
      })),
    }),
    share: (folder: string, open: Open) =>
      serial(async () => {
        const root = realpathSync(folder);
        const {id, name} = await peekHub(root);
        const known = hubs.get(id);
        if (known && known.entry.folder !== root) throw Error(known.name + ' is shared from ' + known.entry.folder + ' already.');
        const running = known ?? {entry: {id, folder: root, open, address: origin}, name};
        if (!running.server) {
          clearTimeout(running.retry);
          hubs.set(id, running);
          try {
            await start(running);
          } catch (error) {
            // one that was not in the list leaves nothing behind
            if (known) later(running);
            else hubs.delete(id);
            throw error;
          }
        }
        running.entry.open = open;
        save();
        return {id, name, address: running.entry.address, code: running.code, codeFile: running.codeFile};
      }),
    stop: (id?: string) =>
      serial(async () => {
        const picked = [...hubs.values()].filter(running => id === undefined || running.entry.id === id);
        if (id !== undefined && !picked.length) return undefined;
        for (const running of picked) {
          clearTimeout(running.retry);
          hubs.delete(running.entry.id);
          running.server?.emit('close'); // ends the gateway's own timer
          await running.share?.close();
        }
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
    for (const entry of readHubs(home)) hubs.set(entry.id, {entry: {...entry, address: origin}, name: basename(entry.folder)});
    for (const running of hubs.values()) await attempt(running);
    if (hubs.size) save(); // the address they are served at now
  }).catch(error => {
    console.error('paperboat share:', (error as Error).message);
    return shutdown(1);
  });
}
