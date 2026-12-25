// Node-only hub metadata and file-wise custom `.pst` station discovery.
import {existsSync, lstatSync, readdirSync, readFileSync, realpathSync, type Dirent} from 'node:fs';
import {basename, isAbsolute, join, relative, resolve, sep} from 'node:path';
import {HUB_META_DIR, HUB_TOML_NAME, type HubMetadata} from './hub.ts';
import type {DiscoveredPstStation} from './stations.ts';

const SKIP_DIRS = new Set(['.paperboat', '.git', 'node_modules']);

function toPosix(p: string): string {
  return p.split(sep).join('/');
}

function insideRoot(candidate: string, root: string): boolean {
  const rel = relative(root, candidate);
  return rel === '' || (!rel.startsWith('..') && !isAbsolute(rel));
}

/** What a hub ignores when its hub.toml says nothing: Malachite's default, which `paperboat hub new` writes too. */
export const DEFAULT_HUB_IGNORE = '.paperboat/out/ out/ *.tmp';

/** Lightweight TOML reader for `<hub>/<HUB_META_DIR>/hub.toml` (avoids extra runtime dependency). */
export function readHubMeta(hubRoot: string): HubMetadata | null {
  let root: string;
  try {
    root = realpathSync(resolve(hubRoot));
  } catch {
    return null;
  }
  const file = join(root, HUB_META_DIR, HUB_TOML_NAME);
  if (!existsSync(file)) return null;
  let text: string;
  try {
    text = readFileSync(file, 'utf8');
  } catch {
    return null;
  }
  let section = '';
  let id = '';
  let name = '';
  let author = '';
  let created = '';
  let keep: HubMetadata['keep'] = 'always';
  let ignore = DEFAULT_HUB_IGNORE;
  let schema = 1;

  // A value as hub.toml holds it: a quoted string up to its closing quote (a `#` inside it is text), else the text up to a ` #` comment.
  const value = (raw: string): string => {
    const v = raw.trim();
    const quoted = /^"((?:[^"\\]|\\.)*)"/.exec(v);
    if (quoted) {
      try {
        return JSON.parse(`"${quoted[1]}"`) as string;
      } catch {
        return quoted[1];
      }
    }
    const literal = /^'([^']*)'/.exec(v);
    if (literal) return literal[1];
    return v.replace(/\s+#.*$/, '');
  };

  for (const rawLine of text.split(/\r?\n/)) {
    const line = rawLine.trim();
    if (!line || line.startsWith('#')) continue;
    const sec = /^\[([a-zA-Z0-9_.-]+)\]\s*(?:#.*)?$/.exec(line);
    if (sec) {
      section = sec[1];
      continue;
    }
    const kv = /^([a-zA-Z0-9_-]+)\s*=\s*(.+)$/.exec(line);
    if (!kv) continue;
    const [, key, rawVal] = kv;
    const val = value(rawVal);
    if (section === '') {
      if (key === 'id') id = val;
      else if (key === 'name') name = val;
      else if (key === 'author') author = val;
      else if (key === 'created') created = val;
      else if (key === 'ignore') ignore = val;
      else if (key === 'schema' && /^\d+$/.test(val)) schema = Number(val);
      else if (key === 'keep' && (val === '90d' || val === '1y' || val === 'always')) keep = val;
    }
  }

  // an id becomes a folder name under the data folder and a Git directory: only what a hub's id is
  if (id && !/^[A-Za-z0-9_-]{1,64}$/.test(id)) return null;
  if (!id) return null;
  return {
    id,
    name: name || basename(root),
    locationLabel: basename(root),
    author,
    created,
    keep,
    ignore,
    schema,
  };
}

/** Validate that `hubRoot` resolves to an existing directory containing `<HUB_META_DIR>/hub.toml`. */
export function resolveHubRoot(
  hubRoot: string,
): {ok: true; root: string; meta: HubMetadata} | {ok: false; reason: 'missing' | 'not_directory' | 'not_hub'} {
  if (!hubRoot || !isAbsolute(hubRoot)) return {ok: false, reason: 'missing'};
  let canonical: string;
  try {
    canonical = realpathSync(hubRoot);
  } catch {
    return {ok: false, reason: 'missing'};
  }
  try {
    if (!lstatSync(canonical).isDirectory()) return {ok: false, reason: 'not_directory'};
  } catch {
    return {ok: false, reason: 'missing'};
  }
  const meta = readHubMeta(canonical);
  if (!meta) return {ok: false, reason: 'not_hub'};
  return {ok: true, root: canonical, meta};
}

