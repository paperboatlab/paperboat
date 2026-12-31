// The Launcher's main process: its window and the bridge to the paperboat CLI (the only transport,
// @paperboat/client's cliTransport) for its sandboxed page; and the apps' windows (Paperboat windows), each
// an app's local page with only the system's dialogs (app-preload.ts), and its question about unsaved work as one closes
// (unsaved.ts). One instance: `--open <url>
// [--title <t>]` (what `paperboat app open` runs) opens an app's window in the running Launcher; `--page <page>
// [--runtime <name>]` (`paperboat launcher`: an app's Manage runtimes…) opens or focuses the Launcher's window on
// that page. A results file (`paperboat-launcher x.pbr`, the desktop's Open with) opens in the app that wrote it
// (results.ts). A remote hub's app window looks like a local one, its page gets only the window's keys
// (remote-preload.ts), and it stays on its hub and off this computer (remote-reach.ts). No logic of its own.

import {
  app,
  BrowserWindow,
  dialog,
  ipcMain,
  nativeImage,
  nativeTheme,
  session,
  shell,
  type IpcMainEvent,
  type IpcMainInvokeEvent,
  type Session as BrowserSession,
  type WebContents,
} from 'electron';
import {spawn, spawnSync} from 'node:child_process';
import {chmodSync, existsSync, mkdirSync, openAsBlob, readFileSync, rmSync, statSync, watch} from 'node:fs';
import {createServer} from 'node:net';
import {homedir} from 'node:os';
import {basename, delimiter, dirname, isAbsolute, join} from 'node:path';
import {fileURLToPath} from 'node:url';
import {
  CliError,
  cliTransport,
  discoverHubPstFiles,
  matchSavedRemoteHub,
  parseRemoteHubUrl,
  remoteHubPartition,
  type RemoteHubConnection,
  keptApps,
} from '@paperboat/client';
import {keepMinutesOf} from '@paperboatlab/ui/morph';
import {pbrHead} from '@paperboatlab/ui/pbr/node';
import type {CallResult, OpenFolderResult, RemoteFetchResult} from './bridge.ts';
import {displayMediaGrant} from './displayMedia.ts';
import {closeHubsOver, overDrawn, pageOver, showHubsOver, showQuestionOver, windowUnder} from './hubs-over.ts';
import {readTo, switching} from './hub-switch.ts';
import {allowedAppWindowTarget, createHubStateStore, isLocalAppUrl, parseGotoArgs, sessionOn, validateOpenHubFolder} from './hubHost.ts';
import {renameHubStation, trashHubStation} from './hubStations.ts';
import {hubMaker, invitationHost} from './join-host.ts';
import {appLink, isAppLink, pageLink, withoutLinks} from './joinLink.ts';
import {pageStreams} from './pageStreams.ts';
import {mayAsk} from './permissions.ts';
import {mayReach} from './remote-reach.ts';
import {reopenWords} from './reopen.ts';
import {pbrArg, resultsApp, withOpen, type ListedApp} from './results.ts';
import {startFolder} from './startFolder.ts';
import {closeQuestions, readFiles, readWhy} from './unsaved.ts';

// The CLI: $PAPERBOAT_BIN, else on PATH, else where the macOS pkg puts it: an app opened from Finder or the Dock has
// launchd's PATH (/usr/bin:/bin:/usr/sbin:/sbin), which hasn't /usr/local/bin. The CLI itself adds the folders of node,
// brew and the engines for all it runs (paths::add_tool_dirs in src/lib/paths.cpp).
const onPath = (process.env.PATH ?? '').split(delimiter).some(d => d && existsSync(join(d, 'paperboat')));
const bin = process.env.PAPERBOAT_BIN || (!onPath && existsSync('/usr/local/bin/paperboat') ? '/usr/local/bin/paperboat' : 'paperboat');
// what the CLI tells paperboatd a command came from (pb#258): the bell says "from the Launcher", and so does the Console
// never an app's session, though the Launcher may have been started from one: a command it runs is its own
const env: NodeJS.ProcessEnv = {...process.env, PAPERBOAT_FROM: 'launcher'};
delete env.PAPERBOAT_SESSION;
const t = cliTransport(bin, env);
const scopedCliTransports = new Map<string, ReturnType<typeof cliTransport>>();
function transportForActiveHub(argv: readonly string[]) {
  const active = hubStateStore().read().active;
  // an app's own command, handed over (--reopen): it says which hub it means, whatever hub is in use here
  if (active.kind !== 'local' || argv.includes('--reopen')) return t;
  const checked = validateOpenHubFolder(active.hub.path);
  if (!checked.ok) {
    // The hub in use isn't where the Launcher has it (moved or deleted by hand): the commands that find, move or remove a hub need none,
    // and the others don't depend on it, but a package command, or one that adds or removes an add-on, is the hub's or the user's by
    // this scope. It is never run as the user's for the page that says it is the hub's: it fails, and says why.
    if (argv[0] === 'package' || (argv[0] === 'addon' && (argv[1] === 'add' || argv[1] === 'remove')))
      throw new Error(
        `${active.hub.name} can't be found (${checked.message}): point it at where it is now, or stop using it, in the Hub Manager`,
      );
    return t;
  }
  let cached = scopedCliTransports.get(checked.path);
  if (!cached) {
    cached = cliTransport(bin, {...env, PAPERBOAT_ACTIVE_HUB: checked.path});
    scopedCliTransports.set(checked.path, cached);
  }
  return cached;
}
const streams = pageStreams();
const followed = new Set<number>(); // the webContents whose streams stop when they navigate or go
const launcherPage = join(__dirname, 'renderer', 'index.html');
const appPages = new Set<number>(); // webContents ids of the apps' windows
const remoteAppPages = new Map<number, RemoteHubConnection>(); // remote hub app windows (no local FS IPC): id → its hub
const isLocal = isLocalAppUrl;
// what leaves for the browser or mail client: never file:, smb: or a custom handler a page (or sites.json) names
const external = (url: string) => /^(https?|mailto):/i.test(url) && void shell.openExternal(url);
const PRESSES: ReadonlySet<string> = new Set(['mouseDown', 'keyDown', 'rawKeyDown', 'gestureTap']); // a person's own
const presses = new Map<number, number>(); // app windows: webContents id → its last click or key, not yet used
/** A click or key in the window in the last 5 s (as long as a browser counts one), used up by this. */
const pressed = (id: number) => Date.now() - (presses.get(id) ?? 0) <= 5000 && presses.delete(id);
const fileOf = (url: string) => {
  try {
    return url.startsWith('file:') ? fileURLToPath(url) : '';
  } catch {
    return ''; // file://<host>/…
  }
};
// still the page a window was made for (an app's URL, the Launcher's file): an app's origin, the Launcher's file
const samePage = (home: string, url: string) =>
  home.startsWith('http') ? new URL(url).origin === new URL(home).origin : fileOf(url) === home;

const appOf = (title: string) => title.split(/[\s·]/)[0].toLowerCase();
const marks = join(__dirname, 'renderer', 'marks');
// Use the separate desktop drawings at 1× and 2× for the Launcher window.
const iconFor = (name: string) => {
  if (name === 'paperboat') {
    const desktop = join(marks, 'paperboat', 'desktop');
    const icon = nativeImage.createEmpty();
    icon.addRepresentation({scaleFactor: 1, buffer: readFileSync(join(desktop, '32x32.png'))});
    icon.addRepresentation({scaleFactor: 2, buffer: readFileSync(join(desktop, '64x64.png'))});
    return icon;
  }
  const own = join(marks, name, 'icon.png');
  return existsSync(own) ? own : join(marks, 'generic.png');
};

