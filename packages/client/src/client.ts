// The client: state, jobs and every action, for the Launcher and the TUI alike. An action is a
// command line, run as the CLI's own words (`app install malachite` → `paperboat app install
// malachite --json`); the client knows no command by name: the registry comes from the CLI.

import {findCommand, splitWords} from './completion.ts';
import type {App, Command, Lease, RuntimeEvent, RuntimeList, Session} from './types.ts';
import {CliError, type Transport} from './error.ts';
import {isPackageEvent, type PackageStatus} from './packages.ts';
import {takeLines, type ConsoleLine} from './console.ts';

export interface Job {
  id: number;
  line: string;
  /** The registry command it runs, "" for a line no command matched. */
  command: string;
  state: 'running' | 'done' | 'failed';
  /** Progress lines as they come (the CLI's stderr). */
  output: string[];
  result?: unknown;
  error?: string;
  /** For an unknown word an app adds: the app to install. */
  app?: string;
  /** What a failure's JSON says beside its error (`update --install`'s `cancelled`). */
  extra?: Record<string, unknown>;
  /** What the CLI got as PAPERBOAT_RUN, which its Console lines carry back. */
  tag?: string;
  started: number;
  ended?: number;
}

export interface State {
  commands: Command[];
  apps: App[];
  sessions: Session[];
  runtimes: RuntimeList | null;
  instances: Lease[];
  /** What is installed for you (`package status`); null until asked (refresh with `packages`). */
  packages: PackageStatus | null;
  /** The newest last, at most 200. */
  events: RuntimeEvent[];
  jobs: Job[];
  /** What Paperboat did on this computer, the oldest first, as followConsole() hears it. */
  console: ConsoleLine[];
  /** The following of the Console's lines that is on now, counted; and when the Console was last cleared. */
  consoleStream: number;
  consoleCleared: number;
  /** Why a list could not be refreshed, by list. */
  errors: Partial<Record<'commands' | 'apps' | 'sessions' | 'runtimes' | 'instances' | 'packages', string>>;
}

/** The jobs kept: the newest, and every one still running. */
export const MAX_JOBS = 200;
/** watch(): the first wait before following an ended event stream again, and the longest. */
export const WATCH_RETRY_MS = 2000,
  WATCH_RETRY_MAX_MS = 60_000;
/** followConsole(): how long lines are gathered before they are taken in, so that a flood draws the Console a few times. */
export const CONSOLE_FLUSH_MS = 50;

export const emptyState = (): State => ({
  commands: [],
  apps: [],
  sessions: [],
  runtimes: null,
  instances: [],
  packages: null,
  events: [],
  jobs: [],
  console: [],
  consoleStream: 0,
  consoleCleared: 0,
  errors: {},
});

export interface Client {
  getState(): State;
  subscribe(listener: () => void): () => void;
  /** Re-read the lists; `runtimes` too (it starts paperboatd if it is not running); `instances`: only the running instances;
   * `packages`: what is installed (read again on its own once asked, after each packages event and job); `check`: the apps'
   * releases are asked of GitHub again (`app list --refresh`: the Launcher on open, and Check for update), else the
   * CLI's list under an hour old is taken, as a poll does. A client of this computer takes what is kept, however old,
   * and doesn't wait for that list; `kept`: that alone, for a `check` to follow. */
  refresh(opts?: {runtimes?: boolean; instances?: boolean; packages?: boolean; check?: boolean; kept?: boolean}): Promise<void>;
  /** Run a command line; resolves with the finished job (failed jobs resolve too), after the lists are read again.
   * `text`: the result is the CLI's own words (a terminal shows them as they are). `onDone`: called with the finished
   * job at once, before those lists (`app list` may wait on GitHub for a minute): what must follow the job, such as a
   * window for the session it started, is not held up by them (pb#648). */
  run(line: string, opts?: {text?: boolean; onDone?: (job: Job) => void; signal?: AbortSignal; tag?: string}): Promise<Job>;
  /** A command line's JSON, as a poll asks it: no job, no refresh after. Throws the CLI's error. */
  query(line: string, opts?: {signal?: AbortSignal}): Promise<unknown>;
  /** Follow paperboatd's events: instances refresh on each. A stream that ends (paperboatd restarted, or dropped it
   * as stalled) is followed again. Returns stop. */
  watch(): () => void;
  /** Follow what Paperboat does on this computer, whoever started it: `state.console`, from the last 500 lines paperboatd
   *  keeps. Followed again when the stream ends. Returns stop. */
  followConsole(): () => void;
  /** Show none of what there is now. */
  clearConsole(): void;
}

/** `app list` as this computer has it, never the network (paperboat#994). A CLI older than this doesn't know `--kept`
 *  and is asked as before. */
export const keptApps = (call: (argv: string[]) => Promise<unknown>) => call(['app', 'list', '--kept']).catch(() => call(['app', 'list']));

/** `computer`: the client of this computer, not of a remote hub: its apps show from what is kept, and the network is asked
 *  after. `from`: the lists it starts with. */
