import {join} from 'node:path';
import {pathToFileURL} from 'node:url';
import {mount, type Grant, type Mounted, type MountShared} from './mounted.ts';

export type Julix = Mounted & {scripts: () => string[]};
type Module = {mountShared: MountShared<{port: number; scripts: () => string[]; close(): void}>; leaves?: boolean};

// Undefined: the installed Julix is one that still takes a list of scripts. Its `leaves` says that it keeps no live copy
// of the file types it is told to leave to another app.
export async function installedJulix(apps: string): Promise<Module | undefined> {
  const julix = await import(pathToFileURL(join(apps, 'julix/server/gateway.ts')).href);
  if (julix.sharesTheHub) return julix;
}

// A share gives the whole hub. Running code is the host's choice for this launch alone (`paperboat share --run-code`),
// never a hub file's or the browser's.
export async function startJulix(julix: Module, root: string, hub: string, grant: Grant): Promise<Julix> {
  const {backend, mounted} = await mount('Julix', julix.mountShared, root, hub, grant);
  return {...mounted, scripts: backend.scripts};
}
