import {join} from 'node:path';
import {pathToFileURL} from 'node:url';
import {mount, type Mounted} from './mounted.ts';

export type Julix = Mounted & {scripts: () => string[]};

// A share gives the whole hub. Running code is the host's choice for this launch alone (`paperboat share --run-code`),
// never a hub file's or the browser's. `home` is the share's own folder: what guests run is kept there, not among the
// host's runs. Undefined: the installed Julix is one that still takes a list of scripts.
export async function startJulix(apps: string, root: string, hub: string, execute: boolean, home: string): Promise<Julix | undefined> {
  const julix = await import(pathToFileURL(join(apps, 'julix/server/gateway.ts')).href);
  if (!julix.sharesTheHub) return;
  const {backend, mounted} = await mount<{port: number; scripts: () => string[]; close(): void}>('Julix', julix.mountShared, root, hub, {
    execute,
    home,
  });
  return {...mounted, scripts: backend.scripts};
}