export function createClient(t: Transport, {computer = false, from = {}}: {computer?: boolean; from?: Partial<State>} = {}): Client {
  let state = {...emptyState(), ...from};
  const listeners = new Set<() => void>();
  let nextJob = 1;
  const set = (patch: Partial<State> | ((s: State) => Partial<State>)) => {
    state = {...state, ...(typeof patch === 'function' ? patch(state) : patch)};
    for (const l of listeners) l();
  };
  const setJob = (id: number, patch: Partial<Job>) => set(s => ({jobs: s.jobs.map(j => (j.id === id ? {...j, ...patch} : j))}));
  // the oldest finished ones go first; a running one stays until it ends
  const capped = (jobs: Job[]) => {
    let over = jobs.length - MAX_JOBS;
    return over <= 0 ? jobs : jobs.filter(j => j.state === 'running' || over-- <= 0);
  };

  const load = async <K extends keyof State['errors']>(
    key: K,
    argv: string[],
    pick: (j: unknown) => State[K],
    ask = () => t.call(argv),
  ) => {
    try {
      const value = pick(await ask());
      set(s => ({[key]: value, errors: {...s.errors, [key]: undefined}}) as Partial<State>);
    } catch (e) {
      set(s => ({errors: {...s.errors, [key]: (e as Error).message}}));
    }
  };

  const refreshInstances = () => load('instances', ['runtime', 'ps'], j => j as Lease[]);
  const refreshPackages = () => load('packages', ['package', 'status'], j => j as PackageStatus);

  const client: Client = {
    getState: () => state,
    subscribe(l) {
      listeners.add(l);
      return () => listeners.delete(l);
    },
    async refresh(opts = {}) {
      const argv = ['app', 'list', ...(opts.check ? ['--refresh'] : [])];
      const pick = (j: unknown) => j as App[];
      const apps = async () => {
        if (opts.check || !computer) return load('apps', argv, pick);
        await load('apps', argv, pick, () => keptApps(a => t.call(a)));
        // the network after what is here, not waited for: a connection may hang for as long as it likes
        if (!opts.kept) void load('apps', argv, pick);
      };
      await Promise.all([
        load('commands', ['help'], j => j as Command[]),
        apps(),
        load('sessions', ['session', 'list'], j => j as Session[]),
        ...(opts.runtimes ? [load('runtimes', ['runtime', 'list'], j => j as RuntimeList)] : []),
        ...(opts.runtimes || opts.instances ? [refreshInstances()] : []),
        ...(opts.packages ? [refreshPackages()] : []),
      ]);
    },
    async run(line, opts = {}) {
      const words = splitWords(line);
      const found = findCommand(state.commands, words);
      const id = nextJob++;
      const job: Job = {id, line, command: found?.cmd.id ?? '', state: 'running', output: [], started: Date.now(), tag: opts.tag};
      set(s => ({jobs: capped([...s.jobs, job])}));
      try {
        const result = await t.call(
          words,
          l => set(s => ({jobs: s.jobs.map(j => (j.id === id ? {...j, output: [...j.output, l]} : j))})),
          !opts.text,
          opts.signal,
          opts.tag,
        );
        setJob(id, {state: 'done', result, ended: Date.now()});
      } catch (e) {
        const extra = e instanceof CliError ? e.extra : undefined;
        const app = typeof extra?.app === 'string' ? extra.app : undefined;
        setJob(id, {state: 'failed', error: (e as Error).message, app, extra, ended: Date.now()});
      }
      const done = state.jobs.find(j => j.id === id)!;
      opts.onDone?.(done);
      // ponytail: every list after every job; narrow it by command group if it ever shows
      await client.refresh({runtimes: state.runtimes !== null, packages: state.packages !== null});
      return done;
    },
    query: (line, opts) => t.call(splitWords(line), undefined, true, opts?.signal),
    clearConsole: () => set({consoleCleared: Date.now()}),
    followConsole() {
      let stopped = false,
        s: ReturnType<Transport['stream']>,
        again: ReturnType<typeof setTimeout> | undefined,
        soon: ReturnType<typeof setTimeout> | undefined,
        heard: ConsoleLine[] = [],
        delay = WATCH_RETRY_MS;
      const take = () => {
        soon = undefined;
        const more = heard;
        heard = [];
        set(st => ({console: takeLines(st.console, more)}));
      };
      const follow = () => {
        const stream = state.consoleStream + 1;
        set({consoleStream: stream});
        s = t.stream(['runtime', 'events', '--console'], item => {
          const line = item as ConsoleLine & {event?: string};
          if (line.event !== 'console.line') return; // a paperboatd from before keeps none, and sends its events
          delay = WATCH_RETRY_MS;
          heard.push({...line, stream});
          soon ??= setTimeout(take, CONSOLE_FLUSH_MS);
        });
        void s.done.then(() => {
          if (stopped) return;
          set(st => ({consoleStream: st.consoleStream + 1})); // what was running is no longer heard of
          again = setTimeout(follow, delay);
          delay = Math.min(delay * 2, WATCH_RETRY_MAX_MS);
        });
      };
      follow();
      return () => {
        stopped = true;
        clearTimeout(again);
        clearTimeout(soon);
        s.stop();
      };
    },
    watch() {
      let stopped = false,
        s: ReturnType<Transport['stream']>,
        again: ReturnType<typeof setTimeout> | undefined;
      // 2 s after it ends, twice that after each end with no event between (paperboatd failing to start), up to a minute
      let delay = WATCH_RETRY_MS;
      const follow = () => {
        s = t.stream(['runtime', 'events'], item => {
          delay = WATCH_RETRY_MS;
          set(st => ({events: [...st.events, item as RuntimeEvent].slice(-200)}));
          if (isPackageEvent(item as RuntimeEvent)) void (state.packages !== null && refreshPackages());
          else void refreshInstances();
        });
        void s.done.then(() => {
          if (stopped) return;
          again = setTimeout(() => (void refreshInstances(), follow()), delay);
          delay = Math.min(delay * 2, WATCH_RETRY_MAX_MS);
        });
      };
      follow();
      return () => {
        stopped = true;
        clearTimeout(again);
        s.stop();
      };
    },
  };
  return client;
}
