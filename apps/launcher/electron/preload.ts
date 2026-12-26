// The page's only door: window.paperboat (electron/bridge.ts).
import {contextBridge, ipcRenderer} from 'electron';
import type {Bridge, Goto} from './bridge.ts';
import {exposeWindow} from './window-preload.ts';

let next = 1;
const lines = new Map<number, (l: string) => void>();
const items = new Map<number, (i: unknown) => void>();
ipcRenderer.on('pb:line', (_e, id: number, l: string) => lines.get(id)?.(l));
ipcRenderer.on('pb:item', (_e, id: number, i: unknown) => items.get(id)?.(i));
// a toast the main process says, kept until the page listens: it may come before the page has drawn
const unsaid: [string, Record<string, string>][] = [];
let sayTo: ((id: string, values: Record<string, string>) => void) | null = null;
ipcRenderer.on('launcher:say', (_e, id: string, values: Record<string, string>) => (sayTo ? sayTo(id, values) : unsaid.push([id, values])));

const bridge: Bridge = {
  home: process.env.HOME,
  async call(argv, json, onLine) {
    const id = next++;
    lines.set(id, onLine);
    try {
      return await ipcRenderer.invoke('pb:call', id, argv, json);
    } finally {
      lines.delete(id);
    }
  },
  stream(argv, onItem) {
    const id = next++;
    items.set(id, onItem);
    ipcRenderer.send('pb:stream', id, argv);
    return () => {
      items.delete(id);
      ipcRenderer.send('pb:stop', id);
    };
  },
  openWindow: (url, title) => ipcRenderer.send('pb:window', url, title),
  closeForStop: of => ipcRenderer.invoke('pb:close-for-stop', of),
  openFolder: hubPath => ipcRenderer.invoke('app:open-folder', hubPath),
  pickFolder: title => ipcRenderer.invoke('pb:folder', title),
  pickFile: (types, title) => ipcRenderer.invoke('pb:file', types, title),
  revealFolder: path => ipcRenderer.invoke('app:reveal-folder', path),
  relaunch: () => ipcRenderer.send('launcher:relaunch'),
  goToHub: to => ipcRenderer.invoke('view:go', to),
  closeView: () => ipcRenderer.send('view:close'),
  viewDrawn: () => ipcRenderer.send('view:drawn'),
  closeQuestion: () => ipcRenderer.invoke('ask:question'),
  onCloseQuestion(fn) {
    const on = (_e: unknown, q: Parameters<typeof fn>[0]) => fn(q);
    ipcRenderer.on('ask:changed', on);
    return () => void ipcRenderer.off('ask:changed', on);
  },
  answerClose: answer => ipcRenderer.send('ask:answer', answer),
  openDocs: version => ipcRenderer.send('launcher:docs', version),
  hubStateGet: () => ipcRenderer.invoke('hub:state:get'),
  hubStateSetActive: scope => ipcRenderer.invoke('hub:state:set-active', scope),
  hubRemoteSave: input => ipcRenderer.invoke('hub:remote:save', input),
  hubRemoteRemove: idOrUrl => ipcRenderer.invoke('hub:remote:remove', idOrUrl),
  hubRemoteFetch: (hubId, url, init) => ipcRenderer.invoke('hub:remote:fetch', hubId, url, init),
  hubRemoteSignIn: (hubUrl, title) => ipcRenderer.invoke('hub:remote:sign-in', hubUrl, title),
  hubStationsList: hubPath => ipcRenderer.invoke('hub:stations:list', hubPath),
  hubStationRename: (hubPath, oldRelPath, newRelPath) => ipcRenderer.invoke('hub:stations:rename', hubPath, oldRelPath, newRelPath),
  hubStationDelete: (hubPath, relPath) => ipcRenderer.invoke('hub:stations:delete', hubPath, relPath),
  onSessions(fn) {
    const on = () => fn();
    ipcRenderer.on('launcher:sessions', on);
    return () => void ipcRenderer.off('launcher:sessions', on);
  },
  settingsGet: () => ipcRenderer.invoke('settings:get'),
  settingsSet: patch => ipcRenderer.invoke('settings:set', patch),
  settingsFlush: patch => ipcRenderer.send('settings:flush', patch),
  onSettings(fn) {
    const on = (_e: unknown, raw: unknown) => fn(raw);
    ipcRenderer.on('launcher:settings', on);
    return () => void ipcRenderer.off('launcher:settings', on);
  },
  onSay(fn) {
    for (const [id, values] of unsaid.splice(0)) fn(id, values);
    sayTo = fn;
    return () => void (sayTo === fn && (sayTo = null));
  },
  onGoto(fn) {
    const on = (_e: unknown, to: Goto) => fn(to);
    ipcRenderer.on('launcher:goto', on);
    return () => void ipcRenderer.off('launcher:goto', on);
  },
};
contextBridge.exposeInMainWorld('paperboat', bridge);
exposeWindow();
