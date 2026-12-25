// A page of the Launcher's over an app's window: the Hubs window (paperboat#757), and the question about unsaved work as
// the window closes (#698). It is a view of its own, the size of the window under it, so the app's page, a remote hub's
// above all, is never given what it shows, and can neither read nor press it. One per window, and over it only once its
// page has drawn: until then, and if it never does, the window under it is as usable as before.

import {type BrowserWindow, WebContentsView, type WebContents} from 'electron';

/** The hub of the window under the view (a folder of this computer, or a saved remote hub's address), the app it shows
 *  and how far from the right edge its window keys are. */
export type Over = ({kind: 'local'; path: string} | {kind: 'remote'; url: string}) & {app: string; keys?: string};

const views = new Map<BrowserWindow, {view: WebContentsView; show: () => void; close: () => void}>();

/** The window a view lies over, for the page in the view; else undefined. */
export const windowUnder = (contents: WebContents) => [...views].find(([, v]) => v.view.webContents === contents)?.[0];
/** The page over a window, if one is open. */
export const pageOver = (w: BrowserWindow) => views.get(w)?.view.webContents;
export const closeHubsOver = (w: BrowserWindow) => views.get(w)?.close();
/** A view's page has drawn: the view goes over its window. */
export const overDrawn = (contents: WebContents) => [...views.values()].find(v => v.view.webContents === contents)?.show();

export function showHubsOver(w: BrowserWindow, over: Over, page: Page) {
  const {kind, ...where} = over;
  showOver(w, {over: kind, ...where}, page);
}

/** The question about unsaved work (src/CloseQuestion.tsx) over `w`, in the Hubs window's place if that is up. `keys`:
 *  how far from the right edge the window's own keys are. `gone` once, if the view goes by itself: whether it had drawn
 *  (one that doesn't in 5 s goes). */
export function showQuestionOver(w: BrowserWindow, keys: number | undefined, page: Page, gone: (drawn: boolean) => void) {
  closeHubsOver(w);
  if (w.isMinimized()) w.restore();
  w.focus();
  showOver(w, {over: 'unsaved', ...(keys === undefined ? {} : {keys: String(keys)})}, page, gone);
}

type Page = {file: string; preload: string};

function showOver(w: BrowserWindow, query: Record<string, string>, page: Page, gone?: (drawn: boolean) => void) {
  if (views.has(w)) return;
  const view = new WebContentsView({
    webPreferences: {preload: page.preload, contextIsolation: true, sandbox: true, nodeIntegration: false},
  });
  const under = w.webContents;
  let drawn = false;
  const fit = () => {
    const [width, height] = w.getContentSize();
    view.setBounds({x: 0, y: 0, width, height});
  };
  const show = () => {
    if (w.isDestroyed()) return;
    drawn = true;
    w.contentView.addChildView(view);
    view.webContents.focus();
  };
  const close = () => {
    if (views.get(w)?.view !== view) return; // gone already, and another may have its place
    views.delete(w);
    clearTimeout(late);
    if (!w.isDestroyed()) {
      w.off('resize', fit);
      w.off('closed', close);
      under.off('did-navigate', close);
      w.contentView.removeChildView(view);
      under.focus();
    }
    if (!view.webContents.isDestroyed()) view.webContents.close();
    gone?.(drawn);
  };
  const late = gone ? setTimeout(() => drawn || close(), 5000) : undefined;
  views.set(w, {view, show, close});
  view.setBackgroundColor('#00000000'); // the window shows round the dialog, under its scrim
  fit();
  w.on('resize', fit);
  w.on('closed', close);
  under.on('did-navigate', close); // another page under it: what was asked was the one before's
  view.webContents.on('will-navigate', e => e.preventDefault());
  view.webContents.setWindowOpenHandler(() => ({action: 'deny'}));
  view.webContents.once('did-finish-load', () => view.webContents.setZoomFactor(under.getZoomFactor()));
  view.webContents.on('render-process-gone', close);
  void view.webContents.loadFile(page.file, {query}).catch(close);
}
