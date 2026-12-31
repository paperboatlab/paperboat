// Packages for the Launcher, the TUI and the apps (pb#258): what `paperboat package status --json` says, the events
// paperboatd passes on after each transaction (docs/control.md), and those events in words, the same in the bell and the
// TUI's transcript.

import type {RuntimeEvent, Waits} from './types.ts';

export interface PackageAddonStatus {
  kind: string;
  name: string;
  version: string;
  state: string;
  owner: string;
  owners: string[];
  by: string;
  source: string;
  /** An example's: the app it opens in (its example.toml's `app`, from the example kind of P8, pb#296). */
  app?: string;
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
  /** Nothing of it works here yet: what its parts wait for. */
  waits_for?: string;
  /** Its index says it has left: the sentence that names the package to install instead. */
  left?: string;
  /** The hub it lives in (installed with --hub, paperboat#259): it updates with the hub; null: not a hub's. */
  hub?: {id: string; name: string; path: string} | null;
}

export interface PackageStatus {
  packages: PackageStatusItem[];
  loose: PackageAddonStatus[];
  waiting: PackageAddonStatus[];
  kinds: {kind: string; by: string; label: string; version: string}[];
  /** Present when queried with `--hub`. */
  hub?: {id: string; name: string; path: string};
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
  /** Other words for it, for a search. */
  alias?: string[];
  addons?: {kind: string; name: string; provides: string[]; description?: string; alias?: string[]; app?: string}[];
  /** Its newer version that waits for a newer Paperboat (`package search`). */
  waits?: Waits | null;
  /** What installing it would update, of the packages you have; `to` empty when it can't. */
  updates?: {name: string; from: string; to: string}[];
  /** Nothing of it would work until this app is updated: installing it offers that too, said in `words`. */
  app_update?: {app: string; from: string; to: string; words: string};
}

export interface PackagesChanged extends RuntimeEvent {
  event: 'packages.changed';
  kinds: string[];
  added: {kind: string; name: string; version: string; owners: string[]}[];
  removed: {kind: string; name: string; version: string; owners: string[]}[];
  packages: {name: string; version: string; was: string; label?: string}[];
  from: string;
  /** With `package install --hub`: what became of that hub's needs (its hub.toml [packages]). */
  hub?: HubListing;
}

export interface HubListing {
  /** the hub's name */
  name: string;
  /** false: the package is installed, and the hub.toml couldn't be written (`why`) */
  listed: boolean;
  /** `own`: the hub names the package by a folder of its own, which stays */
  state?: 'added' | 'changed' | 'listed' | 'own';
  range?: string;
  was?: string;
  why?: string;
}

/** What an install did for the hub, in a few words; nothing where the hub's needs stayed as they were. */
export const hubWords = (hub?: HubListing) =>
  !hub
    ? ''
    : !hub.listed
      ? `${hub.name} doesn’t list it: ${hub.why} · `
      : hub.state === 'added'
        ? `added to ${hub.name} · `
        : hub.state === 'changed'
          ? `${hub.name} now asks for ${hub.range} · `
          : '';

export interface PackagesFailed extends RuntimeEvent {
  event: 'packages.failed';
  package: string;
  /** what messages call the package, when it says */
  label?: string;
  why: string;
  command: string;
  from: string;
}

export const isPackageEvent = (e: RuntimeEvent): e is PackagesChanged | PackagesFailed =>
  e.event === 'packages.changed' || e.event === 'packages.failed';

/** Where a change started, in words: "the Launcher", "the terminal" (the CLI, or the TUI as `tui:<pid>`), else the app
 *  (paperboat starts an app's server with PAPERBOAT_FROM=<app>), by its label when `label` knows it. */
export const fromWords = (from: string, label: (app: string) => string | undefined = () => undefined) =>
  from === 'launcher' ? 'the Launcher' : from === 'terminal' || !from || from.startsWith('tui:') ? 'the terminal' : (label(from) ?? from);

/** "1 app", "2 apps". */
export const plural = (n: number, one: string) => `${n} ${one}${n === 1 ? '' : 's'}`;

/** Why a command was refused, in the resolver's own words: the lines after the CLI's "…; nothing was changed:" (the
 *  check's CONFLICT lines), else its one line, without that ending. The whole of several lines is the note's Details.
 *  `why` may be a job's whole output (the TUI's): the CLI's progress lines before its refusal are skipped (pb#323), also
 *  before one that doesn't say nothing was changed: its last `paperboat: ` line (pb#687). */
export function refusalReason(why: string): string {
  const said = why
    .split('\n')
    .map(l => l.trim())
    .filter(Boolean);
  let lines = said.map(l => l.replace(/^paperboat: /, ''));
  const refused = lines.findIndex(l => /nothing was changed[:.]?$/.test(l));
  const at = refused >= 0 ? refused : said.findLastIndex(l => l.startsWith('paperboat: '));
  if (at > 0) lines = lines.slice(at);
  if (!lines.length) return '';
  // a line that opens a list of its own (Pkg's "Unsatisfiable requirements …:") says why without it, and so does the one
  // before it (pip's "The conflict is caused by:")
  const own =
    lines[0].endsWith(':') && lines.length > 1 ? lines.slice(1, lines.slice(1, 3).some(l => l.endsWith(':')) ? 2 : 3) : [lines[0]];
  return own
    .join('; ')
    .replace(/[;:,]?\s*nothing was changed[:.]?$/, '')
    .replace(/:$/, '');
}

/** A packages event as a note: "control 0.3.1 installed" · "4 app packages · from the Launcher"; a refusal says why (the
 *  resolver's words), that nothing changed and where it started, and keeps the whole of `why` for its Details. null
 *  for any other event. */
export function packageNote(
  e: RuntimeEvent,
  label?: (app: string) => string | undefined,
): {title: string; detail: string; failed: boolean; why?: string} | null {
  if (!isPackageEvent(e)) return null;
  if (e.event === 'packages.failed') {
    const verb = /update/.test(e.command) ? 'updated' : /remove/.test(e.command) ? 'removed' : 'installed';
    const reason = refusalReason(e.why);
    return {
      title: `${e.label || e.package} can't be ${verb}`,
      detail: `${reason ? `${reason} · ` : ''}nothing was changed · from ${fromWords(e.from, label)}`,
      failed: true,
      why: e.why,
    };
  }
  const from = `from ${fromWords(e.from, label)}`;
  const p = e.packages[0];
  if (p) {
    const n = Math.max(e.added.length, e.removed.length);
    // an update reads as the new version installed, as the bell says it
    const title = `${p.label || p.name}${p.version ? ` ${p.version} installed` : ' removed'}${e.packages.length > 1 ? ` and ${plural(e.packages.length - 1, 'other package')}` : ''}`;
    // none counted: a package that only waited, installed or removed
    return {title, detail: `${n ? `${plural(n, 'app package')} · ` : ''}${hubWords(e.hub)}${from}`, failed: false};
  }
  const a = e.added[0] ?? e.removed[0];
  return {
    title: `${a?.name ?? 'app packages'} ${e.added.length ? 'added' : 'removed'}`,
    detail: `${a?.kind ?? e.kinds.join(', ')} · ${from}`,
    failed: false,
  };
}

/** Whether an app that uses `kinds` (its apps.toml `uses`, and the kinds it declares) acts on an event: a change to one
 *  of them. A refusal changed nothing, so it isn't one. */
export function eventForApp(e: RuntimeEvent, kinds: string[]): boolean {
  return e.event === 'packages.changed' && (e as PackagesChanged).kinds.some(k => kinds.includes(k));
}
