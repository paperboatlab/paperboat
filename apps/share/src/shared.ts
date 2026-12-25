// What the share service serves: <Paperboat's home>/shared/hubs.json, folders 0700 and files 0600, each written beside
// and renamed, never through a link. The service writes it; the command line does only while no service runs.
import {existsSync, mkdirSync} from 'node:fs';
import {join} from 'node:path';
import {readWithin, writeWhole} from '@paperboatlab/ui/write-server';

export const opens = ['anywhere', 'tailscale', 'network'] as const;
export type Open = (typeof opens)[number];
/** `address`: where the hub's page is served from, without a path. */
export type SharedHub = {id: string; folder: string; open: Open; address: string};

const file = (home: string) => join(home, 'shared', 'hubs.json');

function hub(row: unknown): SharedHub {
  const {id, folder, open, address} = (row ?? {}) as Record<string, unknown>;
  if (
    typeof id !== 'string' ||
    !/^[A-Za-z0-9_-]{1,64}$/.test(id) ||
    typeof folder !== 'string' ||
    !folder ||
    !opens.includes(open as Open) ||
    typeof address !== 'string'
  )
    throw Error('shared/hubs.json is not a list of shared hubs');
  return {id, folder, open: open as Open, address};
}

export function readHubs(home: string): SharedHub[] {
  if (!existsSync(file(home))) return [];
  const read = JSON.parse(readWithin(join(home, 'shared'), file(home)).toString()) as {version?: unknown; hubs?: unknown};
  if (read.version !== 1 || !Array.isArray(read.hubs)) throw Error('shared/hubs.json is not a list of shared hubs');
  return read.hubs.map(hub);
}

export function writeHubs(home: string, hubs: readonly SharedHub[]) {
  mkdirSync(join(home, 'shared'), {recursive: true, mode: 0o700});
  writeWhole(file(home), JSON.stringify({version: 1, hubs}, null, 2) + '\n', {mode: 0o600, within: join(home, 'shared')});
}
