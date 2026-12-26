// What join.ts needs of Electron: a session per invitation, the saved hubs' own sessions, and the move of a new
// sign-in from the one to the other.
import {session} from 'electron';
import {remoteHubPartition} from '@paperboat/client';
import type {createHubStateStore} from './hubHost.ts';
import {createInvitations, type Deps} from './join.ts';

export function invitationHost(store: () => ReturnType<typeof createHubStateStore>, window: Pick<Deps, 'show' | 'open'>) {
  /** A request from the session `partition`; status 0: not reached (the error could name what was asked). */
  async function ask(partition: string, url: string, init: RequestInit) {
    try {
      const res = await session.fromPartition(partition).fetch(url, {
        ...init,
        credentials: 'include',
        // what answers is the server the link names, never one it sends on to
        redirect: 'error',
        signal: AbortSignal.timeout(15_000),
      });
      return {status: res.status, data: (await res.json().catch(() => undefined)) as unknown};
    } catch {
      return {status: 0, data: undefined};
    }
  }
  return createInvitations({
    post: (partition, url, body) =>
      ask(partition, url, {
        method: 'POST',
        headers: {'content-type': 'application/json', origin: new URL(url).origin},
        body: JSON.stringify(body),
      }),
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
    ...window,
  });
}
