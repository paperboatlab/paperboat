import {existsSync} from 'node:fs';
import {join} from 'node:path';
import {pathToFileURL} from 'node:url';
import {mount, type Mounted} from './mounted.ts';

export type Articula = Mounted;

// Articula shares a hub through the module its install brings, with the grant Julix gets: the one permission to run
// code, and the share's own folder. Undefined: the installed Articula has no such module.
export async function startArticula(
  apps: string,
  root: string,
  hub: string,
  execute: boolean,
  home: string,
): Promise<Articula | undefined> {
  const file = join(apps, 'articula/share/gateway.mjs');
  if (!existsSync(file)) return;
  const articula = await import(pathToFileURL(file).href);
  return (await mount('Articula', articula.mountShared, root, hub, {execute, home})).mounted;
}
