// What the paperboat CLI prints with --json (src/cli/main.cpp): the daemon's objects unchanged
// (docs/control.md) and the CLI's own for apps and sessions. The contract test (test/cli.test.ts)
// runs the real binary against these.

/** One registry command, as `paperboat help --json` lists it (commands.toml plus installed apps'). */
export interface Command {
  id: string;
  /** The words after `paperboat`; the TUI's `/<name>`. */
  name: string;
  /** Usage: `<required>`, `[optional]`, `a|b`, `--flag <value>`. */
  args: string;
  desc: string;
  group: string;
  /** The installed app it came with; "" for the platform's own. */
  app: string;
  alias: string[];
  /** The TUI's own (clear, quit): not a CLI command. */
  tui: boolean;
}

/** A newer version in an index that waits for a newer Paperboat than the one here. */
export interface Waits {
  version: string;
  /** The Paperboat it needs. */
  paperboat: string;
  /** The sentence the CLI says of it. */
  words: string;
  /** The app it needs newer than the one here (`paperboat` is then "", unless that app version needs a newer Paperboat first): its name. */
  app?: string;
  /** The version that is taken meanwhile; null: none in the index fits this Paperboat, so none can be installed. */
  instead: string | null;
}

export interface App {
  name: string;
  label: string;
  description: string;
  /** null when not installed; `from` is the linked checkout, "" for a release. */
  installed: {version: string; from: string} | null;
  sessions: number;
  /** The runtimes it uses (`julia@1.11`). */
  runtimes: string[];
  repo: string;
  /** What installing takes: the channel's newest, else the newest release; false: no release yet (greyed); null: GitHub out of reach. */
  available?: string | false | null;
  /** Each channel's newest version (release, beta, dev's nightly), or null: what the Launcher's one rule picks from. */
  newest?: {release: string | null; beta: string | null; dev: string | null} | null;
  /** The versions of its releases that have no archive for this machine (`platform`): offering one is an install or an update that can't succeed (#624, #637). */
  no_build?: string[];
  /** The pages on GitHub of the releases a card may name, {version: url}: what is installed and each channel's newest, of those the release list holds. */
  release_pages?: Record<string, string>;
  /** This machine, as in an archive's name (`darwin-arm64`). */
  platform?: string;
  /** This computer in words (`macOS on Apple silicon`), as the refusals say it. */
  platform_name?: string;
  /** GitHub didn't answer, so `available` is the kept copy: its hourly limit is used up, or it is out of reach; asked again at `retry` (Unix time). */
  stale?: {reason: 'limit' | 'offline'; retry: number} | null;
  /** Other words for it, for a search, and what it can do with a file or with what is picked in it: its app.toml's. A
   *  Paperboat before 0.16.0 gives neither. */
  alias?: string[];
  actions?: AppAction[];
  /** The packages that come with it, as its app.toml pins them (`{julixplot: "0.2.0"}`). */
  packages?: Record<string, string>;
  /** The package that holds it (P9: an app is a package), installed or in an index; null for a checkout or an app no index has. */
  package?: string | null;
  /** Where it came from: an index, a .pbpkg file, a folder (`package install --from`), a checkout (`app install --from`),
   *  a GitHub release from before 0.6.0; not installed, an index or apps.toml. */
  source?: 'index' | 'file' | 'folder' | 'checkout' | 'release' | 'apps.toml' | null;
  /** The index it is from, and whether that index has a key. */
  index?: string | null;
  signed?: boolean;
  /** The installed app's own icon file (its app.toml's `icon`, else its icon.png); null: none, the Paperboat mark. */
  icon?: string | null;
  /** When served from a remote hub gateway: the proxied launch path (`/h/<hubId>/<app>/`). */
  launchUrl?: string;
  /** Its index's newer version that waits for a newer Paperboat, past what is installed. A Paperboat before 0.20.0 gives none. */
  waits?: Waits | null;
  /** What an update to that version would leave waiting of the installed packages, in the CLI's words; null: nothing. */
  leaves?: {version: string; words: string} | null;
}

/** What an app can do, one of its app.toml's `[[actions]]`. Paperboat only lists them. */
export interface AppAction {
  id: string;
  /** With its app's name before it (`demo.check`): one of its kind. */
  name: string;
  label: string;
  description?: string;
  alias?: string[];
  /** File types (`mo`), and the places `@hub` and `@station`. */
  types?: string[];
  /** What has to be picked for it: `face`, `file.mo`. */
  on?: string[];
  run: 'page' | 'cli';
  cli?: string;
  icon?: string;
  key?: string;
  where?: ('menu' | 'search' | 'card' | 'notch')[];
  primary?: boolean;
}

/** A station running or starting now (`session stations`). */
export interface RunningStation {
  id: string;
  name: string;
  port: number;
  state: string; // "running", else where its start is ("building", "starting")
  folder: string; // its package file, else its folder
  session: string; // the session it is in; '' for one started in a terminal
  started: number;
  pid: number;
}

/** An app server paperboat started on a folder. */
export interface Session {
  id: string;
  app: string;
  project: string;
  example?: string; // the folder is this example (its id)
  run?: string; // the Launcher's `run <words>`, a session while it runs: no address
  port: number;
  pid: number;
  url: string;
  log: string;
  started: number;
}

export interface Runtime {
  name: string;
  /** Its language as people write it ("OpenModelica" for omc), from its manifest. */
  label?: string;
  /** What it is for, in a sentence, and other words for it, for a search; a paperboatd before 0.16.0 gives neither. */
  description?: string;
  alias?: string[];
  version: string;
  modes: string[];
  /** `version`: what runs there when it isn't the runtime's own (natively, the host's interpreter: "3.9.6");
   *  `sessions`: false when it doesn't run this runtime's sessions and stations here (a container on a Mac);
   *  `starts_machine`: its machine is stopped, and a lease starts it. */
  backends: Record<string, {usable: boolean; ready: boolean; sessions?: boolean; version?: string; starts_machine?: boolean}>;
  [key: string]: unknown;
}

export interface RuntimeList {
  runtimes: Runtime[];
  errors: string[];
  /** The backends in the order a lease tries them (PAPERBOAT_BACKENDS; podman, docker, native unless set). */
  order?: string[];
  /** `installed` and not `available`: its program is here, its daemon or machine isn't running. */
  backends: {
    name: string;
    available: boolean;
    installed?: boolean;
    detail: string;
    rootless: boolean;
    selinux: boolean;
    /** What it runs in (`podman machine`, `Colima`, `Docker Desktop`; "" on the host itself) and its CPU. */
    vm?: string;
    arch?: string;
    /** Why it can't run now, word for word; "" when it can. */
    reason?: string;
    /** false while its `ps` fails. */
    listed?: boolean;
    /** The machine paperboatd started, or an earlier paperboatd did. */
    machine?: {name: string; started_by_paperboatd: boolean; stops_when_idle: boolean};
  }[];
}

/** A running instance: a kernel (mode session), a station or an exec. */
export interface Lease {
  id: string;
  runtime: string;
  mode: 'station' | 'session' | 'exec';
  owner: string;
  backend: string;
  state: 'starting' | 'building' | 'running' | 'idle' | 'exited' | 'failed';
  error: string;
  project: string;
  uptime_s: number;
  idle_s: number;
  [key: string]: unknown;
}

/** A paperboatd event (`runtime events --json`). */
export interface RuntimeEvent {
  event: string;
  [key: string]: unknown;
}
