// The page's only door: window.paperboat (electron/bridge.ts).
import {contextBridge, ipcRenderer} from 'electron';
import type {Bridge, Goto} from './bridge.ts';
import type {RemoteHubConnection} from '@paperboat/client';
import {exposeWindow} from './window-preload.ts';

let next = 1;
const lines = new Map<number, (l: string) => void>();
const items = new Map<number, (i: unknown) => void>();
const ends = new Map<number, () => void>();
ipcRenderer.on('pb:line', (_e, id: number, l: string) => lines.get(id)?.(l));
ipcRenderer.on('pb:item', (_e, id: number, i: unknown) => items.get(id)?.(i));
ipcRenderer.on('pb:ended', (_e, id: number) => {
  const end = ends.get(id);
  items.delete(id);
  ends.delete(id);
  end?.();
});
// a toast the main process says, kept until the page listens: it may come before the page has drawn
const unsaid: [string, Record<string, string>][] = [];
let sayTo: ((id: string, values: Record<string, string>) => void) | null = null;
ipcRenderer.on('launcher:say', (_e, id: string, values: Record<string, string>) => (sayTo ? sayTo(id, values) : unsaid.push([id, values])));

// a --reopen command for the page to run, kept the same way
const unrun: string[][] = [];
let runTo: ((words: string[]) => void) | null = null;
ipcRenderer.on('launcher:job', (_e, words: string[]) => (runTo ? runTo(words) : unrun.push(words)));

// the hub a link led to, kept until the page listens, as a toast is
let joined: RemoteHubConnection | null = null;
const joinedTo = new Set<(hub: RemoteHubConnection) => void>();
ipcRenderer.on('launcher:joined', (_e, hub: RemoteHubConnection) => {
  if (!joinedTo.size) joined = hub;
  for (const fn of joinedTo) fn(hub);
});

const bridge: Bridge = {
  home: process.env.HOME,
  async call(argv, json, onLine, run) {
    const id = next++;
    lines.set(id, onLine);
    try {
      return await ipcRenderer.invoke('pb:call', id, argv, json, run);
    } finally {
      lines.delete(id);
    }
  },
  stream(argv, onItem, onEnd) {
    const id = next++;
    items.set(id, onItem);
    if (onEnd) ends.set(id, onEnd);
    ipcRenderer.send('pb:stream', id, argv);
    return () => {
      items.delete(id);
      ends.delete(id);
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
  hubRemoteMake: (through, name) => ipcRenderer.invoke('hub:remote:make', through, name),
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
  onJob(fn) {
    for (const words of unrun.splice(0)) fn(words);
    runTo = fn;
    return () => void (runTo === fn && (runTo = null));
  },
  onGoto(fn) {
    const on = (_e: unknown, to: Goto) => fn(to);
    ipcRenderer.on('launcher:goto', on);
    return () => void ipcRenderer.off('launcher:goto', on);
  },
  invitationCurrent: () => ipcRenderer.invoke('invitation:current'),
  onInvitation(fn) {
    const on = (_e: unknown, invitation: Parameters<typeof fn>[0]) => fn(invitation);
    ipcRenderer.on('launcher:invitation', on);
    return () => void ipcRenderer.off('launcher:invitation', on);
  },
  invitationFollow: address => ipcRenderer.invoke('invitation:follow', address),
  invitationJoin: (id, name) => ipcRenderer.send('invitation:join', id, name),
  invitationRetry: id => ipcRenderer.send('invitation:retry', id),
  invitationCancel: id => ipcRenderer.send('invitation:cancel', id),
  onJoined(fn) {
    joinedTo.add(fn);
    if (joined) fn(joined), (joined = null);
    return () => void joinedTo.delete(fn);
  },
};
contextBridge.exposeInMainWorld('paperboat', bridge);
exposeWindow();
