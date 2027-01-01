// window.paperboatWindow, the same in the Launcher's page and an app's, a remote hub's too: its own window's keys,
// nothing else.
import {contextBridge, ipcRenderer} from 'electron';
import type {WindowControls} from './bridge.ts';

export const windowControls = (): WindowControls => ({
  platform: process.platform,
  minimize: () => ipcRenderer.send('win:minimize'),
  toggleMaximize: () => ipcRenderer.send('win:maximize'),
  close: () => ipcRenderer.send('win:close'),
  // the interface scale (the kit's useScale): the page's layout sees a real smaller or larger viewport
  setZoom: factor => ipcRenderer.send('win:zoom', factor),
  onMaximized(fn) {
    const on = (_e: unknown, max: boolean) => fn(max);
    ipcRenderer.on('win:maximized', on);
    void ipcRenderer.invoke('win:is-maximized').then(fn);
    return () => void ipcRenderer.off('win:maximized', on);
  },
});

// the app's own question about unsaved work before its window goes to another hub (the Launcher asks win:leave?); a page
// that registers none may be left at once
export function leaveQuestion(): Required<Pick<WindowControls, 'onLeave'>> {
  let ask: ((go: () => void) => void) | undefined;
  ipcRenderer.on('win:leave?', (_e, n: number) => {
    const go = () => ipcRenderer.send('win:leave', n);
    if (ask) ask(go);
    else go();
  });
  return {
    onLeave(fn) {
      ask = fn;
      return () => void (ask === fn && (ask = undefined));
    },
  };
}

// the app's own Close hub, for the Hubs window's "Close hub" on a hub of this computer (win:close-hub)
export function closeHubChoice(): Required<Pick<WindowControls, 'onCloseHub'>> {
  let run: (() => void) | undefined;
  ipcRenderer.on('win:close-hub', () => run?.());
  return {
    onCloseHub(fn) {
      run = fn;
      return () => void (run === fn && (run = undefined));
    },
  };
}

// the app's unsaved files and how they are saved (win:save?), for the Launcher's question as the window closes: it is
// given the names as text, and whether the save worked. A page that names none is asked about as before
export function unsavedWork(): Required<Pick<WindowControls, 'unsaved'>> {
  let save: (() => unknown) | undefined;
  ipcRenderer.on('win:save?', async (_e, n: number) => {
    try {
      await save?.();
      ipcRenderer.send('win:saved', n);
    } catch (e) {
      ipcRenderer.send('win:saved', n, String((e as {message?: unknown} | null)?.message ?? e));
    }
  });
  return {
    unsaved(files, fn, running) {
      save = fn;
      ipcRenderer.send('win:unsaved', files, keysAt(), !!running);
    },
  };
}

// the app's page as a PDF (win:pdf), for its own Export: the press is taken as the person asks, the print made when
// `ready` has drawn what goes on the paper
export function pagePdf(): Required<Pick<WindowControls, 'printPdf'>> {
  return {
    async printPdf(ready) {
      if (!(await ipcRenderer.invoke('win:pdf-press'))) return null;
      if ((await ready()) === false) return null;
      return ipcRenderer.invoke('win:pdf');
    },
  };
}

/** How far from the right edge the page draws its window keys (the kit's WindowKeys), for the Hubs window's to lie on
 *  them; undefined where it draws none. */
export function keysAt() {
  const box = document.querySelector('.window-keys')?.getBoundingClientRect();
  return box && window.innerWidth - box.right;
}

export const exposeWindow = (controls = windowControls()) => contextBridge.exposeInMainWorld('paperboatWindow', controls);
