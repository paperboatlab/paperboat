// Shared hub scoping types, constants, and URL/origin helpers (browser-safe: no Node imports).

/** Single unified hidden hub metadata directory. */
export const HUB_META_DIR = '.paperboat';
export const HUB_TOML_NAME = 'hub.toml';

export type HubConnectivity = 'available' | 'connecting' | 'unavailable';

export interface LocalHubRef {
  id: string;
  name: string;
  path: string;
  place?: string;
}

export interface RemoteHubConnection {
  id: string;
  /** Canonical remote hub URL ending at /h/<hubId> (no trailing slash). */
  url: string;
  hubId: string;
  name: string;
  lastConnectedAt: string;
}

export type RecentHubEntry =
  | {kind: 'local'; id: string; name: string; path: string; lastConnectedAt: string}
  | {kind: 'remote'; id: string; name: string; url: string; hubId: string; lastConnectedAt: string};

export type HubScope = {kind: 'none'} | {kind: 'local'; hub: LocalHubRef} | {kind: 'remote'; hub: RemoteHubConnection};

export interface HubState {
  active: HubScope;
  remoteHubs: RemoteHubConnection[];
  recent: RecentHubEntry[];
}

export const MAX_RECENT_HUBS = 6;

export const emptyHubState = (): HubState => ({
  active: {kind: 'none'},
  remoteHubs: [],
  recent: [],
});

export interface HubMetadata {
  id: string;
  name: string;
  locationLabel: string;
  author: string;
  created: string;
  keep: '90d' | '1y' | 'always';
  ignore: string;
  schema: number;
}

export type HubFileCategory = 'notes' | 'models' | 'runs' | 'media' | 'others';

export interface HubFileTypes {
  notes: number;
  models: number;
  runs: number;
  media: number;
  others: number;
}

export interface HubRecentChange {
  path: string;
  category: HubFileCategory;
  modifiedAt: string;
  size: number;
}

export interface HubOverview {
  hub: HubMetadata;
  /** The totals line: .md files, runs (each folder straight under runs/), .mo, .psf and .pst files, files and bytes. */
  holds: {notes: number; runs: number; models: number; files: number; bytes: number};
  fileTypes: HubFileTypes;
  recent: HubRecentChange[];
}

export interface ParsedRemoteHubUrl {
  origin: string;
  hubId: string;
  /** Normalized URL: `<origin>/h/<hubId>` */
  url: string;
  /** Base path: `/h/<hubId>` */
  basePath: string;
}

const LOOPBACK_HOSTS = new Set(['127.0.0.1', 'localhost', '[::1]']);

export function isLoopbackHost(hostname: string): boolean {
  return LOOPBACK_HOSTS.has(hostname.toLowerCase());
}

/**
 * A host that only the computer's own network reaches: this computer, a name of the network (`server.local`), or a private
 * or link-local address. A hub shared on such a network alone is had over plain http.
 */
