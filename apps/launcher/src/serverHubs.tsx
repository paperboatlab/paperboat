// The saved hubs on a server, beside what the client keeps of the one in use: how many people each has, and whether the
// host has taken this person out of it.
import {useEffect, useState} from 'react';
import {Key} from '@paperboatlab/ui';
import {HubRefusal, hubPeople} from '@paperboatlab/ui/hub';
import type {RemoteFetchFn, RemoteHubConnection} from '@paperboat/client/browser';

export type ListedHub = {people?: number; goneBy?: string};

/** Each of `hubs` asked once who is in it, and again when `rev` changes; with its own session, at its own address. One
 *  that doesn't answer, or asks for a sign-in, has nothing to say. By address. `now`: how many the one whose People is
 *  being read has, which it keeps once another is chosen. */
export function useListedHubs(
  hubs: readonly RemoteHubConnection[],
  fetchFor: (id: string) => RemoteFetchFn,
  rev = 0,
  now?: {url: string; people: number},
) {
  const [read, setRead] = useState<Record<string, ListedHub>>({});
  useEffect(() => {
    if (now) setRead(r => ({...r, [now.url]: {people: now.people}}));
  }, [now?.url, now?.people]);
  const asked = hubs.map(h => `${h.id} ${h.url}`).join('\n');
  useEffect(() => {
    let on = true;
    for (const hub of hubs) {
      const put = (of: ListedHub) => on && setRead(r => ({...r, [hub.url]: of}));
      void hubPeople(`${hub.url}/`, fetchFor(hub.id) as typeof fetch)
        .list()
        .then(
          data => put({people: data.people.length}),
          error => put(error instanceof HubRefusal && error.gone ? {goneBy: error.gone.by} : {}),
        );
    }
    return () => {
      on = false;
    };
  }, [asked, fetchFor, rev]);
  return read;
}

/** A server a hub can be made on from here: its address, and the saved hub there that is asked for it. */
export type Server = {address: string; through: RemoteHubConnection};

/** One for each address where a saved hub says that this person, its host, can have a hub made, in the list's order. */
export function useServers(hubs: readonly RemoteHubConnection[], fetchFor: (id: string) => RemoteFetchFn, rev = 0): Server[] {
  const [makes, setMakes] = useState<Record<string, boolean>>({});
  const asked = hubs.map(h => `${h.id} ${h.url}`).join('\n');
  useEffect(() => {
    let on = true;
    for (const hub of hubs) {
      const put = (can: boolean) => on && setMakes(m => ({...m, [hub.url]: can}));
      void fetchFor(hub.id)(`${hub.url}/api/launcher/health`, {credentials: 'include'})
        .then(async res => put(res.ok && ((await res.json()) as {makesHubs?: unknown}).makesHubs === true))
        .catch(() => put(false));
    }
    return () => {
      on = false;
    };
  }, [asked, fetchFor, rev]);
  const servers = new Map<string, RemoteHubConnection>();
  for (const hub of hubs) {
    if (!makes[hub.url]) continue;
    const address = new URL(hub.url).host;
    if (!servers.has(address)) servers.set(address, hub);
  }
  return [...servers].map(([address, through]) => ({address, through}));
}

/** What somebody who was taken out reads in the hub's place. */
export const TakenOut = ({by}: {by: string}) => (
  <>
    <p>{by} has taken you out of this hub.</p>
    <p>To come back, ask for a new invitation.</p>
  </>
);

export const RemoveFromList = ({onRemove, primary}: {onRemove: () => void; primary?: boolean}) => (
  <Key size={primary ? undefined : 'sm'} kind={primary ? 'primary' : undefined} onClick={onRemove}>
    Remove from the list
  </Key>
);