// Linux: GNOME on Wayland takes a window's icon and dock place from the desktop entry its app id names. Chromium
// reads CHROME_DESKTOP as each window is made: an app with its entry (`paperboat app install` writes
// paperboat-<app>.desktop) is its own app in the dock, in this one process; one without stays Paperboat's.
const entryOf = (app: string) => {
  const dirs = [
    process.env.XDG_DATA_HOME || join(homedir(), '.local', 'share'),
    ...(process.env.XDG_DATA_DIRS || '/usr/local/share:/usr/share').split(':'),
  ];
  const name = `paperboat-${app}.desktop`;
  return process.platform === 'linux' && dirs.some(d => existsSync(join(d, 'applications', name))) ? name : null;
};

// An app's server ends with its last window (user, 2026-11-26): `paperboat session stop <its key>`, detached so
// it outlives this process when that window was the last of all. A server that isn't a session (a dev one) stays.
// Until it exits, an `app open` (or `example open`) of that app waits for it (pb#99): else it hands back the stopping server's URL, or
// the stop lands on the new server of the same <app>-<port>.
const origins = new Map<number, string>(); // app windows: webContents id → the page's origin
const stopping = new Map<string, Promise<unknown>>(); // app → its session stop, until that exits
// the session each origin is (its server's): the one `paperboat session list` has on that port as a window opens on it
// or first navigates there (a morph, a link, Back), or none (a server that isn't a session stays). Never a page's title:
// apps title themselves "<workspace> · App". `name` is what it is stopped by, its key: its id is the app and the port,
// both of which the next one takes, so the late stop of a window just closed ended the server opened meanwhile.
type Session = {name: string; app: string} | null;
const sessionAt = new Map<string, Promise<Session>>();
const nameOf = (s: {id?: unknown; key?: unknown}) => String(s.key || s.id);
const asked = (origin: string): Promise<Session> =>
  t
    .call(['session', 'list'], () => {}, true)
    .then(
      list => {
        const s = sessionOn(list, origin);
        return s ? {name: nameOf(s), app: String(s.app)} : null;
      },
      () => null,
    );
function sessionOf(origin: string) {
  if (!sessionAt.has(origin)) sessionAt.set(origin, asked(origin));
  return sessionAt.get(origin)!;
}
// is there a running session on this local page's port? Asked afresh (a port is anyone's once its session ends) and at
// once (about 10 ms): the hooks that need it answer there and then, and a navigation held to be loaded again would ask
// about unsaved work twice
function listed(url: string) {
  const {stdout} = spawnSync(bin, ['session', 'list', '--json'], {encoding: 'utf8', timeout: 5000});
  try {
    return sessionOn(JSON.parse(stdout), url);
  } catch {
    return undefined;
  }
}
const running = (url: string) => listed(url) !== undefined;
function lastClosed(origin: string) {
  if ([...origins.values()].includes(origin)) return;
  const known = sessionAt.get(origin);
  sessionAt.delete(origin);
  if (!quitting && stopAsked.has(portOf(origin))) return; // the Stop that closed it stops it
  void known?.then(s => s && stopSession(s));
}
function stopSession({name, app}: {name: string; app: string}) {
  const p = spawn(bin, ['session', 'stop', name], {env, detached: true, stdio: 'ignore'});
  p.unref();
  // after any stop of the app still running too: two of its sessions may end together
  const done: Promise<unknown> = Promise.all([stopping.get(app), new Promise(r => p.on('exit', r).on('error', r))]).then(() => {
    if (stopping.get(app) === done) stopping.delete(app);
    // the Launcher's page reads its lists again: a session ending is no event of paperboatd's (pb#172)
    for (const w of BrowserWindow.getAllWindows()) if (!appPages.has(w.webContents.id)) w.webContents.send('launcher:sessions');
  });
  stopping.set(app, done);
}

// Stop in the Launcher (a card's, a row's, Stop all) ends a session only after its windows: each closes as its own ×
// closes it, with what that asks (unsaved.ts, "… is still working"), and one the person keeps keeps its session.
const closing = new Map<BrowserWindow, (closed: boolean) => void>(); // the window a Stop waits for, and its answer
const stopAsked = new Set<number>(); // ports of the sessions whose windows a Stop is closing
const portOf = (url: string) => Number(new URL(url).port);
const windowOn = (port: number) =>
  BrowserWindow.getAllWindows().find(w => {
    const at = origins.get(w.webContents.id);
    return at !== undefined && portOf(at) === port;
  });
/** True once `w` is gone, false when it stays. */
function closeForStop(w: BrowserWindow) {
  return new Promise<boolean>(done => {
    const answer = (closed: boolean) => {
      w.removeListener('closed', gone);
      closing.delete(w);
      done(closed);
    };
    const gone = () => answer(true);
    closing.set(w, answer);
    w.once('closed', gone);
    if (w.isMinimized()) w.restore();
    w.focus(); // what it asks is in sight
    w.close();
  });
}
/** The windows on a session's server, closed in turn: true with none left. */
async function closeWindowsOn(port: number) {
  if (stopAsked.has(port)) {
    windowOn(port)?.focus(); // asked already: that Stop ends it
    return false;
  }
  stopAsked.add(port);
  try {
    for (let w = windowOn(port); w; w = windowOn(port)) if (!(await closeForStop(w))) return false;
    return true;
  } finally {
    stopAsked.delete(port);
  }
}

/** Each window on a server of `app`, closed in turn as its × does, what it asks included: the addresses of those that
 *  closed, and `closed` false when one was kept open. For `--reopen`, which opens them again (src/cli/main.cpp). */
async function closeAppWindows(app: string) {
  const windows: string[] = [];
  for (const s of (await t.call(['session', 'list'])) as {app: string; port: number}[]) {
    if (s.app !== app) continue;
    for (let w = windowOn(s.port); w; w = windowOn(s.port)) {
      const url = w.webContents.getURL();
      if (!(await closeForStop(w))) return {closed: false, windows};
      windows.push(url);
    }
  }
  return {closed: true, windows};
}

// The --reopen commands that run: quitting waits for them, as the app they update is open again only after
const reopens = new Set<Promise<unknown>>();

// Morph mode (paperboat-ui#116): an app's window that turns into another app leaves its server running for the
// settings' keepMinutes, so coming back is quick (`app open` hands back the running session); then, if no window
// has come back to it, it stops as on close. Closing that window, or quitting, stops what is left at once.
const PAPERBOAT_HOME =
  process.env.PAPERBOAT_HOME ||
  (process.platform === 'win32' && process.env.LOCALAPPDATA
    ? join(process.env.LOCALAPPDATA, 'paperboat')
    : join(process.env.XDG_DATA_HOME || join(homedir(), '.local', 'share'), 'paperboat'));
