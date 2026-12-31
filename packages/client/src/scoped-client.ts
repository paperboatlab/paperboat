// Hub-aware client/transport wrapper (browser-safe: no Node imports).
// Supports `none` (user scope), `local` (`--hub` scoping + canonical lease/session filtering),
// and `remote` (authenticated `/h/<hubId>/api/launcher/*` calls with connectivity tracking).

import {splitWords} from './completion.ts';
import {CliError, type Transport} from './error.ts';
import {isPathWithinRoot, parseRemoteHubUrl, type HubConnectivity, type HubScope} from './hub.ts';
import type {PackageStatus} from './packages.ts';
import {mergeScopedStations, type DiscoveredPstStation, type RawStation, type ScopedStation} from './stations.ts';
import type {App, Command, Lease, RuntimeList, Session} from './types.ts';

export type RemoteFetchFn = (url: string, init?: RequestInit) => Promise<Response>;

export interface ScopedTransportOptions {
  /** Underlying local CLI transport (always used for `none` and `local`). */
  local: Transport;
  /** Initial active hub scope. Defaults to `{kind: 'none'}`. */
  scope?: HubScope;
  /** Fetch implementation for remote hubs (Electron main partition fetch or browser fetch). */
  remoteFetch?: RemoteFetchFn;
  /** Optional local callback to discover `.pst` files inside a local hub folder. */
  listHubPst?: (hubPath: string) => Promise<DiscoveredPstStation[]>;
  /** Called whenever remote connectivity or authRequired changes. */
  onStatus?: (status: ScopedStatus) => void;
}

export interface ScopedStatus {
  connectivity: HubConnectivity;
  authRequired: boolean;
  error?: string;
}

// The commands that take the chosen hub: what it needs and brought, installing a package for it, its sessions.
// A package is installed for the user, so listing, adding and removing take none
const HUB_FLAG_CMDS = new Set(['package status', 'package install', 'runtime ps']);

// A package installed by name is listed in the hub's needs; one from a folder, file or repository takes the hub only
// when it is one of the hub's own packages/
function needsHubFlag(argv: readonly string[], hubPath: string): boolean {
  if (argv.includes('--hub')) return false;
  const two = `${argv[0] ?? ''} ${argv[1] ?? ''}`;
  const from = argv.indexOf('--from');
  if (two === 'package install' && from >= 0 && !isPathWithinRoot(argv[from + 1] ?? '', `${hubPath}/packages`)) return false;
  return HUB_FLAG_CMDS.has(two);
}

export interface ScopedClient {
  getScope(): HubScope;
  setScope(scope: HubScope): void;
  getStatus(): ScopedStatus;
  /** Check remote hub reachability & authentication state (returns available immediately for local/none). */
  checkHealth(signal?: AbortSignal): Promise<ScopedStatus>;
  /** Scoped apps list (machine apps for local/none; server apps + proxied URLs for remote). */
  listApps(signal?: AbortSignal): Promise<App[]>;
  /** Scoped sessions list (filtered canonically to local hub root when local). */
  listSessions(signal?: AbortSignal): Promise<Session[]>;
  /** Scoped stations (built-in + example/package + hub `.pst` when hub is active). A remote hub whose server didn't
   *  answer in time gives what it has and says what is missing to `unanswered`. */
  listStations(signal?: AbortSignal, unanswered?: (words: string) => void): Promise<ScopedStation[]>;
  /** Scoped packages status (with `--hub` for local, `/packages` for remote). */
  getPackages(signal?: AbortSignal): Promise<PackageStatus>;
  /** Scoped runtimes catalog (server catalog for remote, daemon catalog for local/none). */
  listRuntimes(signal?: AbortSignal): Promise<RuntimeList>;
  /** Scoped running instances (filtered canonically to hub root for local; server-filtered for remote). */
  listInstances(signal?: AbortSignal): Promise<Lease[]>;
  /** Scoped console command catalog. */
  listCommands(signal?: AbortSignal): Promise<Command[]>;
  /** Run a command line under the active scope (allowlisted read-only on remote hubs). */
  exec(line: string, opts?: {onLine?: (line: string) => void; json?: boolean; signal?: AbortSignal}): Promise<unknown>;
  /** Underlying Transport view for compatibility with `createClient`. */
  transport: Transport;
}

