// Launcher API handlers for `apps/share` (`/h/<hubId>/api/launcher/*`):
// - Strict authentication required (caller verifies session before invoking)
// - Zero raw host filesystem paths exposed
// - Strict allowlisted read-only console execution (never arbitrary shell, never escapes hub root)

import {execFile} from 'node:child_process';
import {promisify} from 'node:util';
import {
  discoverHubPstFiles,
  mergeScopedStations,
  sanitizeHostPaths,
  type HubOverview,
  type HubRecentChange,
  type RawStation,
  type ScopedStation,
} from '@paperboat/client';
import {guestAnswers, ListUnread} from './guest.ts';

const execFileAsync = promisify(execFile);

/** How long the gateway waits for a command. The Launcher gives up after 15 s and says it can't reach the hub, so a
 *  command that hangs (a server whose podman does) is left behind well before that, and the answer says which part is
 *  missing. */
const ANSWER_MS = 10_000;
/** What a command that was left behind answers with. */
const LATE = Symbol('late');
const unanswered = (what: string) => `The server's ${what} didn't answer.`;

export interface LauncherProvider {
  /** Absolute hub root on the server (never sent to remote callers). */
  root?: string;
  /** Optional `paperboat` CLI binary path (defaults to PAPERBOAT_BIN or 'paperboat'). */
  bin?: string;
  /** Optional extra host roots to scrub from payloads (e.g. PAPERBOAT_HOME). */
  scrubRoots?: string[];
  /** Test seam: run a `paperboat` command and return parsed JSON. */
  runCli?: (argv: string[]) => Promise<unknown>;
  /** Test seam: list `.pst` files inside the hub. */
  listStations?: () => Promise<{stations: ScopedStation[]}>;
  /** Test seam: how long a command is waited for. */
  answerMs?: number;
}

export interface LauncherCommandRule {
  id: string;
  name: string;
  args: string;
  desc: string;
  group: string;
  remoteAllowed: boolean;
}

/**
 * Strict allowlist of read-only hub-scoped commands that remote console/exec may run, each with what a guest gets of the CLI's
 * answer (guest.ts).
 */
