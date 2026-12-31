// Hooks for Ink and React DOM alike.

import {useSyncExternalStore} from 'react';
import type {Client, State} from './client.ts';

/** A slice of the state; re-renders when that slice changes. */
export function useStore<T>(client: Client, select: (s: State) => T): T {
  return useSyncExternalStore(client.subscribe, () => select(client.getState()));
}
