// What Packages says of an index in plain words (#372): the CLI's `index list --json` gives each one a state (ok, offline,
// in use, unreachable, unreadable) and the time of the copy it read; git's own stderr never reaches the page.

import {plural, refusalReason} from '@paperboat/client/browser';

/** "2 h ago", "5 min ago", "just now": when an index was read. */
export const ago = (iso: string, now = Date.now()) => {
  const m = Math.floor((now - Date.parse(iso)) / 60000);
  return Number.isNaN(m)
    ? ''
    : m < 1
      ? 'just now'
      : m < 60
        ? `${m} min ago`
        : m < 48 * 60
          ? `${Math.floor(m / 60)} h ago`
          : `${Math.floor(m / 1440)} days ago`;
};

/** What Update index says when it failed: the page's own sentence for the index that isn't read as it should be (pb#687: the
 *  toast had git's words), else the CLI's. */
export const updateFailed = (why: string, indexes: IndexRow[], now?: number) =>
  indexSentence(indexes, now) || refusalReason(why) || 'failed';

export interface IndexRow {
  name: string;
  packages: number | null;
  error: string;
  state?: 'ok' | 'offline' | 'in use' | 'unreachable' | 'unreadable';
  fetched?: string | null;
}

const copy = (i: IndexRow, now?: number) => (i.fetched && ago(i.fetched, now) ? `the copy read ${ago(i.fetched, now)}` : 'the copy it has');

/** One index in the page's foot. */
export function indexFoot(i: IndexRow, now?: number): string {
  switch (i.state) {
    case 'offline':
      return `${i.name} · offline, ${copy(i, now)}`;
    case 'in use':
      return `${i.name} · in use by another command, ${copy(i, now)}`;
    case 'unreachable':
      return `${i.name} · can't be reached`;
    case 'unreadable':
      return `${i.name} · unreadable`;
    default:
      return i.error ? `${i.name} · unreadable` : `${i.name} · ${plural(i.packages ?? 0, 'package')}`;
  }
}

/** The sentence on Available when an index isn't read as it should be: no packages of one never read, the copy of one that
 *  is offline or in use. Empty when every index is. */
export function indexSentence(indexes: IndexRow[], now?: number): string {
  const sentences = indexes.flatMap(i => {
    switch (i.state) {
      case 'offline':
        return [`Offline: ${i.name}'s index is shown from ${copy(i, now)}.`];
      case 'in use':
        return [`${i.name}'s index is in use by another command: ${copy(i, now)} is shown.`];
      case 'unreachable':
        return [`Couldn't reach ${i.name}'s index, and there is no copy of it here yet. Check the connection, then Update index.`];
      case 'unreadable':
        return [`${i.name}'s index can't be read.`];
      default:
        return i.error ? [`${i.name}'s index can't be read.`] : [];
    }
  });
  return sentences.join(' ');
}

/** What Available says when it lists nothing: still reading, an index that can't be read, the search, or no packages. */
export function availableEmpty(indexes: IndexRow[], query: string, reading: boolean, now?: number): string {
  if (reading) return 'Reading the indexes…';
  const broken = indexSentence(
    indexes.filter(i => i.state === 'unreachable' || i.state === 'unreadable' || i.error),
    now,
  );
  if (broken) return broken;
  return query ? `No package has "${query}".` : 'The indexes have no packages.';
}

/** `index update` that kept its copy because another command had the index: a note, not a failure (#370). */
export const indexInUse = (error: string) => /\bin use by (this|another) command|being fetched by another command/.test(error);