const ALLOWED_CONSOLE_COMMANDS: readonly {
  match: readonly string[];
  maxExtra: number;
  build: (extra: string[], root?: string) => string[];
  answer: (guest: ReturnType<typeof guestAnswers>, raw: unknown, hubName: string, host: boolean) => unknown;
}[] = [
  // these commands, never the CLI's own help, which has the commands of the host's apps too: `raw` is the word asked for
  {match: ['help'], maxExtra: 1, build: extra => ['help', ...extra], answer: (_g, raw) => helpFor(raw)},
  {match: ['about'], maxExtra: 0, build: () => ['about'], answer: (guest, raw) => guest.about(raw)},
  {match: ['app', 'list'], maxExtra: 0, build: () => ['app', 'list'], answer: (guest, raw) => guest.apps(raw)},
  {match: ['station', 'list'], maxExtra: 0, build: () => ['station', 'list'], answer: (guest, raw) => guest.stations(raw)},
  {match: ['example', 'list'], maxExtra: 0, build: () => ['example', 'list'], answer: (guest, raw) => guest.examples(raw)},
  {match: ['runtime', 'list'], maxExtra: 0, build: () => ['runtime', 'list'], answer: (guest, raw) => guest.runtimes(raw)},
  {
    match: ['runtime', 'ps'],
    maxExtra: 0,
    build: (_e, root) => (root ? ['runtime', 'ps', '--hub', root] : ['runtime', 'ps']),
    answer: (guest, raw) => guest.instances(raw),
  },
  {
    match: ['package', 'status'],
    maxExtra: 0,
    build: (_e, root) => (root ? ['package', 'status', '--hub', root] : ['package', 'status']),
    answer: (guest, raw) => guest.packages(raw),
  },
  {
    match: ['package', 'check'],
    maxExtra: 0,
    build: (_e, root) => (root ? ['package', 'check', root] : ['package', 'check']),
    answer: (guest, raw) => guest.checks(raw),
  },
  {
    match: ['hub', 'show'],
    maxExtra: 0,
    build: (_e, root) => (root ? ['hub', 'show', root] : ['hub', 'show']),
    // as the overview: the settings and what the hub holds, none of where it is
    answer: (_g, raw, hubName, host) => toGuestOverview(raw, hubName, host) ?? {},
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
    if (rule.match[0] === 'package' && rule.match[1] === 'check' && !root) return null;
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
  {id: 'hub.show', name: 'hub show', args: '', desc: 'Read-only overview of this hub', group: 'Hubs', remoteAllowed: true},
];

const remoteHelp = () => DEFAULT_REMOTE_COMMANDS.map(c => ({...c, app: '', alias: [] as string[], tui: false}));

/** `help`, `help about`, `help package`: those commands, or a refusal when a remote hub has none of that name. */
function helpFor(word: unknown) {
  const all = remoteHelp();
  if (word === undefined) return all;
  const said = all.find(c => c.name === word) ?? all.filter(c => c.name.split(' ')[0] === word);
  if (Array.isArray(said) && !said.length) throw Error('no such command');
  return said;
}

const CATEGORIES = ['notes', 'models', 'runs', 'media', 'others'] as const;
const KEEPS = ['90d', '1y', 'always'] as const;

/**
 * What a guest is told of a hub's overview, from the CLI's answer (`paperboat hub show --json`: the host's own view, with the
 * folder in `path`, `shown` and `locationLabel`): the settings, the totals and the recent files, field by field.
 * Nothing else is passed on, so a field the CLI grows later is not a path leaked by default. The hub is named by its name.
 * Its author, the name of the server's user where the hub was made there, is for the host alone.
 */
export function toGuestOverview(raw: unknown, hubName: string, host = false): HubOverview | null {
  if (!raw || typeof raw !== 'object') return null;
  const o = raw as Record<string, unknown>;
  const meta = (o.hub && typeof o.hub === 'object' ? o.hub : o) as Record<string, unknown>;
  const obj = (v: unknown) => (v && typeof v === 'object' ? (v as Record<string, unknown>) : null);
  const holds = obj(o.holds);
  const types = obj(o.fileTypes);
  if (!holds || !types) return null;
  const count = (v: unknown) => (typeof v === 'number' && Number.isFinite(v) && v >= 0 ? v : 0);
  const text = (v: unknown) => (typeof v === 'string' ? v : '');
  const keep = (KEEPS as readonly unknown[]).includes(meta.keep) ? (meta.keep as (typeof KEEPS)[number]) : 'always';
  const recent: HubRecentChange[] = [];
  for (const r of Array.isArray(o.recent) ? o.recent : []) {
    const row = obj(r);
    if (!row || typeof row.path !== 'string') continue;
    const category = (CATEGORIES as readonly unknown[]).includes(row.category) ? (row.category as HubRecentChange['category']) : 'others';
    recent.push({path: row.path, category, modifiedAt: text(row.modifiedAt), size: count(row.size)});
  }
  return {
    hub: {
      id: text(meta.id),
      name: text(meta.name) || hubName,
      locationLabel: hubName,
      author: host ? text(meta.author) : '',
      created: text(meta.created),
      keep,
      ignore: text(meta.ignore),
      schema: count(meta.schema),
    },
    holds: {
      notes: count(holds.notes),
      runs: count(holds.runs),
      models: count(holds.models),
      files: count(holds.files),
      bytes: count(holds.bytes),
    },
    fileTypes: {
      notes: count(types.notes),
      models: count(types.models),
      runs: count(types.runs),
      media: count(types.media),
      others: count(types.others),
    },
    recent,
  };
}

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
  // the hub's own folder is `.` and what is in it relative to it; every other place on this server is `<server>`
  const scrub = <T>(v: T): T => sanitizeHostPaths(v, scrubRoots, provider.root ? [provider.root] : []);

  const runCli = async (argv: string[]): Promise<unknown> => {
    if (provider.runCli) return provider.runCli(argv);
    const {stdout} = await execFileAsync(bin, [...argv, '--json'], {
      timeout: provider.answerMs ?? ANSWER_MS,
      maxBuffer: 4 * 1024 * 1024,
      env: {...process.env, PAPERBOAT_FROM: 'share'},
    });
    return stdout.trim() ? JSON.parse(stdout) : null;
  };

  /** The CLI's answer, null when it gave none, LATE when it was still at it. */
  const ask = (argv: string[]) => runCli(argv).catch(e => ((e as {killed?: boolean}).killed ? LATE : null));
  /** What a guest may know now, read again for every answer: a package may have come or gone. */
  const known = async () => guestAnswers(await ask(['list', '--guest', provider.root ?? '']), hub.apps, provider.root);

  return {
    // `hub show` alone counts a hub's files: when it can't, that is said, never a hub with nothing in it
    async overview(host = false) {
      const guest = provider.root ? toGuestOverview(await ask(['hub', 'show', provider.root]), hub.name, host) : null;
      if (!guest) throw new ListUnread();
      return scrub(guest);
    },

    async apps() {
      const [guest, rawApps, rawSessions] = await Promise.all([known(), ask(['app', 'list']), ask(['session', 'list'])]);
      const sessions = guest.sessions(rawSessions).map(s => {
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
      // which apps the hub shares is known without `app list`: when that fails they are still named, only with less about each
      const list = Array.isArray(rawApps)
        ? guest.apps(rawApps)
        : hub.apps.map(({name, label}) => ({name, label, description: '', installed: {version: '', from: ''}, runtimes: [], repo: ''}));
      const apps = list.map((a: Record<string, unknown>) => ({
        ...a,
        sessions: sessions.filter(s => s.app === a.name).length,
        ...(hub.apps.some(m => m.name === a.name) ? {launchUrl: `${hub.base}/${a.name}/`} : {}),
      }));
      return scrub({hub: {id: hub.id, name: hub.name}, apps, sessions});
    },

    async stations() {
      if (provider.listStations) return scrub(await provider.listStations());
      const [guest, raw] = await Promise.all([known(), ask(['station', 'list'])]);
      const pstFiles = provider.root ? discoverHubPstFiles(provider.root, {includeAbsolutePath: false}) : [];
      const base = guest.stations(raw) as unknown as RawStation[];
      const stations = mergeScopedStations(base, pstFiles, [], {hubActive: true, remote: true});
      // the hub's own .pst files are read here, so they are shown whatever the command does
      return scrub({hub: {id: hub.id, name: hub.name}, stations, ...(raw === LATE ? {unanswered: unanswered('stations')} : {})});
    },

    async packages() {
      const [guest, status, checks] = await Promise.all([
        known(),
        ask(provider.root ? ['package', 'status', '--hub', provider.root] : ['package', 'status']),
        provider.root ? ask(['package', 'check', provider.root]) : [],
      ]);
      if (status === LATE) throw new ListUnread(unanswered('packages'));
      return scrub({
        hub: {id: hub.id, name: hub.name},
        status: {hub: {id: hub.id, name: hub.name}, ...guest.packages(status)},
        checks: guest.checks(checks),
      });
    },

    async list() {
      return scrub({rows: (await known()).list()});
    },

    async runtimes() {
      const [guest, catalog, instances] = await Promise.all([
        known(),
        ask(['runtime', 'list']),
        ask(provider.root ? ['runtime', 'ps', '--hub', provider.root] : ['runtime', 'ps']),
      ]);
      // an empty list of either would say the server has none, or runs none
      if (catalog === LATE || instances === LATE) throw new ListUnread(unanswered('runtimes'));
      return scrub({hub: {id: hub.id, name: hub.name}, catalog: guest.runtimes(catalog), instances: guest.instances(instances)});
    },

    async consoleCommands() {
      return remoteHelp();
    },

    async consoleExec(body: unknown, host = false) {
      const rawArgv = body && typeof body === 'object' ? (body as {argv?: unknown}).argv : undefined;
      const argv = resolveAllowlistedArgv(rawArgv, provider.root);
      if (!argv) return {ok: false as const, status: 403, error: 'command is not allowed on a remote hub'};
      const rule = ALLOWED_CONSOLE_COMMANDS.find(r => r.match.every((w, i) => argv[i] === w))!;
      try {
        const [guest, raw] = await Promise.all([known(), argv[0] === 'help' ? argv[1] : runCli(argv)]);
        return {ok: true as const, argv: rawArgv, result: scrub(rule.answer(guest, raw, hub.name, host))};
      } catch (e) {
        // not why: Node's words name the program's folder on this server, and the command's own may name the hub's (#752)
        const late = (e as {killed?: boolean}).killed;
        const how = late ? "didn't answer" : 'failed';
        return {ok: false as const, status: late ? 502 : 500, error: `paperboat ${(rawArgv as string[]).join(' ')} ${how} on the server`};
      }
    },
  };
}