const readSettings = (): unknown => {
  try {
    return JSON.parse(readFileSync(join(PAPERBOAT_HOME, 'settings.json'), 'utf8'));
  } catch {
    return null; // no settings.json yet, or a broken one
  }
};
const keepMinutes = () => keepMinutesOf(readSettings());
// this computer's theme and size. A remote hub's page is never given the settings: its window is shown with them
// instead, the theme as the system's light or dark and the size as the window's zoom
const look = (): {theme: 'light' | 'dark' | 'system'; scale: number} => {
  const s = (readSettings() ?? {}) as {theme?: unknown; scale?: unknown};
  return {
    theme: s.theme === 'light' ? 'light' : s.theme === 'dark' ? 'dark' : 'system',
    scale: s.scale === 0.75 ? 0.75 : s.scale === 1.25 ? 1.25 : 1,
  };
};
const leftBehind = new Map<string, NodeJS.Timeout>(); // origin → its delayed stop
const goneOnFrom = new Map<number, Set<string>>(); // app windows: webContents id → the origins it has left
function stopLeft(origin: string) {
  clearTimeout(leftBehind.get(origin));
  leftBehind.delete(origin);
  lastClosed(origin);
}
function morphedAway(origin: string) {
  clearTimeout(leftBehind.get(origin));
  const ms = keepMinutes() * 60_000;
  if (ms <= 0) return stopLeft(origin);
  leftBehind.set(origin, setTimeout(timeOver, ms, origin));
}
// the time is over. A server that still counts a window then, as one does while something runs there, is left to end its
// session itself; it is looked at again, and closing the window that left it or quitting still ends it at once.
function timeOver(origin: string) {
  if (Number(listed(origin)?.windows) > 0) leftBehind.set(origin, setTimeout(timeOver, 10_000, origin));
  else stopLeft(origin);
}
// a window closed while another app: what was kept for it to come back to is given back now, unless another window
// went on from there too
function closedAway(id: number) {
  const left = goneOnFrom.get(id) ?? [];
  goneOnFrom.delete(id);
  for (const origin of left) if (leftBehind.has(origin) && ![...goneOnFrom.values()].some(o => o.has(origin))) stopLeft(origin);
}
// settings.json (paperboat-ui#124) changed, by any app, the Launcher or a hand edit: the Launcher's own windows take it
// at once (an app's window hears it from its own server); once its writes settle
let settingsSoon: NodeJS.Timeout | undefined;
const sendSettings = () => {
  const raw = readSettings() ?? {}; // none yet, or mid-write: the next change sends it
  nativeTheme.themeSource = look().theme;
  for (const w of BrowserWindow.getAllWindows()) {
    const id = w.webContents.id;
    if (!appPages.has(id)) w.webContents.send('launcher:settings', raw);
    else if (remoteAppPages.has(id)) zoom(w, chosen.get(id) ?? 1);
  }
};
try {
  mkdirSync(PAPERBOAT_HOME, {recursive: true});
  watch(PAPERBOAT_HOME, (_e, f) => {
    if (f === 'settings.json') clearTimeout(settingsSoon), (settingsSoon = setTimeout(sendSettings, 100));
  }).on('error', () => {});
} catch {
  /* no home to watch: settings show as read at start */
}

let quitting = false; // a quit was asked for, and no window has turned it down since
app.on('before-quit', () => {
  quitting = true;
  for (const origin of leftBehind.keys()) stopLeft(origin);
});

// a window's least size at Default; the scale widens it (zoom)
const MIN_WIDTH = 960,
  MIN_HEIGHT = 600;

const chosen = new Map<number, number>(); // remote hub windows: webContents id → the size its page last asked for
// the interface scale: the page zooms, and the window's least width with it, so the page never lays out narrower
// than at Default (Large keeps the bar's window keys in sight)
function zoom(w: BrowserWindow, asked: number) {
  // a remote hub's page has no size of this computer's to start from: its Default is that size
  const factor = asked === 1 && remoteAppPages.has(w.webContents.id) ? look().scale : asked,
    least = Math.round(MIN_WIDTH * factor);
  w.webContents.setZoomFactor(factor);
  w.setMinimumSize(least, MIN_HEIGHT);
  const [width, height] = w.getSize();
  if (width < least && !w.isMaximized()) w.setSize(least, height);
}

// app windows of this computer: another page in the same window (the Hubs window's choice of another folder)
const moves = new WeakMap<BrowserWindow, (url: string) => void>();
// the app a window shows: a remote hub's is the first part of the page's path after the hub's; here it is the session of
// the server the window is on
async function appIn(w: BrowserWindow) {
  const id = w.webContents.id,
    remote = remoteAppPages.get(id);
  if (remote) return new URL(w.webContents.getURL()).pathname.slice(new URL(remote.url).pathname.length).split('/')[1] ?? '';
  return (await sessionOf(origins.get(id)!))?.app ?? appOf(w.getTitle());
}
const switches = switching({
  cli: argv => t.call(argv),
  savedHubs: () => hubStateStore().read().remoteHubs,
  remoteOf: w => remoteAppPages.get(w.webContents.id),
  appIn,
  move: (w, url) => moves.get(w)?.(url),
  open: (url, title, remote, instead) => window(url, {title, app: true, remote, instead}),
});

// an app window that closes with unsaved work (unsaved.ts)
const keysInset = new Map<number, number>(); // where its page draws the window's keys, for the question's to lie on them
/** The person kept the window: no quit, no other hub, no Stop. */
function kept(w: BrowserWindow) {
  quitting = false;
  switches.keep(w);
  closing.get(w)?.(false);
}
const closes = closeQuestions<BrowserWindow>({
  open: (w, gone) =>
    showQuestionOver(w, keysInset.get(w.webContents.id), {file: launcherPage, preload: join(__dirname, 'preload.cjs')}, gone),
  say: (w, q) => pageOver(w)?.send('ask:changed', q),
  close: closeHubsOver,
  save: (w, n) => w.webContents.send('win:save?', n),
  stays: kept,
  quitting: () => quitting,
  quit: () => app.quit(),
});

