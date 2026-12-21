// Node-only hub metadata, overview fallback, and file-wise custom `.pst` station discovery.
import {
  existsSync,
  lstatSync,
  mkdirSync,
  readdirSync,
  readFileSync,
  realpathSync,
  unlinkSync,
  writeFileSync,
  type Dirent,
  type Stats,
} from 'node:fs';
import {basename, dirname, isAbsolute, join, relative, resolve, sep} from 'node:path';
import {
  HUB_META_DIR,
  HUB_TOML_NAME,
  type HubFileCategory,
  type HubFileTypes,
  type HubMetadata,
  type HubOverview,
  type HubRecentChange,
} from './hub.ts';
import type {DiscoveredPstStation} from './stations.ts';

const SKIP_DIRS = new Set(['.paperboat', '.git', 'node_modules']);

function toPosix(p: string): string {
  return p.split(sep).join('/');
}

function insideRoot(candidate: string, root: string): boolean {
  const rel = relative(root, candidate);
  return rel === '' || (!rel.startsWith('..') && !isAbsolute(rel));
}

function parseIgnoreTokens(ignore: string): string[] {
  return ignore
    .split(/[\s,]+/)
    .map(t => t.trim().replace(/^\/+/, '').replace(/\/+$/, ''))
    .filter(Boolean);
}

