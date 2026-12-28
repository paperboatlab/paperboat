// What the Launcher's page asks of its window, where it is a shared hub's page in a browser (the gateway serves it at the
// hub's address): no window, no CLI and no folder of this computer. It answers what a browser can: how the page looks is
// kept in this browser, an app opens in this tab and the manual in another. The rest is not reached, as the page leaves
// out what would ask for it.
import {browserSettingsIO} from '@paperboatlab/ui/workspace';
import type {Bridge} from '../electron/bridge.ts';

const MANUAL = 'https://paperboatlab.org/paperboat/';
/** All this browser keeps of the page: how it looks. Nothing of the hub, no name, no sign-in. */
const KEPT = 'paperboat.hub-page.settings';
const LOOKS = ['theme', 'scale', '$fill'];
const looks = (patch: Record<string, unknown>) => Object.fromEntries(Object.entries(patch).filter(([key]) => LOOKS.includes(key)));
const ELSEWHERE = 'Only on the computer that shares this hub.';

/** A request to the hub, with this browser's sign-in. One the hub no longer takes (signed out in another tab, or taken
 *  out of the hub) loads the page again, which is then the sign-in, or says how to come in, or who took this person out. */
export async function hubFetch(url: string, init?: RequestInit) {
  const res = await fetch(url, {...init, credentials: 'same-origin'});
  // a hub on a server refuses somebody who isn't signed in as it refuses a thing they may not do: ask which it is
  if (res.status === 401 || (res.status === 403 && !(await signedIn(url)))) location.reload();
  return res;
}

async function signedIn(url: string) {
  const session = url.replace(/(\/h\/[^/]+\/).*$/, '$1auth/session');
  return (await fetch(session, {credentials: 'same-origin'})).ok;
}

export function webBridge(): Bridge {
  const settings = browserSettingsIO(KEPT);
  const never = () => () => {};
  const no = async () => ({ok: false, reason: 'os_error' as const, message: ELSEWHERE});
  const state = async () => ({active: {kind: 'none'}, remoteHubs: [], recent: []});
  const refuse = () => Promise.reject(new Error(ELSEWHERE));
  return {
    browser: true,
    call: async () => ({ok: false, error: ELSEWHERE, code: 2}),
    stream: never,
    // an app of this hub, in this tab; nowhere else
    openWindow: url => {
      if (new URL(url, location.href).origin === location.origin) location.assign(url);
    },
    closeForStop: async () => [],
    openFolder: no,
    revealFolder: no,
    pickFolder: async () => null,
    pickFile: async () => null,
    closeView: () => {},
    viewDrawn: () => {},
    closeQuestion: async () => null,
    onCloseQuestion: never,
    answerClose: () => {},
    goToHub: async () => ELSEWHERE,
    relaunch: () => location.reload(),
    openDocs: () => void window.open(MANUAL, '_blank', 'noopener'),
    hubStateGet: state,
    hubStateSetActive: state,
    hubRemoteSave: state,
    hubRemoteMake: refuse,
    hubRemoteRemove: state,
    hubRemoteFetch: async (_hub, url, init) => {
      const res = await hubFetch(url, init);
      return {ok: res.ok, status: res.status, body: await res.text()};
    },
    hubRemoteSignIn: async () => (location.reload(), false),
    hubStationsList: async () => [],
    hubStationRename: refuse,
    hubStationDelete: refuse,
    onGoto: never,
    onSay: never,
    onSessions: never,
    onSettings: on => settings.watch!(on),
    settingsGet: () => settings.get(),
    settingsSet: patch => settings.put(looks(patch) as Parameters<typeof settings.put>[0]),
    settingsFlush: patch => void settings.put(looks(patch) as Parameters<typeof settings.put>[0]),
    invitationCurrent: async () => null,
    onInvitation: never,
    invitationFollow: async () => false,
    invitationJoin: () => {},
    invitationRetry: () => {},
    invitationCancel: () => {},
    onJoined: never,
  };
}
