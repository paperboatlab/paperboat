// What join.ts needs of Electron: a session per invitation, the saved hubs' own sessions, and the move of a new
// sign-in from the one to the other.
import {session} from 'electron';
import {remoteHubPartition} from '@paperboat/client';
import type {createHubStateStore} from './hubHost.ts';
import {createInvitations, makeHub, type Deps, type Made} from './join.ts';

/** A request from the session `partition`; status 0: not reached (the error could name what was asked). */
async function ask(partition: string, url: string, init: RequestInit, ms = 15_000) {
  try {
    const res = await session.fromPartition(partition).fetch(url, {
      ...init,
      credentials: 'include',
      // what answers is the server the link names, never one it sends on to
      redirect: 'error',
      signal: AbortSignal.timeout(ms),
    });
    return {status: res.status, data: (await res.json().catch(() => undefined)) as unknown};
  } catch {
    return {status: 0, data: undefined};
  }
}

function sessions(store: () => ReturnType<typeof createHubStateStore>): Omit<Deps, 'show' | 'open'> {
  return {
    post: (partition, url, body, ms) =>
      ask(
        partition,
        url,
        {method: 'POST', headers: {'content-type': 'application/json', origin: new URL(url).origin}, body: JSON.stringify(body)},
        ms,
      ),
    get: async (partition, url) => (await ask(partition, url, {headers: {accept: 'application/json'}})).status,
    saved: () => store().read().remoteHubs,
    partitionOf: hub => remoteHubPartition(hub.id),
    async keep(hub, partition) {
      const saved = store().saveRemoteHub(hub);
      const from = session.fromPartition(partition).cookies,
        to = session.fromPartition(remoteHubPartition(saved.id)).cookies;
      const origin = new URL(saved.url).origin;
      for (const {name, value, path, secure, httpOnly, sameSite, expirationDate} of await from.get({}))
        await to.set({url: origin + path, name, value, path, secure, httpOnly, sameSite, expirationDate});
      await to.flushStore();
      return saved;
    },
    forget: partition => void session.fromPartition(partition).clearStorageData(),
  };
}

export function invitationHost(store: () => ReturnType<typeof createHubStateStore>, window: Pick<Deps, 'show' | 'open'>) {
  return createInvitations({...sessions(store), ...window});
}

/** New hub… on a server: asked of the saved hub `id`, which this computer is the host of. */
export function hubMaker(store: () => ReturnType<typeof createHubStateStore>) {
  const deps = sessions(store);
  return async (id: string, name: string): Promise<Made> => {
    const through = deps.saved().find(hub => hub.id === id);
    return through ? makeHub(deps, through, name) : {error: 'That hub isn’t on your list any more.'};
  };
}
