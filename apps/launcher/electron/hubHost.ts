// Pure host-side validation and persistence helpers for Hub-scoped Launcher features.
// Separated from Electron imports so unit tests can verify every security rule directly.

import {
  closeSync,
  existsSync,
  fsyncSync,
  lstatSync,
  mkdirSync,
  openSync,
  readFileSync,
  realpathSync,
  renameSync,
  unlinkSync,
  writeFileSync,
  type Stats,
} from 'node:fs';
import {createHash} from 'node:crypto';
import {dirname, isAbsolute, join} from 'node:path';
import {
  HUB_META_DIR,
  HUB_TOML_NAME,
  MAX_RECENT_HUBS,
  emptyHubState,
  matchSavedRemoteHub,
  needsHttps,
  parseRemoteHubUrl,
  remoteHubPartition,
  withRecentHub,
  type HubScope,
  type HubState,
  type RecentHubEntry,
  type RemoteHubConnection,
} from '@paperboat/client';

export type OpenFolderResult =
  | {ok: true; path: string}
  | {ok: false; reason: 'missing' | 'not_directory' | 'not_hub' | 'os_error'; message: string};

/**
 * Validate a hub folder before calling `shell.openPath`:
 * must be absolute, exist, resolve canonically to a real directory, and contain `<HUB_META_DIR>/hub.toml`.
 * Ensures missing/moved hubs can never open an unrelated or parent folder.
 */
export function validateOpenHubFolder(hubPath: unknown): OpenFolderResult {
  if (typeof hubPath !== 'string' || !hubPath || !isAbsolute(hubPath)) {
    return {ok: false, reason: 'missing', message: 'Hub folder path must be an absolute path.'};
  }
  let canonical: string;
  try {
    canonical = realpathSync(hubPath);
  } catch {
    return {ok: false, reason: 'missing', message: `Hub folder not found: ${hubPath}`};
  }
  let st: Stats;
  try {
    st = lstatSync(canonical);
  } catch {
    return {ok: false, reason: 'missing', message: `Hub folder not found: ${hubPath}`};
  }
  if (!st.isDirectory()) {
    return {ok: false, reason: 'not_directory', message: `Not a folder: ${hubPath}`};
  }
  const hubToml = join(canonical, HUB_META_DIR, HUB_TOML_NAME);
  if (!existsSync(hubToml)) {
    return {ok: false, reason: 'not_hub', message: `Folder is not a Paperboat hub (missing ${HUB_META_DIR}/${HUB_TOML_NAME}).`};
  }
  try {
    if (!lstatSync(hubToml).isFile()) {
      return {ok: false, reason: 'not_hub', message: `Hub metadata file is invalid: ${HUB_META_DIR}/${HUB_TOML_NAME}`};
    }
  } catch {
    return {ok: false, reason: 'not_hub', message: `Hub metadata file could not be read.`};
  }
  return {ok: true, path: canonical};
}

export const isLocalAppUrl = (url: string) => /^http:\/\/(127\.0\.0\.1|localhost):\d+\//.test(url);

/** The running session on a local page's port, among what `paperboat session list --json` gave; else undefined. */
export function sessionOn(list: unknown, url: string) {
  const {port} = new URL(url);
  return (Array.isArray(list) ? (list as ({id?: unknown; app?: unknown; port?: unknown; windows?: unknown} | null)[]) : []).find(
    s => String(s?.port) === port,
  );
}

export type WindowTarget = {kind: 'local'} | {kind: 'remote'; hub: RemoteHubConnection; partition: string};

/**
 * Decide whether an app window URL may be opened:
 * - Localhost `http://127.0.0.1|localhost:<port>/...` -> local window
 * - Saved remote hub URL under `/h/<hubId>/...` (https, or http on the computer's own network) -> isolated partition
 * - Everything else -> null (refused)
 */