/** `instead`: the window this one is to replace: it opens where that one is, hidden until it is there. */
function window(
  url: string,
  opts: {title: string; app?: boolean; remote?: RemoteHubConnection; query?: Record<string, string>; instead?: BrowserWindow},
): BrowserWindow {
  const desktop = process.env.CHROME_DESKTOP,
    entry = opts.app && !opts.remote ? entryOf(appOf(opts.title)) : null;
  if (entry) process.env.CHROME_DESKTOP = entry;
  const w = new BrowserWindow({
    title: opts.title,
    icon: iconFor(opts.app ? appOf(opts.title) : 'paperboat'),
    width: 1440,
    height: 900,
    minWidth: MIN_WIDTH,
    minHeight: MIN_HEIGHT,
    ...(opts.instead ? {...opts.instead.getNormalBounds(), show: false} : {}),
    backgroundColor: '#f6f6f2',
    // no system title bar: the page's bar is it (the kit's WindowKeys); macOS keeps its lights, inside the bar
    titleBarStyle: 'hidden',
    ...(process.platform === 'darwin' ? {trafficLightPosition: {x: 16, y: 22}} : {}),
    webPreferences: {
      preload: join(__dirname, opts.remote ? 'remote-preload.cjs' : opts.app ? 'app-preload.cjs' : 'preload.cjs'),
      ...(opts.remote ? {partition: remoteHubPartition(opts.remote.id)} : {}),
      contextIsolation: true,
      sandbox: true,
      nodeIntegration: false,
      backgroundThrottling: !opts.app, // an app's live views (scopes, plots, runs) keep going behind other windows
    },
  });
  if (entry) desktop === undefined ? delete process.env.CHROME_DESKTOP : (process.env.CHROME_DESKTOP = desktop);
  const tell = () => {
    for (const page of [w.webContents, pageOver(w)]) if (page && !page.isDestroyed()) page.send('win:maximized', w.isMaximized());
  };
  w.on('maximize', tell);
  w.on('unmaximize', tell);
  let home = url; // the page the window is on: a morph moves an app's window to another app's (below)
  if (opts.app && opts.remote) {
    const id = w.webContents.id;
    appPages.add(id);
    remoteAppPages.set(id, opts.remote);
    confine(w.webContents.session);
    w.on('closed', () => {
      appPages.delete(id);
      remoteAppPages.delete(id);
      chosen.delete(id);
    });
    // each page starts at this computer's size; one that has its own then asks for it (win:zoom)
    w.webContents.on('did-navigate', () => (chosen.delete(id), zoom(w, 1)));
  } else if (opts.app) {
    const id = w.webContents.id;
    appPages.add(id);
    origins.set(id, new URL(url).origin);
    sessionAt.set(new URL(url).origin, asked(new URL(url).origin)); // asked anew: another server may have the port now
    w.on('closed', () => {
      const origin = origins.get(id)!;
      appPages.delete(id), origins.delete(id), lastClosed(origin), closedAway(id);
    });
    // another app's page (a morph, a link, Back): the window is now that app's; the one it left keeps running a
    // while (morphedAway). The title follows the page (Electron's own) and the window's icon the app; the dock group
    // stays the app the window was opened as (Chromium fixes the app id when it makes the window)
    w.webContents.on('did-navigate', (_e, to) => {
      const was = origins.get(id)!,
        origin = new URL(to).origin;
      if (origin === was) return;
      home = to;
      origins.set(id, origin);
      clearTimeout(leftBehind.get(origin)), leftBehind.delete(origin); // back before its time: it stays
      const left = goneOnFrom.get(id) ?? new Set();
      left.delete(origin);
      goneOnFrom.set(id, left.add(was));
      morphedAway(was);
      void sessionOf(origin).then(s => s && !w.isDestroyed() && w.setIcon(iconFor(s.app)));
    });
  }
  if (opts.app) {
    // a page that names its unsaved files is asked about by name as the window closes (unsaved.ts). One that is busy or
    // holds unsaved work and names none says so (beforeunload): ask before closing it. A close that comes while the
    // person is asked (the window manager's, a quit) is turned down: let through, it closes the window whatever the
    // answer, Keep open too (#711)
    const {id} = w.webContents;
    let asking = false;
    w.on('close', e => (asking || closes.hold(w)) && e.preventDefault());
    // what a page said goes with it
    const forget = () => (keysInset.delete(id), closes.forget(id));
    const another = () => (forget(), closing.get(w)?.(false)); // another page, or none: not the one a Stop asked about
    w.webContents.on('did-navigate', another);
    w.webContents.on('render-process-gone', another);
    w.on('closed', forget);
    w.webContents.on('will-prevent-unload', e => {
      if (closes.givenUp(id)) return e.preventDefault();
      if (closes.asking(id)) return; // a page that reloads itself under the question stays
      asking = true;
      const close =
        dialog.showMessageBoxSync(w, {
          type: 'question',
          buttons: ['Keep open', 'Close anyway'],
          defaultId: 0,
          cancelId: 0,
          message: `${opts.title} is still working`,
          detail: "Closing now stops it; what it is doing or hasn't saved is lost.",
        }) === 1;
      asking = false;
      if (close) e.preventDefault();
      else kept(w);
    });
  }
  // A remote hub's page sends nothing to the browser or the mail program by itself: only right after a real click or
  // key in its window, one for each. Any other page's links just go
  const {id: page} = w.webContents;
  if (opts.app) {
    w.webContents.on('input-event', (_e, input) => PRESSES.has(input.type) && presses.set(page, Date.now()));
    w.on('closed', () => (presses.delete(page), printing.delete(page)));
  }
  const leave = (url: string) => {
    if (opts.remote && !pressed(page)) return;
    external(url);
  };
  // a remote hub's window stays on that hub: another one, on the same server too, is not the page's to open
  const onItsHub = (url: string) => !!opts.remote && !!matchSavedRemoteHub(url, [opts.remote]);
  // links leave for the browser; a page only navigates within itself. An app's link to a local page (Malachite's
  // Open in Simplicial: window.open(url, label)) is another app's page: a Paperboat window, named by the frame name.
  // Another app's page is a running session's: no other local port is given a window of ours (#225)
  const appsPage = (url: string) => isLocal(url) && (samePage(home, url) || running(url));
  w.webContents.setWindowOpenHandler(({url, frameName}) => {
    if (opts.app && !opts.remote && frameName && frameName !== '_blank' && appsPage(url)) window(url, {title: frameName, app: true});
    else if (opts.app && onItsHub(url))
      window(url, {title: frameName && frameName !== '_blank' ? frameName : opts.title, app: true, remote: opts.remote});
    else leave(url);
    return {action: 'deny'};
  });
  // and never navigates off it: a link to elsewhere goes to the browser, a redirect off it goes nowhere. An app's
  // window may go to another app's page (a morph, paperboat-ui#116), as it may open one (above)
  let going = home; // where a navigation is going: a redirect may stay on its page, never go off it (pb#180)
  if (opts.app && !opts.remote)
    moves.set(w, to => {
      going = to;
      void w.loadURL(to).catch(() => {}); // kept by the person: it stays
    });
  w.webContents.on('will-navigate', e => {
    const stays = opts.remote ? onItsHub(e.url) : samePage(home, e.url) || (opts.app && appsPage(e.url));
    if (!stays) e.preventDefault(), leave(e.url);
    else going = e.url;
  });
  w.webContents.on('will-redirect', e => {
    if (opts.remote ? !onItsHub(e.url) : !samePage(home, e.url) && !samePage(going, e.url)) e.preventDefault();
  });
  void (url.startsWith('http') ? w.loadURL(url) : w.loadFile(url, {query: opts.query}));
  return w;
}

/** `--open <url> [--title <t>]` from a command line: an app's local page, or null. */
function opened(argv: string[]) {
  const at = argv.indexOf('--open'),
    url = at < 0 ? '' : (argv[at + 1] ?? '');
  if (!isLocal(url)) return null;
  const ti = argv.indexOf('--title');
  return {url, title: ti < 0 ? 'Paperboat' : (argv[ti + 1] ?? 'Paperboat')};
}

/** `--page <page> [--runtime <name>] [--hubs] [--update]` from a command line: where the Launcher's page goes, or null. */
function goto(argv: string[]) {
  return parseGotoArgs(argv);
}
let _hubStateStore: ReturnType<typeof createHubStateStore> | null = null;
const hubStateStore = () => (_hubStateStore ??= createHubStateStore(join(app.getPath('userData'), 'hub-state.json')));
// The CLI's way in (an app's server runs `paperboat example open`, a terminal `app open`): `{"id", "op": "open",
// "args": {"url", "title"}}` lines on <userData>/launcher.sock, told to every child as PAPERBOAT_LAUNCHER_SOCKET (a
// terminal's CLI knows the path: src/cli/main.cpp launcher_socket). No
// second start: one whose Chromium has no usable sandbox (no setuid helper, no user namespaces) dies before it hands
// --open over. The socket is the user's only (0600, in userData). `--reopen` asks two more (docs/control.md): `close`
// an app's windows, and run a command as a `job` of the Launcher's.
function listenForOpen() {
  const sock = join(app.getPath('userData'), 'launcher.sock');
  // one request line: its reply, never a throw (an error in the main process is a modal dialog that blocks it)
  const answer = (line: string) => {
    let m: unknown;
    try {
      m = JSON.parse(line);
    } catch {
      return {ok: false, error: 'not JSON'};
    }
    const r = (m && typeof m === 'object' ? m : {}) as {
      id?: unknown;
      op?: unknown;
      args?: {url?: unknown; title?: unknown; app?: unknown; args?: unknown} | null;
    };
    const id = typeof r.id === 'number' ? r.id : null,
      args = r.args && typeof r.args === 'object' ? r.args : {};
    if (r.op === 'close' && typeof args.app === 'string')
      return closeAppWindows(args.app).then(
        result => ({id, ok: true, result}),
        (e: Error) => ({id, ok: false, error: e.message}),
      );
    if (r.op === 'job') {
      const words = reopenWords(args.args);
      if (!words) return {id, ok: false, error: 'not a --reopen command'};
      runInLauncher(words);
      return {id, ok: true, result: {}};
    }
    const o = r.op === 'open' ? opened(['--open', String(args.url ?? ''), '--title', String(args.title || 'Paperboat')]) : null;
    if (!o) return {id, ok: false, error: "not an app's local page"};
    window(o.url, {title: o.title, app: true});
    return {id, ok: true, result: {}};
  };
  try {
    rmSync(sock, {force: true});
    process.env.PAPERBOAT_LAUNCHER_SOCKET = sock;
    createServer(c => {
      let buf = '';
      c.setEncoding('utf8')
        .on('error', () => {})
        .on('data', (d: string) => {
          buf += d;
          for (let nl = buf.indexOf('\n'); nl >= 0; buf = buf.slice(nl + 1), nl = buf.indexOf('\n')) {
            let reply: unknown;
            try {
              reply = answer(buf.slice(0, nl));
            } catch (e) {
              reply = {ok: false, error: (e as Error).message};
            }
            // a `close` answers once its windows have, which may be after their questions
            void Promise.resolve(reply).then(said => c.destroyed || c.write(JSON.stringify(said) + '\n'));
          }
          if (buf.length > 65536) c.destroy(); // a line that never ends
        });
    })
      .on('error', () => delete process.env.PAPERBOAT_LAUNCHER_SOCKET)
      .listen(sock, () => {
        try {
          chmodSync(sock, 0o600);
        } catch {}
      });
  } catch {
    delete process.env.PAPERBOAT_LAUNCHER_SOCKET; // no socket: the CLI starts the Launcher again, as before
  }
}