export function isLocalNetworkHost(hostname: string): boolean {
  const host = hostname.toLowerCase();
  if (isLoopbackHost(host) || /\.local\.?$/.test(host) || /^\[(f[cd][0-9a-f]{2}|fe[89ab][0-9a-f]):/.test(host)) return true;
  const ip = /^(\d{1,3})\.(\d{1,3})\.(\d{1,3})\.(\d{1,3})$/.exec(host);
  if (!ip) return false;
  const [a, b] = [Number(ip[1]), Number(ip[2])];
  return a === 10 || a === 127 || (a === 172 && b >= 16 && b < 32) || (a === 192 && b === 168) || (a === 169 && b === 254);
}

/** Whether `raw` is a plain http address that only https would do for: one outside the computer's own network. */
export function needsHttps(raw: string): boolean {
  try {
    const u = new URL(raw.trim());
    return u.protocol === 'http:' && !isLocalNetworkHost(u.hostname);
  } catch {
    return false;
  }
}

/**
 * Parse and validate a pasted remote hub URL such as:
 * - `http://127.0.0.1:30470/h/<hubId>`
 * - `https://lab.example.org/h/<hubId>/`
 * Rejects http off the local network, credentials in URLs, and invalid hub IDs.
 */
export function parseRemoteHubUrl(raw: string): ParsedRemoteHubUrl | null {
  let u: URL;
  try {
    u = new URL(raw.trim());
  } catch {
    return null;
  }
  if (u.username || u.password) return null;
  if (u.protocol !== 'https:' && !(u.protocol === 'http:' && isLocalNetworkHost(u.hostname))) return null;
  const m = /^\/h\/([a-zA-Z0-9_-]{1,64})(?:\/.*)?$/.exec(u.pathname);
  if (!m) return null;
  const hubId = m[1];
  const basePath = `/h/${hubId}`;
  return {
    origin: u.origin,
    hubId,
    url: `${u.origin}${basePath}`,
    basePath,
  };
}

/** Electron session partition for isolating a remote hub's cookies and storage. */
export function remoteHubPartition(id: string): string {
  const safe = id.replace(/[^a-zA-Z0-9_-]/g, '_');
  return `persist:remote-hub-${safe}`;
}

/**
 * Check whether `targetUrl` belongs to one of the saved remote hubs (exact origin match
 * and scoped under `/h/<hubId>/` or equal to `/h/<hubId>`).
 */
export function matchSavedRemoteHub(targetUrl: string, saved: readonly RemoteHubConnection[]): RemoteHubConnection | null {
  let target: URL;
  try {
    target = new URL(targetUrl);
  } catch {
    return null;
  }
  if (target.username || target.password) return null;
  if (target.protocol !== 'https:' && !(target.protocol === 'http:' && isLocalNetworkHost(target.hostname))) return null;
  for (const hub of saved) {
    const parsed = parseRemoteHubUrl(hub.url);
    if (!parsed) continue;
    if (target.origin !== parsed.origin) continue;
    if (target.pathname === parsed.basePath || target.pathname.startsWith(`${parsed.basePath}/`)) return hub;
  }
  return null;
}

/** True when `candidate` equals `root` or lies strictly inside `root` (normalized POSIX separators). */
export function isPathWithinRoot(candidate: string, root: string): boolean {
  if (!candidate || !root) return false;
  const norm = (p: string) => p.replace(/\\/g, '/').replace(/\/+$/, '');
  const c = norm(candidate);
  const r = norm(root);
  if (!c || !r) return false;
  return c === r || c.startsWith(`${r}/`);
}

/** Record or bump a hub in the bounded recent-hubs list (newest first, max 6). */
export function withRecentHub(list: readonly RecentHubEntry[], entry: RecentHubEntry, limit = MAX_RECENT_HUBS): RecentHubEntry[] {
  const same = (x: RecentHubEntry) =>
    x.kind === entry.kind &&
    (x.kind === 'local' ? entry.kind === 'local' && x.id === entry.id : entry.kind === 'remote' && x.url === entry.url);
  return [entry, ...list.filter(x => !same(x))].slice(0, limit);
}

/**
 * Recursively remove or redact raw host filesystem path strings from JSON payloads
 * returned by the remote gateway (`apps/share`). A path under one of `relativeTo` (default: any of `roots`, the hub's folder) is
 * given relative to it; every other path under a root, and a home-relative one (`~/Documents/…`), becomes `<server>`: what lies
 * beside the hub is nobody's but the server's.
 */
export function sanitizeHostPaths<T>(value: T, roots: readonly string[], relativeTo: readonly string[] = roots): T {
  const clean = (list: readonly string[]) =>
    list
      .filter(r => typeof r === 'string' && r.length > 1)
      .map(r => r.replace(/\/+$/, ''))
      .sort((a, b) => b.length - a.length);
  const cleanRoots = clean(roots);
  const within = new Set(clean(relativeTo));
  const scrubString = (s: string): string => {
    let out = s;
    for (const r of cleanRoots) {
      if (out === r) return within.has(r) ? '.' : '<server>';
      if (within.has(r)) {
        if (out.startsWith(`${r}/`)) out = out.slice(r.length + 1);
        else out = out.split(r).join('<server>');
      } else {
        // beside the hub: the place and what follows it up to the end of the path, never a part of it
        out = out.replace(new RegExp(`${r.replace(/[.*+?^${}()|[\]\\]/g, '\\$&')}(?:/[^\\s)"',;]*)?`, 'g'), '<server>');
      }
    }
    // `~/x` as a command prints a folder under the home of whoever runs it
    out = out.replace(/(^|[\s("'=:])~(?:\/[^\s)"',;]*)?(?=$|[\s)"',;:])/g, '$1<server>');
    if (/^(\/(home|Users|root|var|tmp|opt|usr)\/|[A-Za-z]:\\)/.test(out)) return '<server>';
    return out;
  };
  const walk = (v: unknown): unknown => {
    if (typeof v === 'string') return scrubString(v);
    if (Array.isArray(v)) return v.map(walk);
    if (v && typeof v === 'object') {
      const out: Record<string, unknown> = {};
      for (const [k, val] of Object.entries(v)) out[k] = walk(val);
      return out;
    }
    return v;
  };
  return walk(value) as T;
}
