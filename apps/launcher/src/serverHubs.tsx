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
