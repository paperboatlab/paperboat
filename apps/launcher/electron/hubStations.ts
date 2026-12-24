// The `.pst` station files of a hub, as the Stations page renames and deletes them, with the kit's one trash and move
// (@paperboatlab/ui/trash-server): a deleted station is in the hub's trash, the one Malachite lists and restores from.

import {lstatSync} from 'node:fs';
import {basename, join} from 'node:path';
import {HUB_META_DIR, type DiscoveredPstStation} from '@paperboat/client';
import {FolderTrash} from '@paperboatlab/ui/trash-server';

/** `relPath` as a `.pst` file inside the hub: never out of it, nor in a folder no list shows. */
function stationPath(relPath: string): string {
  const rel = relPath.replace(/\\/g, '/').replace(/^\/+/, '');
  if (rel.includes('\0') || !rel.toLowerCase().endsWith('.pst')) throw new Error('A station is a .pst file inside the hub');
  if (rel.split('/').some(p => !p || p.startsWith('.') || p === 'node_modules'))
    throw new Error('A station stays inside the hub, and out of its hidden folders');
  return rel;
}

/** The station file at `relPath`; a link or a folder of that name is none. */
function stationFile(hubRoot: string, relPath: string): string {
  const rel = stationPath(relPath);
  if (!lstatSync(join(hubRoot, rel), {throwIfNoEntry: false})?.isFile()) throw new Error(`There is no station file ${rel} in the hub now`);
  return rel;
}

const trashOf = (hubRoot: string) => new FolderTrash({root: hubRoot, dir: join(hubRoot, HUB_META_DIR, 'trash'), actor: 'Paperboat'});

/** Moves a station to the hub's trash. `hubRoot`: the hub's real folder. */
export function trashHubStation(hubRoot: string, relPath: string): void {
  trashOf(hubRoot).put(stationFile(hubRoot, relPath));
}

/** Renames or moves a station inside the hub, never over anything that is there, a link to nowhere too. */
export function renameHubStation(hubRoot: string, oldRelPath: string, newRelPath: string): DiscoveredPstStation {
  const to = stationPath(newRelPath);
  trashOf(hubRoot).move(stationFile(hubRoot, oldRelPath), to);
  const path = join(hubRoot, to);
  const st = lstatSync(path);
  return {name: basename(to).slice(0, -4), relPath: to, path, size: st.size, modifiedAt: st.mtime.toISOString()};
}