function aborted(signal?: AbortSignal) {
  if (signal?.aborted) throw new CliError('aborted', 0, {aborted: true});
}

export function createScopedClient(opts: ScopedTransportOptions): ScopedClient {
  let scope: HubScope = opts.scope ?? {kind: 'none'};
  let status: ScopedStatus = {connectivity: 'available', authRequired: false};
  const fetcher: RemoteFetchFn = opts.remoteFetch ?? ((url, init) => fetch(url, init));

  const setStatus = (next: ScopedStatus) => {
    status = next;
    opts.onStatus?.(next);
  };

  function remoteBase(): string {
    if (scope.kind !== 'remote') throw new CliError('no remote hub active', 2);
    const parsed = parseRemoteHubUrl(scope.hub.url);
    if (!parsed) throw new CliError(`invalid remote hub URL: ${scope.hub.url}`, 2);
    return `${parsed.url}/api/launcher`;
  }

  async function remoteJson<T>(path: string, init: RequestInit = {}, signal?: AbortSignal): Promise<T> {
    aborted(signal);
    const url = `${remoteBase()}${path}`;
    let res: Response;
    try {
      res = await fetcher(url, {
        ...init,
        credentials: 'include',
        signal,
        headers: {
          accept: 'application/json',
          ...(init.headers ?? {}),
        },
      });
    } catch (e) {
      if (signal?.aborted) throw new CliError('aborted', 0, {aborted: true});
      const msg = e instanceof Error ? e.message : String(e);
      setStatus({connectivity: 'unavailable', authRequired: false, error: msg});
      throw new CliError(`remote hub unreachable: ${msg}`, 1, {connectivity: 'unavailable'});
    }
    if (res.status === 401) {
      setStatus({connectivity: 'unavailable', authRequired: true, error: 'sign-in required'});
      throw new CliError('sign-in required for remote hub', res.status, {authRequired: true});
    }
    if (!res.ok) {
      let msg = `remote hub error (${res.status})`;
      try {
        const body = (await res.json()) as {error?: string};
        if (body?.error) msg = body.error;
      } catch {
        // ignore non-JSON error bodies
      }
      throw new CliError(msg, res.status);
    }
    setStatus({connectivity: 'available', authRequired: false});
    return (await res.json()) as T;
  }

  function withHubArgs(argv: string[]): string[] {
    if (scope.kind === 'local' && needsHubFlag(argv, scope.hub.path)) {
      return [...argv, '--hub', scope.hub.path];
    }
    return argv;
  }

  const transport: Transport = {
    async call(argv, onLine, json = true, signal, run) {
      aborted(signal);
      if (scope.kind === 'remote') {
        const key = `${argv[0] ?? ''} ${argv[1] ?? ''}`;
        if (key === 'help ' || (argv[0] === 'help' && argv.length === 1))
          return remoteJson('/console/commands', {}, signal).then(r =>
            Array.isArray(r)
              ? r.map(c => ({
                  ...(c as Record<string, unknown>),
                  app: typeof (c as {app?: unknown}).app === 'string' ? (c as {app: string}).app : '',
                  alias: Array.isArray((c as {alias?: unknown}).alias) ? (c as {alias: string[]}).alias : [],
                  tui: Boolean((c as {tui?: unknown}).tui),
                }))
              : r,
          );
        if (key === 'list ') return remoteJson('/list', {}, signal).then(r => (r as {rows?: unknown[]}).rows ?? []);
        if (key === 'app list') return remoteJson('/apps', {}, signal).then(r => (r as {apps?: unknown[]}).apps ?? r);
        if (key === 'session list') return remoteJson('/apps', {}, signal).then(r => (r as {sessions?: unknown[]}).sessions ?? []);
        if (key === 'runtime list') return remoteJson('/runtimes', {}, signal).then(r => (r as {catalog?: unknown}).catalog ?? r);
        if (key === 'runtime ps') return remoteJson('/runtimes', {}, signal).then(r => (r as {instances?: unknown[]}).instances ?? []);
        if (key === 'package status') return remoteJson('/packages', {}, signal).then(r => (r as {status?: unknown}).status ?? r);
        if (key === 'station list') return remoteJson('/stations', {}, signal).then(r => (r as {stations?: unknown[]}).stations ?? r);
        return remoteJson(
          '/console/exec',
          {
            method: 'POST',
            headers: {'content-type': 'application/json'},
            body: JSON.stringify({argv}),
          },
          signal,
        ).then(r => {
          const out = r as {result?: unknown};
          return out && 'result' in out ? out.result : r;
        });
      }
      const res = await opts.local.call(withHubArgs(argv), onLine, json, signal, run);
      if (scope.kind === 'local') {
        const hubPath = scope.hub.path;
        const key = `${argv[0] ?? ''} ${argv[1] ?? ''}`;
        if (key === 'session list' && Array.isArray(res)) {
          return res.filter((s: {project?: string}) => Boolean(s?.project) && isPathWithinRoot(s.project!, hubPath));
        }
        if (key === 'runtime ps' && Array.isArray(res)) {
          return res.filter((l: {project?: string}) => Boolean(l?.project) && isPathWithinRoot(l.project!, hubPath));
        }
      }
      return res;
    },
    stream(argv, onItem) {
      if (scope.kind === 'remote') {
        // Remote hubs poll over HTTP; no direct local daemon event stream.
        return {stop: () => {}, done: Promise.resolve()};
      }
      return opts.local.stream(argv, onItem);
    },
  };

  return {
    getScope: () => scope,
    setScope(next) {
      scope = next;
      if (next.kind === 'remote') setStatus({connectivity: 'connecting', authRequired: false});
      else setStatus({connectivity: 'available', authRequired: false});
    },
    getStatus: () => status,
    async checkHealth(signal) {
      if (scope.kind !== 'remote') {
        const ok: ScopedStatus = {connectivity: 'available', authRequired: false};
        setStatus(ok);
        return ok;
      }
      setStatus({connectivity: 'connecting', authRequired: status.authRequired});
      try {
        const res = await fetcher(`${remoteBase()}/health`, {
          credentials: 'include',
          signal,
          headers: {accept: 'application/json'},
        });
        if (res.status === 401) {
          const next: ScopedStatus = {connectivity: 'unavailable', authRequired: true};
          setStatus(next);
          return next;
        }
        if (res.ok) {
          const next: ScopedStatus = {connectivity: 'available', authRequired: false};
          setStatus(next);
          return next;
        }
        const next: ScopedStatus = {connectivity: 'unavailable', authRequired: false, error: `HTTP ${res.status}`};
        setStatus(next);
        return next;
      } catch (e) {
        if (signal?.aborted) throw new CliError('aborted', 0, {aborted: true});
        const next: ScopedStatus = {
          connectivity: 'unavailable',
          authRequired: false,
          error: e instanceof Error ? e.message : String(e),
        };
        setStatus(next);
        return next;
      }
    },
    async listApps(signal) {
      return (await transport.call(['app', 'list'], undefined, true, signal)) as App[];
    },
    async listSessions(signal) {
      return (await transport.call(['session', 'list'], undefined, true, signal)) as Session[];
    },
    async listStations(signal, unanswered) {
      if (scope.kind === 'remote') {
        const body = await remoteJson<{stations: ScopedStation[]; unanswered?: string}>('/stations', {}, signal);
        if (body.unanswered) unanswered?.(body.unanswered);
        return body.stations ?? [];
      }
      const base = (await opts.local.call(['station', 'list'], undefined, true, signal).catch(() => [])) as RawStation[];
      if (scope.kind === 'local') {
        const pst = opts.listHubPst ? await opts.listHubPst(scope.hub.path) : [];
        return mergeScopedStations(Array.isArray(base) ? base : [], pst, [], {hubActive: true});
      }
      return mergeScopedStations(Array.isArray(base) ? base : [], [], [], {hubActive: false});
    },
    async getPackages(signal) {
      return (await transport.call(['package', 'status'], undefined, true, signal)) as PackageStatus;
    },
    async listRuntimes(signal) {
      return (await transport.call(['runtime', 'list'], undefined, true, signal)) as RuntimeList;
    },
    async listInstances(signal) {
      return (await transport.call(['runtime', 'ps'], undefined, true, signal)) as Lease[];
    },
    async listCommands(signal) {
      return (await transport.call(['help'], undefined, true, signal)) as Command[];
    },
    async exec(line, execOpts = {}) {
      const words = splitWords(line);
      return transport.call(words, execOpts.onLine, execOpts.json ?? true, execOpts.signal);
    },
    transport,
  };
}
