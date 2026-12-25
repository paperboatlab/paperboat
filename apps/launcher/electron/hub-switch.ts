// The Hubs window over an app's window chose another hub: that window goes there, in the same app. The app is asked about
// unsaved work first, in its own words (window.paperboatWindow.onLeave), and only then does anything close. A window keeps
// its preload and cookie store for life, so to or from a hub on another computer a new window takes its place; one folder
// of this computer after another loads in the same window.

import {type BrowserWindow, dialog, ipcMain} from 'electron';
import {keptApps, type RemoteHubConnection} from '@paperboat/client';

/** Where the window goes: a folder of this computer, a saved remote hub, or the app with no hub. */
export type To = {kind: 'local'; path: string} | {kind: 'remote'; url: string} | {kind: 'none'};

export function readTo(v: unknown): To | null {
  const t = v as {kind?: unknown; path?: unknown; url?: unknown} | null | undefined;
  if (t?.kind === 'local' && typeof t.path === 'string' && t.path) return {kind: 'local', path: t.path};
  if (t?.kind === 'remote' && typeof t.url === 'string' && t.url) return {kind: 'remote', url: t.url};
  return t?.kind === 'none' ? {kind: 'none'} : null;
}

let asked = 0;
const questions = new Map<number, {n: number; go: () => void}>(); // webContents id → what it was last asked
ipcMain.on('win:leave', (e, n: unknown) => {
  const q = questions.get(e.sender.id);
  if (!q || q.n !== n || !e.senderFrame || e.senderFrame.parent) return;
  questions.delete(e.sender.id);
  q.go();
});
// `go` once the window's page says it may be left; never, when the person keeps it
function ask(w: BrowserWindow, go: () => void) {
  const n = ++asked;
  questions.set(w.webContents.id, {n, go});
  w.webContents.send('win:leave?', n);
}

export interface Windows {
  cli(argv: string[]): Promise<unknown>;
  savedHubs(): RemoteHubConnection[];
  /** The remote hub a window is on, if it is on one. */
  remoteOf(w: BrowserWindow): RemoteHubConnection | undefined;
  /** The app a window shows. */
  appIn(w: BrowserWindow): Promise<string>;
  /** Another page of this computer, in the same window. */
  move(w: BrowserWindow, url: string): void;
  /** A new window of an app, where `instead` is and hidden until it takes its place. */
  open(url: string, title: string, remote: RemoteHubConnection | undefined, instead: BrowserWindow): BrowserWindow;
}

type Running = {id: string; url: string};
const origin = (url: string) => new URL(url).origin;
type ListedApp = {name: string; label?: string; installed?: unknown};
type ListedHub = {name: string; path: string; missing?: unknown; notHub?: unknown; problem?: unknown};

// what is installed: never a question for the network (paperboat#994)
const appOnThisComputer = async (x: Windows, name: string) =>
  ((await keptApps(argv => x.cli(argv))) as ListedApp[]).find(a => a.name === name);

