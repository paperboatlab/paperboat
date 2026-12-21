// Launcher API handlers for `apps/share` (`/h/<hubId>/api/launcher/*`):
// - Strict authentication required (caller verifies session before invoking)
// - Zero raw host filesystem paths exposed
// - Strict allowlisted read-only console execution (never arbitrary shell, never escapes hub root)

import {execFile} from 'node:child_process';
import {promisify} from 'node:util';
import {
  discoverHubPstFiles,
  isPathWithinRoot,
  mergeScopedStations,
  readHubOverviewFallback,
  sanitizeHostPaths,
  type HubOverview,
  type RawStation,
  type ScopedStation,
} from '@paperboat/client';

const execFileAsync = promisify(execFile);

export interface LauncherProvider {
  /** Absolute hub root on the server (never sent to remote callers). */
  root?: string;
  /** Optional `paperboat` CLI binary path (defaults to PAPERBOAT_BIN or 'paperboat'). */
  bin?: string;
  /** Optional extra host roots to scrub from payloads (e.g. PAPERBOAT_HOME). */
  scrubRoots?: string[];
  /** Test seam: run a `paperboat` command and return parsed JSON. */
  runCli?: (argv: string[]) => Promise<unknown>;
  /** Test seam: read overview fallback directly. */
  readOverviewFallback?: () => HubOverview;
  /** Test seam: list `.pst` files inside the hub. */
  listStations?: () => Promise<{stations: ScopedStation[]}>;
}

export interface LauncherCommandRule {
  id: string;
  name: string;
  args: string;
  desc: string;
  group: string;
  remoteAllowed: boolean;
}

/** Strict allowlist of read-only hub-scoped commands that remote console/exec may run. */
const ALLOWED_CONSOLE_COMMANDS: readonly {
  match: readonly string[];
  maxExtra: number;
  build: (extra: string[], root?: string) => string[];
}[] = [
  {match: ['help'], maxExtra: 1, build: extra => ['help', ...extra]},
  {match: ['about'], maxExtra: 0, build: () => ['about']},
  {match: ['app', 'list'], maxExtra: 0, build: () => ['app', 'list']},
  {match: ['station', 'list'], maxExtra: 0, build: () => ['station', 'list']},
  {match: ['example', 'list'], maxExtra: 0, build: () => ['example', 'list']},
  {match: ['runtime', 'list'], maxExtra: 0, build: () => ['runtime', 'list']},
  {match: ['runtime', 'ps'], maxExtra: 0, build: (_e, root) => (root ? ['runtime', 'ps', '--hub', root] : ['runtime', 'ps'])},
  {
    match: ['package', 'status'],
    maxExtra: 0,
    build: (_e, root) => (root ? ['package', 'status', '--hub', root] : ['package', 'status']),
  },
  {
    match: ['package', 'check'],
    maxExtra: 0,
    build: (_e, root) => (root ? ['package', 'check', root] : ['package', 'check']),
  },
  {
    match: ['package', 'hub-policy'],
    maxExtra: 0,
    build: (_e, root) => (root ? ['package', 'hub-policy', root] : ['package', 'hub-policy']),
  },
  {
    match: ['hub', 'show'],
    maxExtra: 0,
    build: (_e, root) => (root ? ['hub', 'show', root] : ['hub', 'show']),
  },
];

const SAFE_ARG_RE = /^[a-zA-Z0-9._-]+$/;

export function resolveAllowlistedArgv(rawArgv: unknown, root?: string): string[] | null {
  if (!Array.isArray(rawArgv) || rawArgv.length === 0 || rawArgv.length > 6) return null;
  if (!rawArgv.every((x): x is string => typeof x === 'string' && x.length > 0 && x.length <= 64)) return null;
  const argv = rawArgv.filter(a => a !== '--json');
  if (argv.length === 0) return null;

  for (const rule of ALLOWED_CONSOLE_COMMANDS) {
    if (argv.length < rule.match.length) continue;
    const prefixOk = rule.match.every((w, i) => argv[i] === w);
    if (!prefixOk) continue;
    const extra = argv.slice(rule.match.length);
    if (extra.length > rule.maxExtra) return null;
    if (extra.some(a => !SAFE_ARG_RE.test(a) || a.startsWith('-') || a.includes('..'))) return null;
    if (rule.match[0] === 'package' && (rule.match[1] === 'check' || rule.match[1] === 'hub-policy') && !root) return null;
    if (rule.match[0] === 'hub' && rule.match[1] === 'show' && !root) return null;
    return rule.build(extra, root);
  }
  return null;
}

