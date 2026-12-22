// The client: state, jobs and every action, for the Launcher and the TUI alike. An action is a
// command line, run as the CLI's own words (`app install malachite` → `paperboat app install
// malachite --json`); the client knows no command by name: the registry comes from the CLI.

import {findCommand, splitWords} from './completion.ts';
import type {App, Command, Lease, RuntimeEvent, RuntimeList, Session} from './types.ts';
import {CliError, type Transport} from './error.ts';
import {isPackageEvent, type PackageStatus} from './packages.ts';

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
  /** Why a list could not be refreshed, by list. */
  errors: Partial<Record<'commands' | 'apps' | 'sessions' | 'runtimes' | 'instances' | 'packages', string>>;
}

/** The jobs kept: the newest, and every one still running. */
export const MAX_JOBS = 200;
/** watch(): the first wait before following an ended event stream again, and the longest. */
export const WATCH_RETRY_MS = 2000,
  WATCH_RETRY_MAX_MS = 60_000;

export const emptyState = (): State => ({
  commands: [],
  apps: [],
  sessions: [],
  runtimes: null,
  instances: [],
  packages: null,
  events: [],
  jobs: [],
  errors: {},
});

export interface Client {
  getState(): State;
  subscribe(listener: () => void): () => void;
  /** Re-read the lists; `runtimes` too (it starts paperboatd if it is not running); `instances`: only the running instances;
   * `packages`: what is installed (read again on its own once asked, after each packages event and job); `check`: the apps'
   * releases are asked of GitHub again (`app list --refresh`: the Launcher on open, and Check for update), else the
   * CLI's list under an hour old is taken, as a poll does. */
  refresh(opts?: {runtimes?: boolean; instances?: boolean; packages?: boolean; check?: boolean}): Promise<void>;
  /** Run a command line; resolves with the finished job (failed jobs resolve too), after the lists are read again.
   * `text`: the result is the CLI's own words (a terminal shows them as they are). `onDone`: called with the finished
   * job at once, before those lists (`app list` may wait on GitHub for a minute): what must follow the job, such as a
   * window for the session it started, is not held up by them (pb#648). */
  run(line: string, opts?: {text?: boolean; onDone?: (job: Job) => void; signal?: AbortSignal}): Promise<Job>;
  /** A command line's JSON, as a poll asks it: no job, no refresh after. Throws the CLI's error. */
  query(line: string, opts?: {signal?: AbortSignal}): Promise<unknown>;
  /** Follow paperboatd's events: instances refresh on each. A stream that ends (paperboatd restarted, or dropped it
   * as stalled) is followed again. Returns stop. */
  watch(): () => void;
}

export function createClient(t: Transport): Client {
  let state = emptyState();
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

  const load = async <K extends keyof State['errors']>(key: K, argv: string[], pick: (j: unknown) => State[K]) => {
    try {
      const value = pick(await t.call(argv));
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
      await Promise.all([
        load('commands', ['help'], j => j as Command[]),
        load('apps', ['app', 'list', ...(opts.check ? ['--refresh'] : [])], j => j as App[]),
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
      const job: Job = {id, line, command: found?.cmd.id ?? '', state: 'running', output: [], started: Date.now()};
      set(s => ({jobs: capped([...s.jobs, job])}));
      try {
        const result = await t.call(
          words,
          l => set(s => ({jobs: s.jobs.map(j => (j.id === id ? {...j, output: [...j.output, l]} : j))})),
          !opts.text,
          opts.signal,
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
