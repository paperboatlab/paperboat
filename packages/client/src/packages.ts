// Packages for the Launcher, the TUI and the apps (pb#258): what `paperboat package status --json` says, the events
// paperboatd passes on after each transaction (docs/control.md), and those events in words, the same in the bell and the
// TUI's transcript.

import type {RuntimeEvent} from './types.ts';

export interface PackageAddonStatus {
  kind: string;
  name: string;
  version: string;
  state: string;
  owner: string;
  owners: string[];
  by: string;
  source: string;
  /** Who takes its kind (the declarer and its label); null: nothing does, it waits. */
  goes_to: {by: string; label: string} | null;
  [key: string]: unknown;
}

export interface PackageStatusItem {
  name: string;
  version: string;
  source: string;
  installed: string;
  dependencies: Record<string, string>;
  addons: PackageAddonStatus[];
  label?: string;
  description?: string;
  license?: string;
  publisher?: string;
  /** Its own icon: a file in its kept copy; null for the generic one. */
  icon?: string | null;
  /** The app it comes with (pins it); null: you installed it. */
  pinned_by?: {app: string; label: string; version: string} | null;
  yours?: boolean;
  used_by?: {app: string; label: string}[];
}

export interface PackageStatus {
  packages: PackageStatusItem[];
  loose: PackageAddonStatus[];
  waiting: PackageAddonStatus[];
  kinds: {kind: string; by: string; label: string; version: string}[];
}

/** A package in the indexes (`package search --json`). */
export interface IndexPackage {
  name: string;
  version: string;
  description: string;
  index: string;
  paid: boolean;
  shadowed: boolean;
  label?: string;
  license?: string;
  publisher?: string;
  signed?: boolean;
  dependencies?: Record<string, string>;
  addons?: {kind: string; name: string; provides: string[]}[];
}

export interface PackagesChanged extends RuntimeEvent {
  event: 'packages.changed';
  kinds: string[];
  added: {kind: string; name: string; version: string; owners: string[]}[];
  removed: {kind: string; name: string; version: string; owners: string[]}[];
  packages: {name: string; version: string; was: string}[];
  from: string;
}

export interface PackagesFailed extends RuntimeEvent {
  event: 'packages.failed';
  package: string;
  why: string;
  command: string;
  from: string;
}

export const isPackageEvent = (e: RuntimeEvent): e is PackagesChanged | PackagesFailed => e.event === 'packages.changed' || e.event === 'packages.failed';

/** Where a change started, in words: "the Launcher", "a terminal", else the app's name. */
export const fromWords = (from: string) => (from === 'launcher' ? 'the Launcher' : from === 'terminal' || !from ? 'a terminal' : from);

const plural = (n: number, one: string) => `${n} ${one}${n === 1 ? '' : 's'}`;

/** A packages event as a note: "control 0.3.1 installed" · "4 add-ons · from the Launcher"; a refusal says why and
 *  that nothing changed. null for any other event. */
export function packageNote(e: RuntimeEvent): {title: string; detail: string; failed: boolean} | null {
  if (!isPackageEvent(e)) return null;
  if (e.event === 'packages.failed') {
    const verb = /update/.test(e.command) ? 'updated' : /remove/.test(e.command) ? 'removed' : 'installed';
    return {title: `${e.package} can't be ${verb}`, detail: `${e.why.split('\n')[0]} · nothing was changed`, failed: true};
  }
  const from = `from ${fromWords(e.from)}`;
  const p = e.packages[0];
  if (p) {
    const n = Math.max(e.added.length, e.removed.length);
    // an update reads as the new version installed, as the bell says it
    const title = `${p.name}${p.version ? ` ${p.version} installed` : ' removed'}${e.packages.length > 1 ? ` and ${plural(e.packages.length - 1, 'other package')}` : ''}`;
    return {title, detail: `${plural(n, 'add-on')} · ${from}`, failed: false};
  }
  const a = e.added[0] ?? e.removed[0];
  return {title: `${a?.name ?? 'add-ons'} ${e.added.length ? 'added' : 'removed'}`, detail: `${a?.kind ?? e.kinds.join(', ')} · ${from}`, failed: false};
}

/** Whether an app that uses `kinds` (its apps.toml `uses`, and the kinds it declares) acts on an event: a change to one
 *  of them. A refusal changed nothing, so it isn't one. */
export function eventForApp(e: RuntimeEvent, kinds: string[]): boolean {
  return e.event === 'packages.changed' && (e as PackagesChanged).kinds.some(k => kinds.includes(k));
}
