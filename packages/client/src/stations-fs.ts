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
  let keep: HubMetadata['keep'] = '1y';
  let ignore = '';
  let schema = 1;
  let inheritUser = true;

  for (const rawLine of text.split(/\r?\n/)) {
    const line = rawLine.replace(/#.*$/, '').trim();
    if (!line) continue;
    const sec = /^\[([a-zA-Z0-9_.-]+)\]$/.exec(line);
    if (sec) {
      section = sec[1];
      continue;
    }
    const kv = /^([a-zA-Z0-9_-]+)\s*=\s*(.+)$/.exec(line);
    if (!kv) continue;
    const [, key, rawVal] = kv;
    const val = rawVal.trim();
    const unquote = (v: string) => {
      if ((v.startsWith('"') && v.endsWith('"')) || (v.startsWith("'") && v.endsWith("'"))) {
        if (v.startsWith('"')) {
          try {
            return JSON.parse(v) as string;
          } catch {
            return v.slice(1, -1);
          }
        }
        return v.slice(1, -1);
      }
      return v;
    };
    if (section === '') {
      if (key === 'id') id = unquote(val);
      else if (key === 'name') name = unquote(val);
      else if (key === 'author') author = unquote(val);
      else if (key === 'created') created = unquote(val);
      else if (key === 'ignore') ignore = unquote(val);
      else if (key === 'schema' && /^\d+$/.test(val)) schema = Number(val);
      else if (key === 'keep') {
        const k = unquote(val);
        if (k === '90d' || k === '1y' || k === 'always') keep = k;
      }
    } else if (section === 'packages' && key === 'inherit_user') {
      if (val === 'true') inheritUser = true;
      else if (val === 'false') inheritUser = false;
    }
  }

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

/** Read-only hub overview fallback (5-category fileTypes + recent modifications, zero host paths). */
export function readHubOverviewFallback(hubRoot: string, opts: {recentLimit?: number; maxFiles?: number} = {}): HubOverview {
  const checked = resolveHubRoot(hubRoot);
  if (!checked.ok) throw new Error(`Not a valid hub (${checked.reason})`);
  const {root, meta} = checked;
  const ignoreTokens = parseIgnoreTokens(meta.ignore);
  const maxFiles = opts.maxFiles ?? 50_000;
  const recentLimit = Math.min(100, Math.max(1, opts.recentLimit ?? 20));

  const fileTypes: HubFileTypes = {notes: 0, models: 0, runs: 0, media: 0, others: 0};
  const allRecent: (HubRecentChange & {mtimeMs: number})[] = [];
  let files = 0;
  let bytes = 0;

  const walk = (dir: string) => {
    if (files >= maxFiles) return;
    let entries: Dirent[];
    try {
      entries = readdirSync(dir, {withFileTypes: true});
    } catch {
      return;
    }
    for (const entry of entries) {
      if (files >= maxFiles) return;
      if (entry.name.startsWith('.') || SKIP_DIRS.has(entry.name)) continue;
      const full = join(dir, entry.name);
      const rel = toPosix(relative(root, full));
      if (matchesIgnore(rel, entry.name, ignoreTokens)) continue;
      if (entry.isSymbolicLink()) continue;
      if (entry.isDirectory()) {
        walk(full);
      } else if (entry.isFile()) {
        if (entry.name.toLowerCase().endsWith('.tmp')) continue;
        let st: Stats;
        try {
          st = lstatSync(full);
        } catch {
          continue;
        }
        files++;
        bytes += st.size;
        const category = classifyHubFileCategory(rel);
        fileTypes[category]++;
        allRecent.push({path: rel, category, modifiedAt: st.mtime.toISOString(), size: st.size, mtimeMs: st.mtimeMs});
      }
    }
  };
  walk(root);
  allRecent.sort((a, b) => (b.mtimeMs !== a.mtimeMs ? b.mtimeMs - a.mtimeMs : a.path.localeCompare(b.path)));
  const recent: HubRecentChange[] = allRecent
    .slice(0, recentLimit)
    .map(({path, category, modifiedAt, size}) => ({path, category, modifiedAt, size}));

  return {
    hub: meta,
    holds: {
      notes: fileTypes.notes,
      models: fileTypes.models,
      runs: fileTypes.runs,
      media: fileTypes.media,
      others: fileTypes.others,
      files,
      bytes,
    },
    fileTypes,
    recent,
  };
}