const DEFAULT_REMOTE_COMMANDS: LauncherCommandRule[] = [
  {
    id: 'paperboat.help',
    name: 'help',
    args: '[<command>]',
    desc: 'List available remote commands',
    group: 'Paperboat',
    remoteAllowed: true,
  },
  {id: 'paperboat.about', name: 'about', args: '', desc: 'Server Paperboat versions', group: 'Paperboat', remoteAllowed: true},
  {id: 'app.list', name: 'app list', args: '', desc: 'Apps installed on this hub server', group: 'Apps', remoteAllowed: true},
  {
    id: 'station.list',
    name: 'station list',
    args: '',
    desc: 'Built-in, package, and hub .pst stations',
    group: 'Stations',
    remoteAllowed: true,
  },
  {id: 'example.list', name: 'example list', args: '', desc: 'Available examples', group: 'Examples', remoteAllowed: true},
  {id: 'runtime.list', name: 'runtime list', args: '', desc: 'Server runtimes catalog', group: 'Runtimes', remoteAllowed: true},
  {id: 'runtime.ps', name: 'runtime ps', args: '', desc: 'Running instances for this hub', group: 'Runtimes', remoteAllowed: true},
  {id: 'package.status', name: 'package status', args: '', desc: 'Hub package status', group: 'Packages', remoteAllowed: true},
  {
    id: 'package.check',
    name: 'package check',
    args: '',
    desc: 'Check packages required by this hub',
    group: 'Packages',
    remoteAllowed: true,
  },
  {
    id: 'package.hub-policy',
    name: 'package hub-policy',
    args: '',
    desc: 'Show hub package inheritance policy',
    group: 'Packages',
    remoteAllowed: true,
  },
  {id: 'hub.show', name: 'hub show', args: '', desc: 'Read-only overview of this hub', group: 'Hubs', remoteAllowed: true},
];

