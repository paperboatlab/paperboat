import {randomBytes} from 'node:crypto';
import type {IncomingMessage} from 'node:http';
import {join} from 'node:path';
import {pathToFileURL} from 'node:url';

type Person = {session: string; actor: string; name: string; color: number};
type Lookup = (session: string) => Person | undefined;
export type Julix = {files: string[]; port: number; token: string; bind: (lookup: Lookup) => void; close: () => void};

// A grant is supplied by the host for this launch only, never by a hub file or the browser.
// Execution gives every participant access to the entire Julia workspace, beyond the edit list.
export function grantFor(raw: string | undefined, root: string, hub: string) {
  if (raw === undefined) return;
  const grant = JSON.parse(raw);
  if (
    !grant ||
    grant.root !== root ||
    grant.hub !== hub ||
    Object.keys(grant).some(k => !['root', 'hub', 'files', 'execute'].includes(k)) ||
    !Array.isArray(grant.files) ||
    !grant.files.length ||
    grant.files.some((f: unknown) => typeof f !== 'string' || !f) ||
    (grant.execute !== undefined && grant.execute !== 'full-workspace')
  )
    throw Error('Expected an explicit Julix grant for this hub.');
  return {files: grant.files as string[], execute: grant.execute === 'full-workspace'};
}

export async function startJulix(apps: string, root: string, hub: string, grant: NonNullable<ReturnType<typeof grantFor>>): Promise<Julix> {
  const {mountShared} = await import(pathToFileURL(join(apps, 'julix/server/gateway.ts')).href);
  const token = randomBytes(32).toString('hex');
  let lookup: Lookup | undefined;
  const backend = await mountShared(root, grant, (req: IncomingMessage) => {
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
    files: grant.files,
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