// the Launcher's window, on that page: the query when it is made, launcher:goto when it is there
const launcherWindow = (to: ReturnType<typeof goto>) => {
  const query = to
    ? {
        ...(to.page ? {page: to.page} : {}),
        ...(to.runtime ? {runtime: to.runtime} : {}),
        ...(to.hubs ? {hubs: '1'} : {}),
        ...(to.update ? {update: '1'} : {}),
      }
    : undefined;
  const w = window(launcherPage, {title: 'Paperboat Launcher', query});
  // an invitation that is being asked about goes with its window, as with Cancel
  w.once('closed', () => {
    const asked = invitations.current();
    if (asked) invitations.cancel(asked.id);
  });
  return w;
};

/** The Launcher's own window, if there is one: never an app's. */
const ownWindow = () => BrowserWindow.getAllWindows().find(x => !appPages.has(x.webContents.id));
const front = (w: BrowserWindow) => (w.isMinimized() && w.restore(), w.focus());

// The invitation of a link (join.ts), asked about in the Launcher's own window: a window of an app stays where it is
const invitations = invitationHost(hubStateStore, {
  // a window that is only now being made asks for it itself, once it is there (invitation:current)
  show: invitation => ownWindow()?.webContents.send('launcher:invitation', invitation),
  open(hub) {
    hubStateStore().setActive({kind: 'remote', hub});
    ownWindow()?.webContents.send('launcher:joined', hub);
  },
});
const makeHubOn = hubMaker(hubStateStore);
ipcMain.handle('hub:remote:make', (e, through: unknown, name: unknown) => (launcherOnly(e), makeHubOn(String(through), String(name))));
// a Join on its way is waited for before Paperboat quits (the last window closed, or Quit): the link may be used up by
// then, and only this run would have the sign-in it gave
app.on('will-quit', e => {
  const pending = invitations.pending() ?? (reopens.size ? Promise.allSettled(reopens) : null);
  if (!pending) return;
  e.preventDefault();
  // a window opened meanwhile keeps Paperboat running
  void pending.finally(() => BrowserWindow.getAllWindows().length || app.quit());
});
/** A link the system handed over: an argument of a start, or macOS's event. Nothing else of that start is looked at. */
function followLink(arg: string) {
  front(ownWindow() ?? launcherWindow(null));
  const link = appLink(arg);
  if (link) void invitations.follow(link);
}

// a toast of the Launcher's catalogue (src/messages.ts) on its window, made when there is none
function say(id: string, values: Record<string, string>) {
  const w = ownWindow() ?? launcherWindow(null);
  const send = () => w.webContents.send('launcher:say', id, values);
  if (w.webContents.isLoading()) w.webContents.once('dom-ready', send);
  else send();
  front(w);
}

// A --reopen command an app handed over, run by the Launcher's page as a job of its own, in sight until it is done
function runInLauncher(words: string[]) {
  const w = ownWindow() ?? launcherWindow(null);
  const send = () => w.webContents.send('launcher:job', words);
  if (w.webContents.isLoading()) w.webContents.once('dom-ready', send);
  else send();
  front(w);
}

// A results file (.pbr) handed to the Launcher: its app's page on the file's folder, the file opened there (results.ts).
// A manifest that can't be read opens as a file no app wrote.
async function openResults(file: string) {
  let origin: string | undefined;
  try {
    origin = (await pbrHead(await openAsBlob(file)))?.app;
  } catch {}
  const apps = (await keptApps(argv => t.call(argv)).catch(() => [])) as ListedApp[];
  const to = resultsApp(origin, Array.isArray(apps) ? apps : []);
  if (!to) return say('launcher.msg.results-no-app', {file: basename(file)});
  try {
    const s = (await t.call(['app', 'open', to.name, dirname(file), '--no-open'])) as {url: string};
    window(withOpen(s.url, basename(file)), {title: to.label, app: true});
  } catch (e) {
    say('launcher.msg.results-failed', {file: basename(file), app: to.label, error: e instanceof Error ? e.message : String(e)});
  }
}

// the Launcher page's channels: only its bundled page (the frame that sent it), never an app's window or a page elsewhere
const launcherOnly = (e: IpcMainEvent | IpcMainInvokeEvent) => {
  if (fileOf(e.senderFrame?.url ?? '') !== launcherPage) throw new Error('not for this page');
};

// a Stop's sessions (an app's, one, or all), read now and with no hub's scope, as the command it runs next reads them:
// each one's windows closed first. `kept`: a window stays, and so does the session; the page stops the others
ipcMain.handle('pb:close-for-stop', async (e, of: {app?: string; id?: string}) => {
  launcherOnly(e);
  const list = (await t.call(['session', 'list']).catch(() => [])) as {id: string; app: string; port: number; key?: string}[];
  const found: {id: string; app: string; name: string; kept: boolean}[] = [];
  for (const s of list) {
    if ((of.app !== undefined && s.app !== of.app) || (of.id !== undefined && s.id !== of.id)) continue;
    found.push({id: s.id, app: s.app, name: nameOf(s), kept: !(await closeWindowsOn(s.port))});
  }
  // the page that asked went meanwhile: what its Stop closed is stopped here
  if (e.sender.isDestroyed()) for (const s of found) if (!s.kept) stopSession(s);
  return found;
});

// the app an `app open <app>` or `example open <id>` opens, while one is stopping: an example's from the CLI (its id's
// group isn't its app: hubs/<name> runs in malachite)
async function opening(argv: string[]) {
  if (argv[1] !== 'open' || !stopping.size) return undefined;
  if (argv[0] === 'app') return argv[2];
  if (argv[0] !== 'example') return undefined;
  const list = (await t.call(['example', 'list']).catch(() => [])) as {id: string; app: string}[];
  return list.find(x => x.id === argv[2])?.app;
}
// settings.json (paperboat-ui#124) for the Launcher's page: read and written by the CLI (its lock), the patch on its
// stdin. A write not done in 10 s is killed and fails, as the apps' servers do: it can't land later over a newer pick.
// The flush (the page going) is the same write, nothing waited for: main outlives the page.
function settingsCli(argv: string[], input?: string): Promise<unknown> {
  return new Promise((resolve, reject) => {
    const p = spawn(bin, [...argv, '--json'], {env, stdio: [input === undefined ? 'ignore' : 'pipe', 'pipe', 'pipe']});
    let out = '';
    const late = setTimeout(() => (p.kill('SIGKILL'), reject(new Error(`paperboat ${argv.join(' ')}: no answer in 10 s`))), 10_000);
    p.stdout!.on('data', d => (out += d));
    p.on('error', e => (clearTimeout(late), reject(e)));
    p.on('close', code => {
      clearTimeout(late);
      let j: unknown;
      try {
        j = JSON.parse(out);
      } catch {
        /* not JSON */
      }
      if (code === 0 && j !== undefined) resolve(j);
      else reject(new Error((j as {error?: string} | undefined)?.error ?? `paperboat ${argv.join(' ')} failed (${code})`));
    });
    if (input !== undefined) p.stdin!.on('error', () => {}), p.stdin!.end(input);
  });
}
ipcMain.handle('settings:get', e => (launcherOnly(e), settingsCli(['settings'])));
ipcMain.handle('settings:set', (e, patch: unknown) => (launcherOnly(e), settingsCli(['settings', 'set'], JSON.stringify(patch))));
ipcMain.on(
  'settings:flush',
  (e, patch: unknown) => (launcherOnly(e), void settingsCli(['settings', 'set'], JSON.stringify(patch)).catch(() => {})),
);

