// Pure HubScope helpers (no React/JSX): scope keys, remote host formatting, and HubButton/RecentHubItem mapping.
import {parseRemoteHubUrl, type HubConnectivity, type HubScope, type RecentHubEntry} from '@paperboat/client/browser';
import type {Hub as KitHub, RecentHubItem} from '@paperboatlab/ui/hub';

/** The command the Launcher lists hubs with. It shows no hub's counts, and without them `hub list` reads no hub's files, which
 *  takes a while in a large one. */
export const HUB_LIST = 'hub list --no-counts';

export function scopeKeyOf(scope: HubScope): string {
  if (scope.kind === 'none') return 'none';
  if (scope.kind === 'local') return `local:${scope.hub.id}:${scope.hub.path}`;
  return `remote:${scope.hub.id}:${scope.hub.url}`;
}

export function remoteHostLabel(url: string): string {
  try {
    return new URL(url).host;
  } catch {
    const parsed = parseRemoteHubUrl(url);
    return parsed ? new URL(parsed.url).host : url;
  }
}

/** What the client knows of a remote hub (its `ScopedStatus`). */
export type RemoteState = {connectivity: HubConnectivity; authRequired: boolean; error?: string};

/** What stands between this computer and a remote hub, in words a person can act on. `code` is what the network or the
 *  server said: it goes in a tooltip, never on the page. */
export type RemoteTrouble = {words: string; signIn: boolean; code?: string};

const SIGN_IN = 'Sign in with your developer code to see this hub.';
const UNREACHABLE = "Can't reach this hub. Is it shared, and are you on its network?";
// The network's codes are Chromium's, as the main process's fetch gives them; `HTTP <n>` is a server that answered. A
// 403 or 404 is a server that doesn't share this hub at that address, which the general words already ask about.
const CAUSES: [RegExp, string][] = [
  [/ERR_INTERNET_DISCONNECTED/, 'This computer is offline. Connect it to a network, then try again.'],
  [/ERR_NAME_(NOT_RESOLVED|RESOLUTION_FAILED)/, "Can't find this hub's address. Check how it is spelled, and your network."],
  [/ERR_CERT_/, "This hub's certificate can't be trusted. Ask whoever shares it."],
  [/^HTTP (?!40[34]$)|is not valid JSON/, "The hub's server answered with an error. Try again, or ask whoever shares it."],
];

export function remoteTrouble({connectivity, authRequired, error = ''}: RemoteState): RemoteTrouble | null {
  if (connectivity !== 'unavailable') return null;
  if (authRequired) return {words: SIGN_IN, signIn: true};
  return {words: CAUSES.find(([cause]) => cause.test(error))?.[1] ?? UNREACHABLE, signIn: false, code: error || undefined};
}

/** The same words for a page's failed request to a remote hub: the client's messages carry the code and are put in
 *  words, anything else (the server's own words, a local failure) stays as it is. */
export function remoteSays(message: string): {words: string; code?: string} {
  if (message === 'sign-in required for remote hub') return {words: SIGN_IN};
  const status = /^remote hub error \((\d+)\)$/.exec(message)?.[1];
  const error =
    /^remote hub unreachable: (.*)$/.exec(message)?.[1] ??
    (status ? `HTTP ${status}` : message.includes('is not valid JSON') ? message : undefined);
  if (error === undefined) return {words: message};
  const {words, code} = remoteTrouble({connectivity: 'unavailable', authRequired: false, error})!;
  return {words, code};
}

/** A page's failed request: a remote hub's in the words above, this computer's own as it said it (no server to blame). */
export function failureSays(message: string, remote: boolean): {words: string; code?: string} {
  return remote ? remoteSays(message) : {words: message};
}

/** Why the share server refused a developer code sent from the Connect dialog: 401 is the code, 429 too many tries. */
export function signInSays(status: number): string {
  if (status === 401) return "That code isn't right. Check it and try again.";
  if (status === 429) return 'Too many tries. Wait a moment, then try again.';
  return remoteTrouble({connectivity: 'unavailable', authRequired: false, error: `HTTP ${status}`})!.words;
}

/** A remote hub's pill while it can't be used as it is, else null. One that only asks for a sign-in is there: neutral. */
export function remotePill(s: RemoteState): {state: 'working' | 'idle' | 'failed'; label: string} | null {
  if (s.connectivity === 'connecting') return {state: 'working', label: 'connecting'};
  if (s.connectivity !== 'unavailable') return null;
  return s.authRequired ? {state: 'idle', label: 'sign in'} : {state: 'failed', label: 'unavailable'};
}

/** The kit's Hub for the scope: a local hub that can't be used is `missing`, and `notHub` when its folder is there with no hub
 *  settings, so the kit's pill says "isn't a hub" there and "can't find the folder" only for a folder that is gone. */
export function toKitHub(
  scope: HubScope,
  connectivity: HubConnectivity,
  localMissing = false,
  localNotHub = false,
  authRequired = false,
): KitHub | null {
  if (scope.kind === 'none') return null;
  if (scope.kind === 'local') {
    return {
      id: scope.hub.id,
      name: scope.hub.name,
      place: 'local',
      path: scope.hub.path,
      missing: localMissing || localNotHub,
      ...(localNotHub ? {notHub: true} : {}),
    };
  }
  return {
    id: scope.hub.id,
    name: scope.hub.name,
    // Every hub reached over the network is one on a server: it has People. The kit's pill of a server hub marks any word
    // beside it as a fault, so one that only asks for a sign-in keeps the remote hub's pill, which says it in muted ink.
    place: authRequired && connectivity === 'unavailable' ? 'remote' : 'server',
    path: scope.hub.url,
    address: remoteHostLabel(scope.hub.url),
    // the kit's pill writes the status it is given and colours only the three it knows, so "sign in" is in the muted ink;
    // the kit's type has no such status yet
    remoteStatus: (authRequired && connectivity === 'unavailable' ? 'sign in' : connectivity) as KitHub['remoteStatus'],
  };
}

export function toRecentHubItems(entries: readonly RecentHubEntry[]): RecentHubItem[] {
  return entries.map(entry =>
    entry.kind === 'local'
      ? {
          id: `local:${entry.id}:${entry.path}`,
          name: entry.name,
          place: 'local',
          path: entry.path,
          connectedAt: entry.lastConnectedAt,
        }
      : {
          id: `remote:${entry.url}`,
          name: entry.name,
          place: 'server',
          path: entry.url,
          address: remoteHostLabel(entry.url),
          connectedAt: entry.lastConnectedAt,
        },
  );
}
