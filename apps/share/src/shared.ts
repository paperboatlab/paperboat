// What the share service serves: <Paperboat's home>/shared/hubs.json, folders 0700 and files 0600, each written beside
// and renamed, never through a link. The service the computer starts writes it, and so does `share --serve`; what a terminal
// serves is not in it. The command line takes hubs out of it where neither runs.
import {existsSync, mkdirSync} from 'node:fs';
import {join} from 'node:path';
import {readWithin, writeWhole} from '@paperboatlab/ui/write-server';

export const opens = ['anywhere', 'tailscale', 'network'] as const;
export type Open = (typeof opens)[number];
/** `address`: where the hub's page is served from, without a path. */
export type SharedHub = {id: string; folder: string; open: Open; address: string};

const file = (home: string) => join(home, 'shared', 'hubs.json');

/** What the list can hold as a hub's id. */
export const hubId = /^[A-Za-z0-9_-]{1,64}$/;

function usable(row: unknown): SharedHub | undefined {
  const {id, folder, open, address} = (row ?? {}) as Record<string, unknown>;
  if (
    typeof id !== 'string' ||
    !hubId.test(id) ||
    typeof folder !== 'string' ||
    !folder ||
    !opens.includes(open as Open) ||
    typeof address !== 'string'
  )
    return undefined;
  return {id, folder, open: open as Open, address};
}

/** The hubs of the list. An entry that can't be used is left out of them and handed back as it is, for `writeHubs`. */
export function readHubs(home: string): {hubs: SharedHub[]; unused: unknown[]} {
  const hubs: SharedHub[] = [],
    unused: unknown[] = [];
  if (!existsSync(file(home))) return {hubs, unused};
  const read = JSON.parse(readWithin(join(home, 'shared'), file(home)).toString()) as {version?: unknown; hubs?: unknown};
  if (read.version !== 1 || !Array.isArray(read.hubs)) throw Error('shared/hubs.json is not a list of shared hubs');
  for (const row of read.hubs as unknown[]) {
    const entry = usable(row);
    if (entry && !hubs.some(hub => hub.id === entry.id)) hubs.push(entry);
    else unused.push(row);
  }
  return {hubs, unused};
}

export function writeHubs(home: string, hubs: readonly SharedHub[], unused: readonly unknown[] = []) {
  mkdirSync(join(home, 'shared'), {recursive: true, mode: 0o700});
  writeWhole(file(home), JSON.stringify({version: 1, hubs: [...hubs, ...unused]}, null, 2) + '\n', {
    mode: 0o600,
    within: join(home, 'shared'),
  });
}