// what a page's Console runs ends when that page goes: its window closed, its renderer gone, another page loaded. With
// the Launcher itself it ends by the transport's own means, a crash too.
const typedOn = new WeakMap<WebContents, AbortController>();
function pageSignal(page: WebContents) {
  if (!typedOn.has(page)) {
    typedOn.set(page, new AbortController());
    const gone = () => (typedOn.get(page)!.abort(), typedOn.set(page, new AbortController()));
    page.on('did-navigate', gone);
    page.on('render-process-gone', gone);
    page.once('destroyed', gone);
  }
  return typedOn.get(page)!.signal;
}

ipcMain.handle('pb:call', async (e, id: number, argv: string[], json: boolean, run?: string): Promise<CallResult> => {
  launcherOnly(e);
  const signal = run === undefined ? undefined : pageSignal(e.sender);
  const app = await opening(argv);
  if (app) await stopping.get(app);
  try {
    const onLine = (line: string) => !e.sender.isDestroyed() && e.sender.send('pb:line', id, line);
    const called = transportForActiveHub(argv).call(argv, onLine, json, signal, run);
    if (argv.includes('--reopen')) {
      reopens.add(called);
      void called.catch(() => {}).finally(() => reopens.delete(called));
    }
    return {ok: true, value: await called};
  } catch (err) {
    const c = err instanceof CliError ? err : null;
    return {ok: false, error: (err as Error).message, code: c?.code ?? 1, extra: c?.extra ?? {}};
  }
});
ipcMain.on('pb:stream', (e, id: number, argv: string[]) => {
  launcherOnly(e);
  const sender: WebContents = e.sender;
  const wid = sender.id;
  streams.follow(
    wid,
    id,
    t.stream(argv, item => !sender.isDestroyed() && sender.send('pb:item', id, item)),
    () => !sender.isDestroyed() && sender.send('pb:ended', id),
  );
  if (!followed.has(wid)) {
    followed.add(wid);
    // a reload or another page: what the page before followed stops with it
    sender.on('did-navigate', () => streams.stopPage(wid));
    sender.once('destroyed', () => (streams.stopPage(wid), followed.delete(wid)));
  }
});
ipcMain.on('pb:stop', (e, id: number) => streams.stop(e.sender.id, id));
ipcMain.on('pb:window', (e, url: string, title: string) => {
  launcherOnly(e);
  const target = allowedAppWindowTarget(url, hubStateStore().read().remoteHubs);
  if (!target) return;
  if (target.kind === 'local') window(url, {title, app: true});
  else window(url, {title, app: true, remote: target.hub});
});
ipcMain.handle('app:open-folder', async (e, hubPath: unknown): Promise<OpenFolderResult> => {
  launcherOnly(e);
  if (remoteAppPages.has(e.sender.id)) return {ok: false, reason: 'not_hub', message: 'Disabled for remote windows.'};
  const checked = validateOpenHubFolder(hubPath);
  if (!checked.ok) return checked;
  const err = await shell.openPath(checked.path);
  if (err) return {ok: false, reason: 'os_error', message: err};
  return {ok: true};
});
// Reveal folder on the Stations page: the folder itself, or the one a file is in, opened as the Hubs window's is.
// openPath, never showItemInFolder: on Linux that asks the desktop portal, which can sit 25 s while the file manager starts.
ipcMain.handle('app:reveal-folder', async (e, path: unknown): Promise<OpenFolderResult> => {
  launcherOnly(e);
  if (remoteAppPages.has(e.sender.id)) return {ok: false, message: 'Disabled for remote windows.'};
  if (typeof path !== 'string' || !isAbsolute(path)) return {ok: false, reason: 'missing', message: 'The path must be absolute.'};
  let folder: string;
  try {
    folder = statSync(path).isDirectory() ? path : dirname(path); // never a file: opening one would run or edit it
  } catch {
    return {ok: false, reason: 'missing', message: `Folder not found: ${path}`};
  }
  const err = await shell.openPath(folder);
  return err ? {ok: false, reason: 'os_error', message: err} : {ok: true};
});
ipcMain.handle('hub:state:get', e => (launcherOnly(e), hubStateStore().read()));
ipcMain.handle('hub:state:set-active', (e, scope: unknown) => (launcherOnly(e), hubStateStore().setActive(scope)));
ipcMain.handle('hub:remote:save', (e, input: {url: string; name?: string}) => (launcherOnly(e), hubStateStore().saveRemoteHub(input)));
ipcMain.handle('hub:remote:remove', (e, idOrUrl: unknown) => {
  launcherOnly(e);
  if (typeof idOrUrl !== 'string' || !idOrUrl) throw new Error('Invalid remote hub identifier');
  return hubStateStore().removeRemoteHub(idOrUrl);
});
const remoteOriginPartitions = new Set<string>();
function remotePartitionFor(hub: {id: string; url: string}) {
  const partName = remoteHubPartition(hub.id);
  const part = session.fromPartition(partName);
  const hubOrigin = new URL(hub.url).origin;
  const key = `${partName}:${hubOrigin}`;
  if (!remoteOriginPartitions.has(key)) {
    remoteOriginPartitions.add(key);
    part.webRequest.onBeforeSendHeaders({urls: [`${hubOrigin}/h/*`]}, (details, callback) => {
      if (details.method !== 'GET' && details.method !== 'HEAD' && !details.requestHeaders.Origin && !details.requestHeaders.origin) {
        details.requestHeaders.Origin = hubOrigin;
      }
      callback({requestHeaders: details.requestHeaders});
    });
  }
  return {part, hubOrigin};
}