export function createLauncherService(
  hub: {
    id: string;
    name: string;
    base: string;
    ports: {malachite: number};
    token: string;
    apps: {name: string; label: string; opens: string[]}[];
  },
  provider: LauncherProvider = {},
) {
  const bin = provider.bin || process.env.PAPERBOAT_BIN || 'paperboat';
  const scrubRoots = [
    ...(provider.root ? [provider.root] : []),
    ...(provider.scrubRoots ?? []),
    ...(process.env.PAPERBOAT_HOME ? [process.env.PAPERBOAT_HOME] : []),
    ...(process.env.HOME ? [process.env.HOME] : []),
  ];
  const scrub = <T>(v: T): T => sanitizeHostPaths(v, scrubRoots);

  const runCli = async (argv: string[]): Promise<unknown> => {
    if (provider.runCli) return provider.runCli(argv);
    const {stdout} = await execFileAsync(bin, [...argv, '--json'], {
      timeout: 15_000,
      maxBuffer: 4 * 1024 * 1024,
      env: {...process.env, PAPERBOAT_FROM: 'share'},
    });
    return stdout.trim() ? JSON.parse(stdout) : null;
  };

  return {
    async overview(_sessionHeaders: Record<string, string>) {
      if (provider.root) {
        try {
          const fromCli = await runCli(['hub', 'show', provider.root]);
          if (fromCli && typeof fromCli === 'object' && 'fileTypes' in fromCli && 'holds' in fromCli) {
            return scrub(fromCli);
          }
        } catch {
          // Fall back to direct read-only scan if CLI hub show isn't available.
        }
      }
      if (provider.readOverviewFallback) return scrub(provider.readOverviewFallback());
      if (provider.root) return scrub(readHubOverviewFallback(provider.root));
      return scrub({
        hub: {
          id: hub.id,
          name: hub.name,
          locationLabel: hub.name,
          author: '',
          created: '',
          keep: '1y',
          ignore: '',
          schema: 3,
          inheritUser: true,
        },
        holds: {notes: 0, models: 0, runs: 0, media: 0, others: 0, files: 0, bytes: 0},
        fileTypes: {notes: 0, models: 0, runs: 0, media: 0, others: 0},
        recent: [],
      } satisfies HubOverview);
    },

    async apps() {
      const rawApps = await runCli(['app', 'list']).catch(() => []);
      const rawSessions = await runCli(['session', 'list']).catch(() => []);
      const list = Array.isArray(rawApps) ? rawApps : [];
      const apps = list.map(a => {
        const entry = (a && typeof a === 'object' ? a : {}) as Record<string, unknown>;
        const name = String(entry.name ?? '');
        const mounted = hub.apps.some(m => m.name === name);
        const clean = {...entry};
        delete clean.icon; // Never expose raw server filesystem path for icons.
        if (clean.installed && typeof clean.installed === 'object') {
          const inst = clean.installed as Record<string, unknown>;
          clean.installed = {version: String(inst.version ?? ''), from: ''};
        }
        return {
          ...clean,
          ...(mounted ? {launchUrl: `${hub.base}/${name}/`} : {}),
        };
      });
      const sessions = (Array.isArray(rawSessions) ? rawSessions : [])
        .filter((s: {project?: string}) => Boolean(provider.root && s?.project && isPathWithinRoot(s.project, provider.root)))
        .map((s: Record<string, unknown>) => {
          const name = String(s.app ?? '');
          return {
            id: String(s.id ?? ''),
            app: name,
            project: '.',
            port: 0,
            pid: 0,
            url: `${hub.base}/${name}/`,
            log: '',
            started: Number(s.started ?? 0),
          };
        });
      return scrub({hub: {id: hub.id, name: hub.name}, apps, sessions});
    },

    async stations() {
      if (provider.listStations) return scrub(await provider.listStations());
      const base = (await runCli(['station', 'list']).catch(() => [])) as RawStation[];
      const pstFiles = provider.root ? discoverHubPstFiles(provider.root, {includeAbsolutePath: false}) : [];
      const stations = mergeScopedStations(Array.isArray(base) ? base : [], pstFiles, [], {hubActive: true, remote: true});
      return scrub({hub: {id: hub.id, name: hub.name}, stations});
    },

    async packages() {
      const statusArgs = provider.root ? ['package', 'status', '--hub', provider.root] : ['package', 'status'];
      const status = await runCli(statusArgs).catch(() => ({packages: [], loose: [], waiting: [], kinds: []}));
      const checks = provider.root ? await runCli(['package', 'check', provider.root]).catch(() => []) : [];
      return scrub({hub: {id: hub.id, name: hub.name}, status, checks});
    },

    async runtimes() {
      const catalog = await runCli(['runtime', 'list']).catch(() => ({runtimes: [], errors: [], backends: []}));
      const allInstances = (await runCli(provider.root ? ['runtime', 'ps', '--hub', provider.root] : ['runtime', 'ps']).catch(
        () => [],
      )) as Record<string, unknown>[];
      const filtered = (Array.isArray(allInstances) ? allInstances : []).filter(l => {
        if (!provider.root) return false;
        const proj = typeof l?.project === 'string' ? l.project : '';
        return Boolean(proj && isPathWithinRoot(proj, provider.root));
      });
      const instances = filtered.map(l => ({
        ...l,
        project: '.',
        ...(typeof l.deps === 'string' ? {deps: '<server>'} : {}),
        ...(typeof l.work === 'string' ? {work: '<server>'} : {}),
        ...(typeof l.ipc === 'string' ? {ipc: '<server>'} : {}),
      }));
      return scrub({hub: {id: hub.id, name: hub.name}, catalog, instances});
    },

    async consoleCommands() {
      return DEFAULT_REMOTE_COMMANDS.map(c => ({...c, app: '', alias: [] as string[], tui: false}));
    },

    async consoleExec(body: unknown) {
      const rawArgv = body && typeof body === 'object' ? (body as {argv?: unknown}).argv : undefined;
      const argv = resolveAllowlistedArgv(rawArgv, provider.root);
      if (!argv) return {ok: false as const, status: 403, error: 'command is not allowed on a remote hub'};
      try {
        const result = await runCli(argv);
        return {ok: true as const, argv: rawArgv, result: scrub(result)};
      } catch (e) {
        const msg = e instanceof Error ? e.message : String(e);
        return {ok: false as const, status: 500, error: scrub(msg)};
      }
    },
  };
}