function matchesIgnore(relPath: string, name: string, tokens: readonly string[]): boolean {
  for (const tok of tokens) {
    if (tok === name || tok === relPath || relPath.startsWith(`${tok}/`)) return true;
    if (tok.startsWith('*.') && name.endsWith(tok.slice(1))) return true;
    if (tok.endsWith('*') && (name.startsWith(tok.slice(0, -1)) || relPath.startsWith(tok.slice(0, -1)))) return true;
  }
  return false;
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
  let inheritUser = true;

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
    } else if (section === 'packages' && key === 'inherit_user') {
      if (val === 'true') inheritUser = true;
      else if (val === 'false') inheritUser = false;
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
    inheritUser,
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
  const ignoreTokens = parseIgnoreTokens(opts.ignore ?? (resolved.ok ? resolved.meta.ignore : ''));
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
      if (matchesIgnore(rel, entry.name, ignoreTokens)) continue;
      if (entry.isSymbolicLink()) continue;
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

function validateRelativePstPath(hubRoot: string, relPath: string): {root: string; target: string; cleanRel: string} {
  const checked = resolveHubRoot(hubRoot);
  if (!checked.ok) throw new Error(`Not a valid hub (${checked.reason})`);
  const cleanRel = relPath.replace(/\\/g, '/').replace(/^\/+/, '');
  if (!cleanRel || cleanRel.includes('\0') || !cleanRel.toLowerCase().endsWith('.pst')) {
    throw new Error('Station path must be a relative .pst file inside the hub');
  }
  const parts = cleanRel.split('/');
  if (parts.some(p => !p || p === '.' || p === '..' || p.startsWith('.') || SKIP_DIRS.has(p))) {
    throw new Error('Station path may not escape the hub or enter hidden folders');
  }
  const target = resolve(checked.root, ...parts);
  if (!insideRoot(target, checked.root)) throw new Error('Station path escapes the hub');
  return {root: checked.root, target, cleanRel: parts.join('/')};
}

/** Create a custom `.pst` station file inside a hub (refuses overwrite unless `overwrite: true`). */
export function createHubPstFile(
  hubRoot: string,
  relPath: string,
  content: string | Buffer = '',
  opts: {overwrite?: boolean} = {},
): DiscoveredPstStation {
  const {root, target, cleanRel} = validateRelativePstPath(hubRoot, relPath);
  if (existsSync(target) && !opts.overwrite) throw new Error(`Station already exists: ${cleanRel}`);
  mkdirSync(dirname(target), {recursive: true});
  const realParent = realpathSync(dirname(target));
  if (!insideRoot(realParent, root)) throw new Error('Station parent directory escapes the hub');
  writeFileSync(target, content);
  const st = lstatSync(target);
  return {
    name: basename(target).slice(0, -4),
    relPath: cleanRel,
    path: target,
    size: st.size,
    modifiedAt: st.mtime.toISOString(),
  };
}

/** Delete a custom `.pst` station file inside a hub (refuses symlinks and paths outside hub root). */
export function deleteHubPstFile(hubRoot: string, relPath: string): void {
  const {root, target, cleanRel} = validateRelativePstPath(hubRoot, relPath);
  let st: Stats;
  try {
    st = lstatSync(target);
  } catch {
    throw new Error(`Station not found: ${cleanRel}`);
  }
  if (st.isSymbolicLink() || !st.isFile()) throw new Error(`Refusing to delete non-regular station file: ${cleanRel}`);
  const real = realpathSync(target);
  if (!insideRoot(real, root)) throw new Error('Station path escapes the hub');
  unlinkSync(real);
}

/** Rename or move a custom `.pst` station file inside a hub (refuses overwrite, symlinks, and escapes). */
export function renameHubPstFile(hubRoot: string, oldRelPath: string, newRelPath: string): DiscoveredPstStation {
  const {root, target: oldTarget, cleanRel: oldClean} = validateRelativePstPath(hubRoot, oldRelPath);
  const {target: newTarget, cleanRel: newClean} = validateRelativePstPath(hubRoot, newRelPath);
  let st: Stats;
  try {
    st = lstatSync(oldTarget);
  } catch {
    throw new Error(`Station not found: ${oldClean}`);
  }
  if (st.isSymbolicLink() || !st.isFile()) throw new Error(`Refusing to rename non-regular station file: ${oldClean}`);
  const realOld = realpathSync(oldTarget);
  if (!insideRoot(realOld, root)) throw new Error('Station path escapes the hub');
  if (oldClean !== newClean && existsSync(newTarget)) throw new Error(`Station already exists: ${newClean}`);
  mkdirSync(dirname(newTarget), {recursive: true});
  const realNewParent = realpathSync(dirname(newTarget));
  if (!insideRoot(realNewParent, root)) throw new Error('Station destination escapes the hub');
  writeFileSync(newTarget, readFileSync(realOld));
  if (realOld !== newTarget) unlinkSync(realOld);
  const nextSt = lstatSync(newTarget);
  return {
    name: basename(newTarget).slice(0, -4),
    relPath: newClean,
    path: newTarget,
    size: nextSt.size,
    modifiedAt: nextSt.mtime.toISOString(),
  };
}

const MEDIA_EXTS = [
  '.png',
  '.webp',
  '.svg',
  '.jpg',
  '.jpeg',
  '.gif',
  '.avif',
  '.bmp',
  '.mp4',
  '.m4v',
  '.webm',
  '.mov',
  '.ogv',
  '.mp3',
  '.m4a',
  '.wav',
  '.ogg',
  '.oga',
  '.flac',
];

/**
 * Strictly mutually-exclusive 5-category priority order per #732 / #591 (case-insensitive POSIX path):
 * 1. runs   : /(?:^|\/)runs\/.+/i or .pbr
 * 2. notes  : .md
 * 3. models : .mo, .psf, .pst, .pss
 * 4. media  : images, video, audio (incl. .diagram.svg)
 * 5. others : all remaining visible files
 */
export function classifyHubFileCategory(posixRel: string): HubFileCategory {
  const lower = posixRel.toLowerCase();
  if (/(?:^|\/)runs\/.+/i.test(lower) || lower.endsWith('.pbr')) return 'runs';
  if (lower.endsWith('.md')) return 'notes';
  if (lower.endsWith('.mo') || lower.endsWith('.psf') || lower.endsWith('.pst') || lower.endsWith('.pss')) return 'models';
  if (MEDIA_EXTS.some(ext => lower.endsWith(ext))) return 'media';
  return 'others';
}

/**
 * A hub's `ignore` as a test of one hub-relative path, with Git's meaning: `dir/` only a folder, a pattern with a `/` anchored
 * at the root, else any name at any depth; `*` and `?` within a name, `**` across; `!` takes a path back in, but not one under
 * an ignored folder. Malachite's `ignoreTest` (server/hub.ts) and the CLI's `hub.cpp` say the same, case as typed.
 * `above: false` asks about the path alone, for a walk that has looked at every folder above it on the way down.
 */
export function hubIgnoreTest(patterns: string, above = true): (rel: string, dir?: boolean) => boolean {
  const rules = patterns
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
      return {not, dir, re: new RegExp(anchored ? `^${re}$` : `^(?:.*/)?${re}$`)};
    });
  const one = (rel: string, dir: boolean) => {
    let out = false;
    for (const r of rules) if ((!r.dir || dir) && r.re.test(rel)) out = !r.not;
    return out;
  };
  return (rel, dir = false) => {
    if (!rules.length) return false;
    if (above) {
      const parts = rel.split('/');
      for (let i = 1; i < parts.length; i++) if (one(parts.slice(0, i).join('/'), true)) return true;
    }
    return one(rel, dir);
  };
}

/** What the hub leaves out of Important files and so out of its overview: Malachite's `NOT_IMPORTANT` (server/hub.ts), word for word. */
const NOT_IMPORTANT =
  '.paperboat/ Project.toml Manifest.toml JuliaProject.toml JuliaManifest.toml station.toml descriptor.toml views/*.toml example.toml ' +
  'build/ out/ __pycache__/ *.pyc *.tmp *.lock package-lock.json';

