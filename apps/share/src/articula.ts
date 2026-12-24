import {existsSync} from 'node:fs';
import {join} from 'node:path';
import {pathToFileURL} from 'node:url';
import {mount, type Mounted} from './mounted.ts';

export type Articula = Mounted;

const module = (apps: string) => join(apps, 'articula/share/gateway.mjs');

// Articula shares a hub through the module its install brings.
export const articulaShares = (apps: string) => existsSync(module(apps));

// It gets the grant Julix gets: the one permission to run code, and the share's own folder.
export async function startArticula(apps: string, root: string, hub: string, execute: boolean, home: string): Promise<Articula> {
  const articula = await import(pathToFileURL(module(apps)).href);
  return (await mount('Articula', articula.mountShared, root, hub, {execute, home})).mounted;
}
