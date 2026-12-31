// The hub's window of a shared hub's page in a browser: the kit's, for this hub only (paperboat-ui's HubWindow), with its
// People, what it holds and Sign out. In the Launcher's own window the hub's name opens the Hubs window instead (Hubs.tsx).
import {useMemo} from 'react';
import {HubWindow, type HubPeopleState} from '@paperboatlab/ui/hub';
import {sharedHubPage} from '@paperboatlab/ui/workspace';

interface PageHubProps {
  hub: {name: string; url: string};
  /** Under the hub's name: that it is on a server, or shared from a folder. */
  where: string;
  people?: HubPeopleState;
  onClose: () => void;
}

export function PageHub({hub, where, people, onClose}: PageHubProps) {
  const page = useMemo(() => sharedHubPage(hub.url), [hub.url]);
  return <HubWindow name={hub.name} where={where} load={page.hubData} people={people} onSignOut={page.signOut} onClose={onClose} />;
}
