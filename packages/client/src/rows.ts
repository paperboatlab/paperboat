// What a search finds of the manifests: each app and what it can do, each package and the things in it, each runtime,
// from Paperboat's own lists (`app list`, `package search`, `package list`, `runtime list`, with --json). Nothing here
// knows an app, a package or a runtime by name, so one that exists only as a manifest is found as the others are. What a
// manifest says is text, and short: it is shown and searched, and runs nothing. Pure.

import type {IndexPackage} from './packages.ts';
import type {App, Runtime} from './types.ts';

export interface ManifestRow {
  /** It never changes: `app:demo`, `demo.check` (what an app can do), `package:kit`, `package:kit/toolkit:arm`, `runtime:julia`. */
  id: string;
  label: string;
  /** One sentence, or "". */
  description: string;
  /** Other words people use for it. */
  alias: string[];
  /** `app`, `action`, `package`, `runtime`, or the kind of a thing in a package as its manifest says it (`toolkit`, `example`). */
  kind: string;
  /** What has to be picked for it: `face`, `file.mo`. */
  on?: string[];
  installed: boolean;
}

/** An installed package, as `package list --json` says it. */
export interface InstalledPackage {
  name: string;
  label?: string;
  description?: string;
  alias?: string[];
  addons?: {kind: string; name: string; description?: string; alias?: string[]}[];
}

// The limits of the manifests (docs/technical/config.md), held again for one that no Paperboat of today has read: an
// app's or a package's own description was never cut. No character that shows as something else than it is.
const NOT_TEXT = /[\p{Cc}\p{Zl}\p{Zp}\u200b\u200e\u200f\u202a-\u202e\u2066-\u2069]/u;
const text = (said: string | undefined, most: number) => {
  const all = [...(said ?? '')];
  if (NOT_TEXT.test(said ?? '')) return '';
  return all.length > most ? `${all.slice(0, most - 1).join('')}…` : all.join('');
};
const words = (said: string[] = []) => said.filter(w => text(w, 24) === w && w.trim()).slice(0, 8);

/** The rows, each thing once: an app or a runtime that comes in a package is not listed again as that package. */
export function manifestRows(of: {
  apps?: App[];
  packages?: IndexPackage[];
  installed?: InstalledPackage[];
  runtimes?: Runtime[];
}): ManifestRow[] {
  const {apps = [], packages = [], installed = [], runtimes = []} = of;
  const rows = new Map<string, ManifestRow>();
  const add = (
    row: Omit<ManifestRow, 'label' | 'description' | 'alias'>,
    name: string,
    m: Pick<InstalledPackage, 'label' | 'description' | 'alias'>,
  ) => {
    if (rows.has(row.id)) return;
    rows.set(row.id, {...row, label: text(m.label, 80) || name, description: text(m.description, 80), alias: words(m.alias)});
  };

  for (const a of apps) {
    if (!a.installed && a.available === false) continue; // no release of it yet
    add({id: `app:${a.name}`, kind: 'app', installed: !!a.installed}, a.name, a);
    for (const x of a.actions ?? []) {
      if (x.where && !x.where.includes('search')) continue;
      const on = x.on ?? x.types?.filter(t => !t.startsWith('@')).map(t => `file.${t}`);
      add({id: x.name, kind: 'action', ...(on?.length ? {on} : {}), installed: !!a.installed}, x.id, x);
    }
  }

  for (const r of runtimes) add({id: `runtime:${r.name}`, kind: 'runtime', installed: true}, r.name, r);

  const here = new Set(installed.map(p => p.name));
  // not one that another index's of the same name stands before; and one from a folder or a file, which is in no index
  const listable = [...packages.filter(p => !p.shadowed), ...installed.filter(p => !packages.some(x => x.name === p.name))];
  for (const p of listable as InstalledPackage[]) {
    const things = p.addons ?? [];
    const listed = things.filter(x => rows.has(`${x.kind}:${x.name}`)); // apps and runtimes, there already
    const others = things.filter(x => !listed.includes(x));
    const [only] = others;
    const row = {id: `package:${p.name}`, kind: 'package', installed: here.has(p.name)};
    if (!listed.length && things.length === 1)
      add(row, p.name, {...p, description: p.description || only.description, alias: [...(p.alias ?? []), ...(only.alias ?? [])]});
    else {
      if (!listed.length) add(row, p.name, p);
      for (const x of others)
        add({id: `package:${p.name}/${x.kind}:${x.name}`, kind: x.kind, installed: row.installed}, x.name, {...x, label: undefined});
    }
  }
  return [...rows.values()];
}
