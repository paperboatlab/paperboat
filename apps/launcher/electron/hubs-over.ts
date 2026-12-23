// The Hubs window over an app's window (paperboat#757): the Launcher's own page in a view of its own, the size of the
// window under it. So the app's page, a remote hub's above all, is never given the hubs, and can neither read nor press
// the view. One per window, and over it only once its page has drawn: until then, and if it never does, the window under it
// is as usable as before.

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

export function showHubsOver(w: BrowserWindow, over: Over, page: {file: string; preload: string}) {
  if (views.has(w)) return;
  const view = new WebContentsView({
    webPreferences: {preload: page.preload, contextIsolation: true, sandbox: true, nodeIntegration: false},
  });
  const under = w.webContents;
  const fit = () => {
    const [width, height] = w.getContentSize();
    view.setBounds({x: 0, y: 0, width, height});
  };
  const show = () => {
    if (w.isDestroyed()) return;
    w.contentView.addChildView(view);
    view.webContents.focus();
  };
  const close = () => {
    if (views.get(w)?.view !== view) return; // gone already, and another may have its place
    views.delete(w);
    if (!w.isDestroyed()) {
      w.off('resize', fit);
      w.off('closed', close);
      under.off('did-navigate', close);
      w.contentView.removeChildView(view);
      under.focus();
    }
    if (!view.webContents.isDestroyed()) view.webContents.close();
  };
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
  const {kind, ...where} = over;
  void view.webContents.loadFile(page.file, {query: {over: kind, ...where}}).catch(close);
}