export function allowedAppWindowTarget(url: string, savedRemoteHubs: readonly RemoteHubConnection[]): WindowTarget | null {
  const matched = matchSavedRemoteHub(url, savedRemoteHubs);
  if (matched) return {kind: 'remote', hub: matched, partition: remoteHubPartition(matched.id)};
  if (isLocalAppUrl(url)) {
    try {
      if (/^\/h\//.test(new URL(url).pathname)) return null;
    } catch {
      return null;
    }
    return {kind: 'local'};
  }
  return null;
}

function normalizeRemoteHub(raw: unknown): RemoteHubConnection | null {
  if (!raw || typeof raw !== 'object') return null;
  const r = raw as Record<string, unknown>;
  const parsed = typeof r.url === 'string' ? parseRemoteHubUrl(r.url) : null;
  if (!parsed) return null;
  const id = typeof r.id === 'string' && /^[a-zA-Z0-9_-]{1,64}$/.test(r.id) ? r.id : parsed.hubId;
  const name = typeof r.name === 'string' && r.name.trim() ? r.name.trim().slice(0, 120) : parsed.hubId;
  const lastConnectedAt = typeof r.lastConnectedAt === 'string' && r.lastConnectedAt ? r.lastConnectedAt : new Date(0).toISOString();
  return {id, url: parsed.url, hubId: parsed.hubId, name, lastConnectedAt};
}

/**
 * A saved hub's id, its own for each address: it names the hub's session partition, and two servers can share a hub id (a
 * folder copied or synced to both). The hub id is cut so the whole stays one `normalizeRemoteHub` keeps.
 */
function newRemoteId(hubId: string, url: string): string {
  return `remote-${hubId.slice(0, 40)}-${createHash('sha256').update(url).digest('hex').slice(0, 12)}`;
}

/** Hubs saved under one id: the first, the last used, keeps it and so its session; each other gets its own. */
function ownIds(hubs: RemoteHubConnection[]): RemoteHubConnection[] {
  const taken = new Set<string>();
  return hubs.map(h => {
    const id = taken.has(h.id) ? newRemoteId(h.hubId, h.url) : h.id;
    taken.add(id);
    return {...h, id};
  });
}

function normalizeScope(raw: unknown, remoteHubs: readonly RemoteHubConnection[]): HubScope {
  if (!raw || typeof raw !== 'object') return {kind: 'none'};
  const s = raw as Record<string, unknown>;
  if (s.kind === 'local' && s.hub && typeof s.hub === 'object') {
    const h = s.hub as Record<string, unknown>;
    if (typeof h.id === 'string' && h.id && typeof h.name === 'string' && typeof h.path === 'string' && isAbsolute(h.path)) {
      return {kind: 'local', hub: {id: h.id, name: h.name, path: h.path, ...(typeof h.place === 'string' ? {place: h.place} : {})}};
    }
  }
  if (s.kind === 'remote' && s.hub && typeof s.hub === 'object') {
    const h = normalizeRemoteHub(s.hub);
    if (h) {
      const saved = remoteHubs.find(x => x.url === h.url) ?? h;
      return {kind: 'remote', hub: saved};
    }
  }
  return {kind: 'none'};
}

function normalizeRecent(raw: unknown): RecentHubEntry[] {
  if (!Array.isArray(raw)) return [];
  const out: RecentHubEntry[] = [];
  for (const item of raw) {
    if (!item || typeof item !== 'object') continue;
    const x = item as Record<string, unknown>;
    const lastConnectedAt = typeof x.lastConnectedAt === 'string' ? x.lastConnectedAt : new Date(0).toISOString();
    if (x.kind === 'local' && typeof x.id === 'string' && typeof x.name === 'string' && typeof x.path === 'string' && isAbsolute(x.path)) {
      out.push({kind: 'local', id: x.id, name: x.name, path: x.path, lastConnectedAt});
    } else if (x.kind === 'remote') {
      const r = normalizeRemoteHub(x);
      if (r) out.push({kind: 'remote', id: r.id, name: r.name, url: r.url, hubId: r.hubId, lastConnectedAt: r.lastConnectedAt});
    }
    if (out.length >= MAX_RECENT_HUBS) break;
  }
  return out;
}

/**
 * Persistence store for `<userData>/hub-state.json`.
 * Never stores auth tokens/cookies (those live in Electron's isolated session partition)
 * and never writes to shared `settings.json`.
 */
/**
 * `text` as the whole of `file`, or the file as it was: written to a temporary file beside it, synced, and renamed over it. A write that
 * fails (a full disk) throws, removes the temporary file and leaves the old file whole.
 */
export function writeWhole(file: string, text: string, mode = 0o600) {
  const tmp = `${file}.${process.pid}.tmp`;
  let fd: number | undefined;
  try {
    fd = openSync(tmp, 'w', mode);
    writeFileSync(fd, text);
    fsyncSync(fd);
    closeSync(fd);
    fd = undefined;
    renameSync(tmp, file);
  } catch (e) {
    if (fd !== undefined) {
      try {
        closeSync(fd);
      } catch {
        // already failing
      }
    }
    try {
      unlinkSync(tmp);
    } catch {
      // it was never made
    }
    throw e;
  }
  try {
    const dir = openSync(dirname(file), 'r');
    try {
      fsyncSync(dir);
    } finally {
      closeSync(dir);
    }
  } catch {
    // a folder some systems can't sync: the file is whole either way
  }
}

export function createHubStateStore(filePath: string) {
  function read(): HubState {
    try {
      const parsed = JSON.parse(readFileSync(filePath, 'utf8')) as Record<string, unknown>;
      const remoteHubs = ownIds(
        Array.isArray(parsed.remoteHubs)
          ? parsed.remoteHubs.map(normalizeRemoteHub).filter((x): x is RemoteHubConnection => x !== null)
          : [],
      );
      const active = normalizeScope(parsed.active, remoteHubs);
      const recent = normalizeRecent(parsed.recent).map(r =>
        r.kind === 'remote' ? {...r, id: remoteHubs.find(h => h.url === r.url)?.id ?? r.id} : r,
      );
      return {active, remoteHubs, recent};
    } catch {
      return emptyHubState();
    }
  }

  function write(state: HubState): HubState {
    mkdirSync(dirname(filePath), {recursive: true});
    writeWhole(filePath, JSON.stringify(state, null, 2) + '\n');
    return state;
  }

  function setActive(rawScope: unknown): HubState {
    const cur = read();
    const active = normalizeScope(rawScope, cur.remoteHubs);
    const now = new Date().toISOString();
    let recent = cur.recent;
    let remoteHubs = cur.remoteHubs;
    if (active.kind === 'local') {
      recent = withRecentHub(recent, {
        kind: 'local',
        id: active.hub.id,
        name: active.hub.name,
        path: active.hub.path,
        lastConnectedAt: now,
      });
    } else if (active.kind === 'remote') {
      const updated: RemoteHubConnection = {...active.hub, lastConnectedAt: now};
      remoteHubs = [updated, ...remoteHubs.filter(h => h.url !== updated.url)];
      recent = withRecentHub(recent, {
        kind: 'remote',
        id: updated.id,
        name: updated.name,
        url: updated.url,
        hubId: updated.hubId,
        lastConnectedAt: now,
      });
      return write({active: {kind: 'remote', hub: updated}, remoteHubs, recent});
    }
    return write({active, remoteHubs, recent});
  }

  function saveRemoteHub(input: {url: string; name?: string}): RemoteHubConnection {
    const parsed = parseRemoteHubUrl(input.url);
    if (!parsed)
      throw new Error(
        needsHttps(input.url) ? 'An address outside your network needs https.' : 'Invalid remote hub URL. Use https://host/h/<hubId>.',
      );
    const cur = read();
    const existing = cur.remoteHubs.find(h => h.url === parsed.url);
    const now = new Date().toISOString();
    const entry: RemoteHubConnection = {
      id: existing?.id ?? newRemoteId(parsed.hubId, parsed.url),
      url: parsed.url,
      hubId: parsed.hubId,
      name: input.name?.trim() || existing?.name || parsed.hubId,
      lastConnectedAt: now,
    };
    const remoteHubs = [entry, ...cur.remoteHubs.filter(h => h.url !== entry.url)];
    const recent = withRecentHub(cur.recent, {
      kind: 'remote',
      id: entry.id,
      name: entry.name,
      url: entry.url,
      hubId: entry.hubId,
      lastConnectedAt: now,
    });
    write({active: cur.active, remoteHubs, recent});
    return entry;
  }

  function removeRemoteHub(idOrUrl: string): HubState {
    const cur = read();
    const matchesRemote = (h: {id: string; url: string}) => h.id === idOrUrl || h.url === idOrUrl;
    const remoteHubs = cur.remoteHubs.filter(h => !matchesRemote(h));
    const recent = cur.recent.filter(r => r.kind !== 'remote' || !matchesRemote(r));
    const active = cur.active.kind === 'remote' && matchesRemote(cur.active.hub) ? {kind: 'none' as const} : cur.active;
    return write({active, remoteHubs, recent});
  }

  return {read, setActive, saveRemoteHub, removeRemoteHub};
}

/** Parse `--page <page> [--runtime <name>] [--hubs] [--update]` from CLI args. Rejects `--page hubs`. */
export function parseGotoArgs(argv: readonly string[]): {page?: string; runtime?: string; hubs?: boolean; update?: boolean} | null {
  const hasHubs = argv.includes('--hubs'),
    hasUpdate = argv.includes('--update');
  const at = argv.indexOf('--page');
  const page = at < 0 ? '' : (argv[at + 1] ?? '');
  const validPage = /^[a-z]+$/.test(page) && page !== 'hubs';
  if (!validPage && !hasHubs && !hasUpdate) return null;
  const ri = argv.indexOf('--runtime');
  const runtime = ri < 0 ? '' : (argv[ri + 1] ?? '');
  return {
    ...(validPage ? {page} : {}),
    ...(/^[\w.@-]+$/.test(runtime) ? {runtime} : {}),
    ...(hasHubs ? {hubs: true} : {}),
    ...(hasUpdate ? {update: true} : {}),
  };
}
