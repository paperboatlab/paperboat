// What the pages may ask of the main process: the Launcher's page through window.paperboat (preload.ts),
// an app's page in a Paperboat window through window.paperboatShell (app-preload.ts), and every page its own
// window's keys through window.paperboatWindow (both). The kit mirrors Shell and WindowControls.

import type {Invitation, Made} from './join.ts';
import type {Answer, Question} from './unsaved.ts';
import type {RemoteHubConnection} from '@paperboat/client';

export interface CallResult {
  ok: boolean;
  value?: unknown;
  error?: string;
  code?: number;
  extra?: Record<string, unknown>;
}

export interface OpenFolderResult {
  ok: boolean;
  reason?: 'missing' | 'not_directory' | 'not_hub' | 'os_error';
  message?: string;
}

export interface RemoteFetchResult {
  ok: boolean;
  status: number;
  body: string;
  error?: string;
}

export interface Bridge {
  /** Set where the page is a shared hub's page in a browser (src/webBridge.ts): this hub only, and nothing of a computer. */
  browser?: true;
  /** The person's home folder: the page writes a path in it from `~`. */
  home?: string;
  /** `paperboat <argv> [--json]`; progress lines come to onLine. `run`: its PAPERBOAT_RUN, on its Console lines. */
  call(argv: string[], json: boolean, onLine: (line: string) => void, run?: string): Promise<CallResult>;
  /** A command printing JSON lines (`runtime events`); returns stop. `onEnd`: it ended by itself. */
  stream(argv: string[], onItem: (item: unknown) => void, onEnd?: () => void): () => void;
  /** An app's page in a window of its own (local, or an allowlisted saved remote hub URL). */
  openWindow(url: string, title: string): void;
  /** Before a Stop (an `app`'s sessions, the one `id`, or all): closes their windows in turn, each as its own × does.
   *  Every session asked about, `kept` when a window of it stays. */
  closeForStop(of: {app?: string; id?: string}): Promise<{id: string; app: string; kept: boolean}[]>;
  /** Open a validated hub folder itself in the system file manager (never a parent or unrelated folder). */
  openFolder(hubPath: string): Promise<OpenFolderResult>;
  /** A folder the user picks, or null. */
  pickFolder(title: string): Promise<string | null>;
  /** A file the user picks (`types`: extensions without the dot), or null. */
  pickFile(types: string[], title: string): Promise<string | null>;
  /** Open `path` in the system's file manager: the folder itself, or the one a file is in. */
  revealFolder(path: string): Promise<OpenFolderResult>;
  /** The Hubs window over an app's window closes (its own page asks). */
  closeView(): void;
  /** That page has drawn: the Launcher puts it over the app's window. */
  viewDrawn(): void;
  /** The question over an app's window that closes with unsaved work (src/CloseQuestion.tsx): what it shows now, `fn` on
   *  every change (returns stop), and what was pressed. */
  closeQuestion(): Promise<Question | null>;
  onCloseQuestion(fn: (q: Question) => void): () => void;
  answerClose(answer: Answer): void;
  /** The Hubs window over an app's window chose a hub, or none, for that window: null once its app is asked about
   *  unsaved work, else why it can't go there. */
  goToHub(to: {kind: 'local'; path: string} | {kind: 'remote'; url: string} | {kind: 'none'}): Promise<string | null>;
  /** Quit and start again (Paperboat was updated: pb#61); every window closes the way it does on quit. */
  relaunch(): void;
  /** The site's manual for Paperboat `version` (pb#62), in the browser. */
  openDocs(version: string): void;
  /** Hub-scoped Launcher state persisted in `<userData>/hub-state.json`. */
  hubStateGet(): Promise<unknown>;
  hubStateSetActive(scope: unknown): Promise<unknown>;
  hubRemoteSave(input: {url: string; name?: string}): Promise<unknown>;
  /** New hub… on the server of the saved hub `through`: made there, signed in to and saved. */
  hubRemoteMake(through: string, name: string): Promise<Made>;
  hubRemoteRemove(idOrUrl: string): Promise<unknown>;
  /** Authenticated HTTP request inside the remote hub's isolated Electron session partition. */
  hubRemoteFetch(
    hubId: string,
    url: string,
    init?: {method?: string; headers?: Record<string, string>; body?: string},
  ): Promise<RemoteFetchResult>;
  /** Open the remote hub's sign-in page inside its isolated Electron session partition. */
  hubRemoteSignIn(hubUrl: string, title?: string): Promise<boolean>;
  /** File-wise custom `.pst` station discovery and management inside a local hub. */
  hubStationsList(hubPath: string): Promise<unknown>;
  hubStationRename(hubPath: string, oldRelPath: string, newRelPath: string): Promise<unknown>;
  /** To the hub's trash, which Malachite lists and restores from. */
  hubStationDelete(hubPath: string, relPath: string): Promise<{ok: boolean}>;
  /** `fn` on every `--page <page> [--runtime <name>]` or `--hubs` a second start hands the running Launcher; returns stop. */
  onGoto(fn: (to: Goto) => void): () => void;
  /** `fn` with a toast the main process says (an id of src/messages.ts and its values: a results file it couldn't
   *  open); returns stop. */
  onSay(fn: (id: string, values: Record<string, string>) => void): () => void;
  /** `fn` with a --reopen command an app handed over, to run as a job; returns stop. */
  onJob(fn: (words: string[]) => void): () => void;
  /** `fn` when a session this Launcher stopped (an app's last window closed) has ended; returns stop. */
  onSessions(fn: () => void): () => void;
  /** `fn` with settings.json as it is, each time it changes (any app, the Launcher, a hand edit); returns stop. */
  onSettings(fn: (raw: unknown) => void): () => void;
  /** settings.json as `paperboat settings` reads it; a patch written by `settings set` (killed after 10 s); the same
   *  write sent as the page goes, nothing waited for. */
  settingsGet(): Promise<unknown>;
  settingsSet(patch: Record<string, unknown>): Promise<unknown>;
  settingsFlush(patch: Record<string, unknown>): void;
  /** The invitation of a link being asked about (electron/join.ts), and each change of it; null: none. */
  invitationCurrent(): Promise<Invitation | null>;
  onInvitation(fn: (invitation: Invitation | null) => void): () => void;
  /** An invitation's own address put into the field of Connect…; false: not one. */
  invitationFollow(address: string): Promise<boolean>;
  /** The press on Join, on Try again, and on Cancel. */
  invitationJoin(id: number, name: string): void;
  invitationRetry(id: number): void;
  invitationCancel(id: number): void;
  /** `fn` with the hub a link led to: it is the one in use now; returns stop. */
  onJoined(fn: (hub: RemoteHubConnection) => void): () => void;
}

