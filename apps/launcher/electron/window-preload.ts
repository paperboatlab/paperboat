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

export const exposeWindow = (controls = windowControls()) => contextBridge.exposeInMainWorld('paperboatWindow', controls);