/** `golden = "<file>"` of the root example.toml: the files an example's harness makes, not the person's. */
function exampleGoldens(root: string): string {
  let text: string;
  try {
    text = readFileSync(join(root, 'example.toml'), 'utf8');
  } catch {
    return '';
  }
  return [...text.matchAll(/^\s*golden\s*=\s*"([^"]+)"/gm)].map(m => ` /${m[1]}`).join('');
}

/** The run a file is in, as the totals line always counted them: the folder (or single file) straight under runs/ at the root. */
function runOf(rel: string): string | undefined {
  return rel.startsWith('runs/') ? rel.split('/')[1] : undefined;
}

// What a JavaScript Date holds, in milliseconds either way from 1970; a file dated more than an hour ahead of the clock says
// nothing about when it changed (a clock set wrong, an archive made with future times). Either is counted, never listed as recent.
const DATE_MAX = 8.64e15;
const FUTURE_MS = 60 * 60 * 1000;

/**
 * Read-only hub overview, for a hub the CLI can't read (`paperboat hub show` is the first choice): one rule with the CLI's
 * (src/cli/hub.cpp) and Malachite's overview (server/overview.ts), and tests/data/hub-overview.json holds the three to it. A
 * file counts once, when it is a regular file (a link is never followed or counted) and none of these leaves it out: a name that
 * starts with a dot (.paperboat/ with the history and the trash, .git, .DS_Store), node_modules, or a name ending .tmp as typed;
 * a folder called deps; the hub's `ignore`; what the hub treats as minor (NOT_IMPORTANT, the goldens of a root example.toml);
 * a folder it can't read; a file it can't stat. A file whose date is no date, or lies more than an hour ahead, is counted and
 * never listed. No file count cap, no host path in the answer.
 */
export function readHubOverviewFallback(hubRoot: string, opts: {recentLimit?: number; now?: number} = {}): HubOverview {
  const checked = resolveHubRoot(hubRoot);
  if (!checked.ok) throw new Error(`Not a valid hub (${checked.reason})`);
  const {root, meta} = checked;
  const ignored = hubIgnoreTest(meta.ignore, false);
  const minor = hubIgnoreTest(NOT_IMPORTANT + exampleGoldens(root), false);
  const limit = Number.isFinite(opts.recentLimit) ? Math.min(100, Math.max(1, Math.trunc(opts.recentLimit as number))) : 20;
  const latest = (opts.now ?? Date.now()) + FUTURE_MS;

  const fileTypes: HubFileTypes = {notes: 0, models: 0, runs: 0, media: 0, others: 0};
  const listed: {path: string; category: HubFileCategory; mtime: number; size: number}[] = [];
  const runs = new Set<string>();
  let files = 0;
  let notes = 0;
  let models = 0;
  let bytes = 0;

  const walk = (dir: string, relDir: string) => {
    let entries: Dirent[];
    try {
      entries = readdirSync(dir, {withFileTypes: true});
    } catch {
      return; // a folder it can't read: its files aren't seen
    }
    for (const entry of entries) {
      const name = entry.name;
      if (name.startsWith('.') || name === 'node_modules' || name.endsWith('.tmp')) continue;
      const rel = relDir ? `${relDir}/${name}` : name;
      const isDir = entry.isDirectory();
      if (!isDir && !entry.isFile()) continue; // a link, a socket, a pipe: not a person's file
      if ((isDir && name === 'deps') || ignored(rel, isDir) || minor(rel, isDir)) continue;
      if (isDir) {
        walk(join(dir, name), rel);
        continue;
      }
      let st: Stats;
      try {
        st = lstatSync(join(dir, name));
      } catch {
        continue;
      }
      if (!st.isFile()) continue;
      const category = classifyHubFileCategory(rel);
      files++;
      bytes += st.size;
      fileTypes[category]++;
      if (rel.endsWith('.md')) notes++;
      if (/\.(mo|psf|pst)$/.test(rel)) models++;
      const run = runOf(rel);
      if (run !== undefined) runs.add(run);
      const mtime = st.mtimeMs;
      if (Number.isFinite(mtime) && Math.abs(mtime) <= DATE_MAX && mtime <= latest)
        listed.push({path: rel, category, mtime, size: st.size});
    }
  };
  walk(root, '');
  // the newest first, one row a file; the same instant by path, in code unit order
  listed.sort((a, b) => (a.mtime !== b.mtime ? b.mtime - a.mtime : a.path < b.path ? -1 : a.path > b.path ? 1 : 0));
  const recent: HubRecentChange[] = listed
    .slice(0, limit)
    .map(({path, category, mtime, size}) => ({path, category, modifiedAt: new Date(mtime).toISOString(), size}));

  return {
    hub: meta,
    // the totals line, as it always was: .md files, the runs straight under runs/ (a run of 30 files is one run), the .mo, .psf and
    // .pst files, and the overview's own files and bytes. The five categories are fileTypes, and are not repeated here.
    holds: {notes, runs: runs.size, models, files, bytes},
    fileTypes,
    recent,
  };
}