/** Where the Launcher's page goes (`paperboat launcher --page runtimes --runtime julia`, `--hubs` or `--update`). */
export interface Goto {
  page?: string;
  runtime?: string;
  /** Open the Hub Manager (from `--hubs`). */
  hubs?: boolean;
  /** Check Paperboat for an update and offer it, as Check for updates does (from `--update`). */
  update?: boolean;
  /** Packages: the package to show (an app's card's package, P9). */
  package?: string;
  /** Apps: the app whose card to show (a package's Open on the Apps page). */
  app?: string;
}

/** An app's page in a Paperboat window: the system's dialogs and real paths, nothing else (no CLI). */
export interface Shell {
  /** A file the user picks (`types`: extensions without the dot, e.g. ["psf", "pst"]), or null. */
  pickFile(types?: string[], title?: string): Promise<string | null>;
  /** A folder the user picks, or null. `from`: the folder the dialog opens in, while it is there. */
  pickFolder(title?: string, from?: string): Promise<string | null>;
  /** Where to save (`name`: the suggested file name), or null. */
  pickSave(name?: string, types?: string[], title?: string): Promise<string | null>;
  /** Show a file or folder in the system's file manager. */
  reveal(path: string): void;
}

/** A page's own window (no system title bar: the page's bar is the title bar; the kit's WindowKeys). */
export interface WindowControls {
  /** `process.platform`: "darwin", "win32", "linux". */
  platform: string;
  minimize(): void;
  toggleMaximize(): void;
  close(): void;
  /** The window's zoom: the interface scale, 0.75, 1 or 1.25 (anything else is ignored). */
  setZoom(factor: number): void;
  /** `fn` now and on every maximize or restore; returns stop. */
  onMaximized(fn: (maximized: boolean) => void): () => void;
  /** An app's page only: the Hubs window over this one, right after a click or key; nothing comes back. `folder`: the
   *  hub a local app's page is on (none on its Start page; a remote hub's window needs none). */
  showHubs?(folder?: string): void;
  /** An app's page only: `ask` runs before the window goes to another hub, and calls `go` when nothing of this page's is
   *  lost by leaving (saved, or given up). Returns stop. */
  onLeave?(ask: (go: () => void) => void): () => void;
  /** An app's page on a folder of this computer only: `run` when "Close hub" is chosen in the Hubs window over it, and
   *  the app closes its hub as its own Close hub does. Returns stop. */
  onCloseHub?(run: () => void): () => void;
  /** An app's page only: the names of its files with unsaved work, each time they change (none: nothing is unsaved, or
   *  it was given up), how to save them all, and whether closing this window also stops something running. A window
   *  closed with some is asked about by name: Save calls `save`, which resolves once they are written and rejects with
   *  the reason a person reads. The page takes its beforeunload and its names back as soon as they are written. */
  unsaved?(files: string[], save?: () => Promise<unknown>, running?: boolean): void;
  /** An app's page only: the page as a PDF, as it prints (its print styles), on the paper of this computer's country.
   *  Called at the click or key that asks, and at most once for it: `ready` then draws what goes on the paper, however
   *  long that takes. Null without such a press, or when `ready` gives false. */
  printPdf?(ready: () => Promise<boolean | void>): Promise<Uint8Array | null>;
}