ipcMain.handle(
  'hub:remote:fetch',
  async (
    e,
    hubId: string,
    url: string,
    init?: {method?: string; headers?: Record<string, string>; body?: string},
  ): Promise<RemoteFetchResult> => {
    launcherOnly(e);
    const saved = hubStateStore().read().remoteHubs;
    const matched = saved.find(h => h.id === hubId) ?? matchSavedRemoteHub(url, saved);
    if (!matched || !matchSavedRemoteHub(url, [matched])) {
      return {ok: false, status: 403, body: '', error: 'URL is not on a saved remote hub.'};
    }
    const {part, hubOrigin} = remotePartitionFor(matched);
    const method = init?.method ?? 'GET';
    const headers: Record<string, string> = {...init?.headers};
    if (method !== 'GET' && method !== 'HEAD' && !headers.origin && !headers.Origin) {
      headers.origin = hubOrigin;
    }
    try {
      const res = await part.fetch(url, {
        method,
        headers,
        body: init?.body,
        credentials: 'include',
        signal: AbortSignal.timeout(15_000),
      });
      const body = await res.text();
      return {ok: res.ok, status: res.status, body};
    } catch (err) {
      return {ok: false, status: 0, body: '', error: err instanceof Error ? err.message : String(err)};
    }
  },
);
ipcMain.handle('hub:remote:sign-in', async (e, hubUrl: string, title?: string): Promise<boolean> => {
  launcherOnly(e);
  const parsed = parseRemoteHubUrl(hubUrl);
  if (!parsed) return false;
  const saved = hubStateStore().saveRemoteHub({url: parsed.url, name: title});
  const w = window(`${parsed.url}/auth/sign-in`, {title: title || saved.name || 'Sign in', app: true, remote: saved});
  return new Promise(resolve => {
    let done = false;
    const finish = (ok: boolean) => {
      if (done) return;
      done = true;
      resolve(ok);
    };
    w.webContents.on('did-navigate', (_ev, to) => {
      if (to.startsWith(`${parsed.url}/`) && !to.includes('/auth/sign-in')) {
        finish(true);
        if (!w.isDestroyed()) w.close();
      }
    });
    w.once('closed', () => finish(false));
  });
});
ipcMain.handle('invitation:current', e => (launcherOnly(e), invitations.current()));
ipcMain.handle('invitation:follow', (e, address: unknown) => {
  launcherOnly(e);
  const link = pageLink(String(address));
  if (!link) return false;
  front(ownWindow() ?? launcherWindow(null));
  void invitations.follow(link);
  return true;
});
ipcMain.on('invitation:join', (e, id: unknown, name: unknown) => (launcherOnly(e), void invitations.join(Number(id), String(name))));
ipcMain.on('invitation:retry', (e, id: unknown) => (launcherOnly(e), void invitations.retry(Number(id))));
ipcMain.on('invitation:cancel', (e, id: unknown) => (launcherOnly(e), invitations.cancel(Number(id))));
ipcMain.handle('hub:stations:list', (e, hubPath: unknown) => {
  launcherOnly(e);
  const checked = validateOpenHubFolder(hubPath);
  if (!checked.ok) throw new Error(checked.message);
  return discoverHubPstFiles(checked.path, {includeAbsolutePath: true});
});
ipcMain.handle('hub:stations:rename', (e, hubPath: unknown, oldRelPath: unknown, newRelPath: unknown) => {
  launcherOnly(e);
  const checked = validateOpenHubFolder(hubPath);
  if (!checked.ok) throw new Error(checked.message);
  if (typeof oldRelPath !== 'string' || typeof newRelPath !== 'string') throw new Error('Invalid station path');
  return renameHubStation(checked.path, oldRelPath, newRelPath);
});
ipcMain.handle('hub:stations:delete', (e, hubPath: unknown, relPath: unknown) => {
  launcherOnly(e);
  const checked = validateOpenHubFolder(hubPath);
  if (!checked.ok) throw new Error(checked.message);
  if (typeof relPath !== 'string') throw new Error('Invalid station path');
  trashHubStation(checked.path, relPath);
  return {ok: true};
});
// after an update (pb#61): the new bundle starts once this one has quit; quitting closes every window as the
// user's quit does (an app's busy page asks first, an app's last window stops its session)
ipcMain.on('launcher:relaunch', e => {
  launcherOnly(e);
  // a link was asked about by this run: it is not handed to the next one
  app.relaunch({args: withoutLinks(process.argv.slice(1))});
  app.quit();
});
// Help (pb#62): the site's manual for this version (v<version>, dev for a dev build) when the site built it
// (sites.json lists every tag; one without docs has no status and the repo for its url), else its default one;
// offline, the default one too
const SITE = 'https://paperboatlab.org/';
async function docsUrl(version: string) {
  const want = version.endsWith('-dev') ? 'dev' : `v${version}`;
  try {
    const sites = (await (await fetch(`${SITE}sites.json`, {signal: AbortSignal.timeout(5000)})).json()) as {
      site: string;
      versions?: {version: string; url: string; status?: string}[];
    }[];
    const v = sites
      .find(s => s.site === 'paperboat')
      ?.versions?.find(v => v.version === want && (v.status === 'ok' || v.status === 'stale')); // stale: the last good build, still served
    if (v) return new URL(v.url, SITE).href;
  } catch {}
  return `${SITE}paperboat/`;
}
ipcMain.on('launcher:docs', (e, version: unknown) => {
  launcherOnly(e);
  void docsUrl(String(version)).then(external);
});
ipcMain.handle('pb:folder', async (e, title: string) => {
  launcherOnly(e);
  const w = windowUnder(e.sender) ?? BrowserWindow.fromWebContents(e.sender);
  const r = await (w
    ? dialog.showOpenDialog(w, {title, properties: ['openDirectory', 'createDirectory']})
    : dialog.showOpenDialog({title, properties: ['openDirectory']}));
  return r.canceled ? null : r.filePaths[0];
});
ipcMain.handle('pb:file', async (e, types: string[], title: string) => {
  launcherOnly(e);
  const w = windowUnder(e.sender) ?? BrowserWindow.fromWebContents(e.sender);
  const options = {title, properties: ['openFile' as const], filters: filters(types)};
  const r = await (w ? dialog.showOpenDialog(w, options) : dialog.showOpenDialog(options));
  return r.canceled ? null : r.filePaths[0];
});

// every page's own window keys (WindowKeys): only the window the page is in, and only the page itself, never a
// frame in it
const own = (e: IpcMainEvent | IpcMainInvokeEvent) =>
  e.senderFrame && !e.senderFrame.parent ? (windowUnder(e.sender) ?? BrowserWindow.fromWebContents(e.sender)) : null;
ipcMain.on('win:minimize', e => own(e)?.minimize());
ipcMain.on('win:maximize', e => {
  const w = own(e);
  if (w) w.isMaximized() ? w.unmaximize() : w.maximize();
});
ipcMain.on('win:close', e => own(e)?.close());
// the interface scale (the kit's useScale)
ipcMain.on('win:zoom', (e, factor: unknown) => {
  if (factor !== 0.75 && factor !== 1 && factor !== 1.25) return;
  const w = own(e);
  if (!w || windowUnder(e.sender)) return; // the view over it takes the window's size, never gives it one
  if (remoteAppPages.has(e.sender.id)) chosen.set(e.sender.id, factor);
  zoom(w, factor);
});
ipcMain.handle('win:is-maximized', e => own(e)?.isMaximized() ?? false);

// an app's page as a PDF (window-preload.ts): only the page that asks, and only for a person's click or key in its
// window, taken as they ask and spent when the page has drawn what goes on the paper
const printing = new Set<number>(); // webContents ids with a press taken for a PDF
const LETTER = new Set('BZ CA CL CO CR GT MX NI PA PH PR SV US VE'.split(' ')); // countries on Letter (CLDR); else A4
ipcMain.handle('win:pdf-press', e => {
  const id = e.sender.id;
  const taken = appPages.has(id) && !!e.senderFrame && !e.senderFrame.parent && pressed(id);
  if (taken) printing.add(id);
  return taken;
});
ipcMain.handle('win:pdf', e => {
  if (!e.senderFrame || e.senderFrame.parent || !printing.delete(e.sender.id)) throw new Error('not for this page');
  const pageSize = LETTER.has(app.getLocaleCountryCode()) ? 'Letter' : 'A4';
  return e.sender.printToPDF({printBackground: true, preferCSSPageSize: true, pageSize});
});

// an app's page names its files with unsaved work, and says how the save it was asked for went (window-preload.ts)
const fromAppPage = (e: IpcMainEvent) => appPages.has(e.sender.id) && !!e.senderFrame && !e.senderFrame.parent;
ipcMain.on('win:unsaved', (e, files: unknown, keys: unknown, running?: unknown) => {
  if (!fromAppPage(e)) return;
  if (typeof keys === 'number' && keys >= 0 && keys <= 64) keysInset.set(e.sender.id, keys);
  closes.declare(e.sender.id, readFiles(files), running === true);
});
ipcMain.on('win:saved', (e, n: unknown, why: unknown) => {
  if (fromAppPage(e) && typeof n === 'number') closes.saved(e.sender.id, n, why === undefined ? undefined : readWhy(why));
});
// the question's own page, over the window it asks about
const askedAbout = (e: IpcMainEvent | IpcMainInvokeEvent) => (launcherOnly(e), windowUnder(e.sender)?.webContents.id);
ipcMain.handle('ask:question', e => {
  const id = askedAbout(e);
  return (id !== undefined && closes.question(id)) || null;
});
ipcMain.on('ask:answer', (e, answer: unknown) => {
  const id = askedAbout(e);
  if (id !== undefined && (answer === 'save' || answer === 'discard' || answer === 'cancel')) closes.answer(id, answer);
});

