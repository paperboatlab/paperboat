// An app that brings its own server for a shared hub (Julix, Articula): this process loads its module, says who is
// signed in, and the gateway forwards to it with a token of its own.
import {randomBytes} from 'node:crypto';
import type {IncomingMessage} from 'node:http';
import {say} from './say.ts';

type Person = {
  session: string;
  actor: string;
  name: string;
  color: number;
  role: 'host' | 'guest';
  /** `edit`: read and write everything in the hub. `run`: that, and run code. */
  may: 'edit' | 'run';
};
type Lookup = (session: string) => Person | undefined;
export type Mounted = {
  port: number;
  token: string;
  /** Its server decides by each person's right. One that doesn't has what `grant` says for everybody. */
  rights: boolean;
  bind: (lookup: Lookup) => void;
  close: () => void;
};
// What the host lets people do there. `home` is the share's own folder: what guests run is kept there, not among the
// host's runs. `leave`: the file types whose live text is another app's.
export type Grant = {execute: boolean; home: string; leave?: string[]};
export type MountShared<Backend> = (
  root: string,
  grant: Grant,
  authenticate: (req: IncomingMessage) => Person | undefined,
) => Promise<Backend>;

export async function mount<Backend extends {port: number; close(): void}>(
  app: string,
  mountShared: MountShared<Backend>,
  root: string,
  hub: string,
  grant: Grant,
) {
  const token = randomBytes(32).toString('hex');
  let lookup: Lookup | undefined;
  const backend = await mountShared(root, grant, req => {
    const id = req.headers['x-paperboat-session-id'];
    if (typeof id === 'string' && req.headers['x-paperboat-gateway'] === token && req.headers['x-paperboat-hub-id'] === hub)
      return lookup?.(id);
  });
  let closed = false;
  const mounted: Mounted = {
    port: backend.port,
    token,
    rights: false,
    bind: fn => {
      lookup = fn;
    },
    // whatever the module does on the way out, the share goes on to stop its other apps
    close() {
      lookup = undefined;
      if (closed) return;
      closed = true;
      try {
        backend.close();
      } catch (error) {
        say.error('paperboat share: ' + app + ' did not close:', (error as Error).message);
      }
    },
  };
  // a slow start is not a failed one; one that does fail is not left running
  const response = await fetch('http://127.0.0.1:' + backend.port + '/access', {
    redirect: 'manual',
    signal: AbortSignal.timeout(60_000),
  }).catch(error => {
    mounted.close();
    throw error;
  });
  await response.body?.cancel();
  mounted.rights = response.headers.get('x-paperboat-rights') === '1';
  if (response.status !== 401) {
    mounted.close();
    throw Error('Installed ' + app + ' must require shared hub sign-in.');
  }
  return {backend, mounted};
}