/** Discover custom `.pst` station files inside a hub folder safely (no traversal, skips ignored/dot dirs). */
export function discoverHubPstFiles(
  hubRoot: string,
  opts: {ignore?: string; maxDepth?: number; maxFiles?: number; includeAbsolutePath?: boolean} = {},
): DiscoveredPstStation[] {
  const resolved = resolveHubRoot(hubRoot);
  const root = resolved.ok ? resolved.root : realpathSync(resolve(hubRoot));
  const ignored = hubIgnoreTest(opts.ignore ?? (resolved.ok ? resolved.meta.ignore : ''), false, folds(root));
  const maxDepth = opts.maxDepth ?? 8;
  const maxFiles = opts.maxFiles ?? 500;
  const includeAbs = opts.includeAbsolutePath ?? true;
  const out: DiscoveredPstStation[] = [];

  const walk = (dir: string, depth: number) => {
    if (depth > maxDepth || out.length >= maxFiles) return;
    let entries: Dirent[];
    try {
      entries = readdirSync(dir, {withFileTypes: true});
    } catch {
      return;
    }
    entries.sort((a, b) => a.name.localeCompare(b.name));
    for (const entry of entries) {
      if (out.length >= maxFiles) return;
      if (entry.name.startsWith('.') || SKIP_DIRS.has(entry.name)) continue;
      const full = join(dir, entry.name);
      const rel = toPosix(relative(root, full));
      if (entry.isSymbolicLink() || ignored(rel, entry.isDirectory())) continue;
      if (entry.isDirectory()) {
        walk(full, depth + 1);
      } else if (entry.isFile() && entry.name.toLowerCase().endsWith('.pst')) {
        try {
          const real = realpathSync(full);
          if (!insideRoot(real, root)) continue;
          const st = lstatSync(real);
          if (!st.isFile()) continue;
          out.push({
            name: entry.name.slice(0, -4),
            relPath: rel,
            ...(includeAbs ? {path: real} : {}),
            size: st.size,
            modifiedAt: st.mtime.toISOString(),
          });
        } catch {
          // Skip unreadable files.
        }
      }
    }
  };
  walk(root, 0);
  return out;
}

/** A name as the hub's history has it: an accent that a Mac writes as a character of its own is one with its letter there. */
const composed = (name: string) => (process.platform === 'darwin' ? name.normalize('NFC') : name);

/** Whether a hub's disk takes `A` and `a` for one name: its settings are there by another name, too. */
const folds = (root: string) => existsSync(join(root, HUB_META_DIR, HUB_TOML_NAME.toUpperCase()));

/**
 * A hub's `ignore` as a test of one hub-relative path, with Git's meaning: `dir/` only a folder, a pattern with a `/` anchored
 * at the root, else any name at any depth; `*` and `?` within a name, `**` across; `!` takes a path back in, but not one under
 * an ignored folder. Malachite's `ignoreTest` (server/hub.ts) and the CLI's `hub.cpp` say the same.
 * `above: false` asks about the path alone, for a walk that has looked at every folder above it on the way down.
 * `folding`: `A` and `a` are one letter, for a hub whose disk takes them for one name, as a Mac's does.
 */
export function hubIgnoreTest(patterns: string, above = true, folding = false): (rel: string, dir?: boolean) => boolean {
  const rules = composed(patterns)
    .split(/\s+/)
    .filter(p => p && !p.startsWith('#'))
    .map(raw => {
      let p = raw;
      const not = p.startsWith('!');
      if (not) p = p.slice(1);
      const dir = p.endsWith('/');
      p = p.replace(/\/+$/, '');
      const anchored = p.includes('/');
      p = p.replace(/^\//, '');
      const re = p
        .split(/(\*\*\/|\/\*\*|\*\*|\*|\?)/)
        .map(t =>
          t === '**/'
            ? '(?:.*/)?'
            : t === '/**'
              ? '(?:/.*)?'
              : t === '**'
                ? '.*'
                : t === '*'
                  ? '[^/]*'
                  : t === '?'
                    ? '[^/]'
                    : t.replace(/[.+^${}()|[\]\\]/g, '\\$&'),
        )
        .join('');
      // by character (`u`): `?` is one, whatever it takes to write it
      return {not, dir, re: new RegExp(anchored ? `^${re}$` : `^(?:.*/)?${re}$`, folding ? 'iu' : 'u')};
    });
  const one = (rel: string, dir: boolean) => {
    let out = false;
    for (const r of rules) if ((!r.dir || dir) && r.re.test(rel)) out = !r.not;
    return out;
  };
  return (rel, dir = false) => {
    if (!rules.length) return false;
    rel = composed(rel);
    if (above) {
      const parts = rel.split('/');
      for (let i = 1; i < parts.length; i++) if (one(parts.slice(0, i).join('/'), true)) return true;
    }
    return one(rel, dir);
  };
}