export function switching(x: Windows) {
  /** The window a new one is about to replace, and the new one: given up when the old one is kept. */
  const coming = new Map<BrowserWindow, BrowserWindow>();
  const closed = new Set<string>(); // the servers (their origins) asked here to close their hub
  const keep = (w: BrowserWindow) => {
    const next = coming.get(w);
    coming.delete(w);
    if (next && !next.isDestroyed()) next.destroy();
  };

  function replace(w: BrowserWindow, url: string, title: string, remote?: RemoteHubConnection) {
    keep(w);
    const next = x.open(url, title, remote, w);
    let there = false,
      max = false;
    coming.set(w, next);
    // the old one gone, the new one takes its place; closed before the new one is there, both are
    w.once('closed', () => {
      if (coming.get(w) !== next) return;
      coming.delete(w);
      if (!there) return next.destroy();
      if (max) next.maximize();
      next.show();
    });
    const failed = (_e: unknown, code: number, why: string, _url: string, main: boolean) => {
      if (!main || code === -3) return; // -3: given up for another navigation
      keep(w);
      say(w, why);
    };
    next.webContents.on('did-fail-load', failed);
    next.webContents.once('did-finish-load', () => {
      next.webContents.off('did-fail-load', failed);
      if (w.isDestroyed() || coming.get(w) !== next) return;
      there = true;
      max = w.isMaximized();
      w.close(); // a page that still holds unsaved work asks here too (will-prevent-unload), and keeping it gives the new one up
    });
  }

  const say = (w: BrowserWindow, detail: string) => {
    if (!w.isDestroyed()) void dialog.showMessageBox(w, {type: 'error', message: "Couldn't open the hub", detail});
  };

  async function go(w: BrowserWindow, app: string, to: To) {
    const here = x.remoteOf(w);
    if (to.kind === 'remote') {
      const hub = x.savedHubs().find(h => h.url === to.url);
      if (!hub || hub.url === here?.url) return;
      return replace(w, `${hub.url}/${app}/`, `${app} · ${hub.name}`, hub);
    }
    const local = await appOnThisComputer(x, app);
    // a hub of another computer closed: the app as it is on this one (its running window, else its Start page), and
    // where it isn't installed the window goes
    if (to.kind === 'none' && !local?.installed) return void w.close();
    // the hub's name, for a new window's title only: a window that stays isn't made to wait for a second list
    const hub =
      here && to.kind === 'local'
        ? ((await x.cli(['hub', 'list', '--no-counts'])) as ListedHub[]).find(h => h.path === to.path)
        : undefined;
    let page = (await x.cli(['app', 'open', app, ...(to.kind === 'local' ? [to.path] : ['--start']), '--no-open'])) as Running;
    // a server taken off its folder inside the app (its Close hub, its Open recent) is still that folder's for the CLI:
    // one known to be, this window's own or one whose hub was closed here, is started there again
    if (to.kind === 'local' && (closed.has(origin(page.url)) || (!here && origin(page.url) === origin(w.webContents.getURL())))) {
      closed.delete(origin(page.url));
      page = (await x.cli(['session', 'restart', page.id])) as Running;
    }
    if (!here) return x.move(w, page.url);
    replace(w, page.url, `${local?.label ?? app}${hub ? ` · ${hub.name}` : ''}`);
  }

  /** Why the window can't go there, else null. Said before the app is asked: nothing closes for a hub that can't open. */
  async function cantGo(app: string, to: To): Promise<string | null> {
    if (to.kind === 'remote') return x.savedHubs().some(h => h.url === to.url) ? null : 'The hub is no longer saved.';
    if (to.kind === 'none') return null;
    const local = await appOnThisComputer(x, app);
    // (a name `app list` doesn't know is a remote page's own word: it is not said back)
    if (!local?.installed) return `${local ? (local.label ?? local.name) : 'This app'} is not installed on this computer.`;
    const hub = ((await x.cli(['hub', 'list', '--no-counts'])) as ListedHub[]).find(h => h.path === to.path);
    if (!hub) return 'The hub is no longer on the list.';
    return hub.missing || hub.notHub || hub.problem ? `${hub.name} can't be opened: its folder isn't a hub that reads.` : null;
  }

  return {
    cantGo,
    /** The window was chosen another hub: it goes once its app says it may. */
    async to(w: BrowserWindow, to: To, beforeAsking: () => void): Promise<string | null> {
      const app = await x.appIn(w);
      const why = await cantGo(app, to);
      if (why || w.isDestroyed()) return why;
      beforeAsking(); // the app's question must not lie under the view
      // a hub of this computer closed: the app's own Close hub, which asks in its own words. (Asked for its Start page,
      // the CLI would give back the server running on that folder.)
      if (to.kind === 'none' && !x.remoteOf(w)) {
        closed.add(origin(w.webContents.getURL()));
        w.webContents.send('win:close-hub');
      } else ask(w, () => void go(w, app, to).catch(e => say(w, e instanceof Error ? e.message : String(e))));
      return null;
    },
    keep,
  };
}
