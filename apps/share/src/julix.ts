import {randomBytes} from 'node:crypto';
import type {IncomingMessage} from 'node:http';
import {join} from 'node:path';
import {pathToFileURL} from 'node:url';

type Person = {session: string; actor: string; name: string; color: number};
type Lookup = (session: string) => Person | undefined;
export type Julix = {scripts: () => string[]; port: number; token: string; bind: (lookup: Lookup) => void; close: () => void};

// A share gives the whole hub. Running code is the host's choice for this launch alone (`paperboat share --run-code`),
// never a hub file's or the browser's. `home` is the share's own folder: what guests run is kept there, not among the
// host's runs. Undefined: the installed Julix is one that still takes a list of scripts.
export async function startJulix(apps: string, root: string, hub: string, execute: boolean, home: string): Promise<Julix | undefined> {
  const julix = await import(pathToFileURL(join(apps, 'julix/server/gateway.ts')).href);
  if (!julix.sharesTheHub) return;
  const token = randomBytes(32).toString('hex');
  let lookup: Lookup | undefined;
  const backend = await julix.mountShared(root, {execute, home}, (req: IncomingMessage) => {
    const id = req.headers['x-paperboat-session-id'];
    if (typeof id === 'string' && req.headers['x-paperboat-gateway'] === token && req.headers['x-paperboat-hub-id'] === hub)
      return lookup?.(id);
  });
  const response = await fetch('http://127.0.0.1:' + backend.port + '/access', {
    redirect: 'manual',
    signal: AbortSignal.timeout(1000),
  });
  await response.body?.cancel();
  if (response.status !== 401) {
    backend.close();
    throw Error('Installed Julix must require shared hub sign-in.');
  }
  return {
    scripts: backend.scripts,
    port: backend.port,
    token,
    bind: fn => {
      lookup = fn;
    },
    close() {
      lookup = undefined;
      backend.close();
    },
  };
}
