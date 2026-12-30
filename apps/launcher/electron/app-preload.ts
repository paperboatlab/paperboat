// An app's page in a Paperboat window: its only door, window.paperboatShell (bridge.ts Shell). No CLI.
import {contextBridge, ipcRenderer} from 'electron';
import type {Shell} from './bridge.ts';
import {closeHubChoice, exposeWindow, keysAt, leaveQuestion, pagePdf, unsavedWork, windowControls} from './window-preload.ts';

const shell: Shell = {
  pickFile: (types, title) => ipcRenderer.invoke('app:file', types ?? [], title ?? ''),
  pickFolder: (title, from) => ipcRenderer.invoke('app:folder', title ?? '', from),
  pickSave: (name, types, title) => ipcRenderer.invoke('app:save', name ?? '', types ?? [], title ?? ''),
  reveal: path => ipcRenderer.send('app:reveal', path),
};
contextBridge.exposeInMainWorld('paperboatShell', shell);
// the hub's key: the Launcher's Hubs window over this one, on the folder the page is on
exposeWindow({
  ...windowControls(),
  ...leaveQuestion(),
  ...closeHubChoice(),
  ...unsavedWork(),
  ...pagePdf(),
  showHubs: folder => ipcRenderer.send('win:hubs', folder, keysAt()),
});