// the hub's key in an app's window: the Hubs window over it. Only for the window's own app, right after a click or key
// in it: a local app's page, on the server the window is on, says its folder (its Start page none); a remote hub's page,
// on that hub and past its sign-in, says nothing: the hub is the window's
ipcMain.on('win:hubs', async (e, folder: unknown, keys: unknown) => {
  const w = own(e),
    id = e.sender.id;
  if (!w || !appPages.has(id)) return;
  const at = e.senderFrame!.url,
    remote = remoteAppPages.get(id);
  let on: {kind: 'local'; path: string} | {kind: 'remote'; url: string};
  if (remote) {
    const hub = matchSavedRemoteHub(at, [remote]);
    if (!hub || new URL(at).pathname.startsWith(`${new URL(remote.url).pathname}/auth/`)) return;
    on = {kind: 'remote', url: remote.url};
  } else {
    // (a Start page is on no folder: the view then has no hub as the window's)
    if (new URL(at).origin !== origins.get(id) || (folder !== undefined && typeof folder !== 'string')) return;
    on = {kind: 'local', path: folder ?? ''};
  }
  if (!pressed(id)) return;
  const app = await appIn(w),
    // where the page's window keys are, for the view's: it says, so no further in than a frame would put them
    inset = typeof keys === 'number' && keys >= 0 && keys <= 64 ? {keys: String(keys)} : {};
  if (!w.isDestroyed()) showHubsOver(w, {...on, ...inset, app}, {file: launcherPage, preload: join(__dirname, 'preload.cjs')});
});
// the Hubs window chose a hub, or none, for the window under it: null once the app is asked, else why it can't go
ipcMain.handle('view:go', async (e, to: unknown): Promise<string | null> => {
  launcherOnly(e);
  const w = windowUnder(e.sender),
    at = readTo(to);
  if (!w || !at) return null;
  return switches.to(w, at, () => closeHubsOver(w));
});
ipcMain.on('view:drawn', e => {
  launcherOnly(e);
  overDrawn(e.sender);
});
ipcMain.on('view:close', e => {
  launcherOnly(e);
  const w = windowUnder(e.sender);
  if (w) closeHubsOver(w);
});

// an app's window: the system's dialogs, parented to it, and real paths
const filters = (types: string[]) =>
  types.length
    ? [
        {name: types.map(x => `.${x}`).join(', '), extensions: types},
        {name: 'All files', extensions: ['*']},
      ]
    : [];
const localOnly = (e: IpcMainEvent | IpcMainInvokeEvent) => {
  if (remoteAppPages.has(e.sender.id)) throw new Error('local filesystem access is disabled for remote hub windows');
};
const parent = (e: IpcMainInvokeEvent) => BrowserWindow.fromWebContents(e.sender)!;
ipcMain.handle('app:file', async (e, types: string[], title: string) => {
  localOnly(e);
  const r = await dialog.showOpenDialog(parent(e), {title: title || undefined, properties: ['openFile'], filters: filters(types)});
  return r.canceled ? null : r.filePaths[0];
});
ipcMain.handle('app:folder', async (e, title: string, from: unknown) => {
  localOnly(e);
  const r = await dialog.showOpenDialog(parent(e), {
    title: title || undefined,
    defaultPath: await startFolder(from),
    properties: ['openDirectory', 'createDirectory'],
  });
  return r.canceled ? null : r.filePaths[0];
});
ipcMain.handle('app:save', async (e, name: string, types: string[], title: string) => {
  localOnly(e);
  // a taken name asks before replacing: macOS and Windows always do, GTK only when told
  const r = await dialog.showSaveDialog(parent(e), {
    title: title || undefined,
    defaultPath: name || undefined,
    filters: filters(types),
    properties: ['showOverwriteConfirmation', 'createDirectory'],
  });
  return r.canceled || !r.filePath ? null : r.filePath;
});
ipcMain.on('app:reveal', (e, path: unknown) => {
  if (remoteAppPages.has(e.sender.id)) return;
  if (typeof path === 'string' && isAbsolute(path)) shell.showItemInFolder(path);
});

// A remote hub's session, before its first page loads: what its requests may reach (remote-reach.ts). A request of
// no window is the Launcher's own (hub:remote:fetch) or a page's worker's: it may reach the hubs the person saved
function confine(s: BrowserSession) {
  s.webRequest.onBeforeRequest((d, done) => {
    const own = remoteAppPages.get(d.webContentsId ?? -1);
    const hubs = (own ? [own] : hubStateStore().read().remoteHubs).map(h => h.url);
    done({cancel: !mayReach(d.url, hubs)});
  });
}

// What a page may ask of the system (permissions.ts), set on every session as it is made: a remote hub's is guarded
// before its first page loads, its sign-in page too
function guard(s: BrowserSession) {
  const remote = () => s !== session.defaultSession;
  s.setPermissionRequestHandler((_c, permission, grant, details) => grant(mayAsk(permission, details.requestingUrl, remote())));
  s.setPermissionCheckHandler((_c, permission, origin, details) => mayAsk(permission, origin || details.requestingUrl, remote()));
  s.setDevicePermissionHandler(() => false); // USB, serial and HID: no page of ours uses one
}
app.on('session-created', guard);
// Web Bluetooth takes the first device it finds unless the window answers: none
app.on('web-contents-created', (_e, contents) =>
  contents.on('select-bluetooth-device', (e, _devices, pick) => (e.preventDefault(), pick(''))),
);

app.setName('Paperboat Launcher');
// A browser keeps six requests open to one address, and a window of an app holds its event stream for as long as it is
// open: the sixth window of one app then stopped them all, and nothing typed was saved. The apps of this computer are
// at 127.0.0.1, and requests to that address alone don't count against the six.
app.commandLine.appendSwitch('ignore-connections-limit', '127.0.0.1');
// the Launcher keeps its state with its home, so a second home (a test's) is a second instance
if (process.env.PAPERBOAT_HOME) app.setPath('userData', join(process.env.PAPERBOAT_HOME, 'launcher'));
// `--version`: the version and out, before any window or lock (the packages' start check).
// A second start hands over its own command line as it was typed: the `argv` Chromium gives the first
// instance has the switches moved before the arguments, so `--open <url>` no longer has its url after it
if (process.argv.includes('--version')) console.log(PAPERBOAT_VERSION), app.exit(0);
else if (!app.requestSingleInstanceLock({argv: process.argv})) app.quit();
else {
  // a second start hands its command line here: an app's window, or the Launcher's
  app.on('second-instance', (_e, chromium, cwd, data) => {
    const argv = (data as {argv?: string[]} | undefined)?.argv ?? chromium;
    // a start with a link is the link and nothing else: what stands beside it opens no page, file or program
    const linked = argv.find(isAppLink);
    if (linked) return followLink(linked);
    const o = opened(argv);
    if (o) return void window(o.url, {title: o.title, app: true});
    const results = pbrArg(argv, cwd);
    if (results) return void openResults(results);
    const to = goto(argv);
    const w = ownWindow();
    if (!w) return void launcherWindow(to);
    if (to) w.webContents.send('launcher:goto', to);
    front(w);
  });
  // macOS hands a link over as an event, one that started the app before it is ready
  let early: string | undefined;
  app.on('open-url', (e, url) => {
    e.preventDefault();
    if (app.isReady()) followLink(url);
    else early = url;
  });
  app.whenReady().then(() => {
    nativeTheme.themeSource = look().theme;
    // Screenshot and annotate (the kit's): a page's getDisplayMedia shares its own window, without a picker;
    // never another window, the screen, or an iframe's embedder (displayMedia.ts). null refuses
    session.defaultSession.setDisplayMediaRequestHandler((request, grant) => {
      const frame = displayMediaGrant(request.frame);
      grant(frame ? {video: frame} : null);
    });
    listenForOpen();
    const linked = early ?? process.argv.find(isAppLink),
      o = linked ? null : opened(process.argv),
      results = linked ? null : pbrArg(process.argv);
    if (linked) followLink(linked);
    else if (o) window(o.url, {title: o.title, app: true});
    else if (results) void openResults(results);
    else launcherWindow(goto(process.argv));
    app.on('activate', () => BrowserWindow.getAllWindows().length || launcherWindow(null));
  });
}
app.on('window-all-closed', () => process.platform !== 'darwin' && app.quit());
