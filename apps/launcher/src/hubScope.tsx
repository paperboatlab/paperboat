// Global HubScope context for the Launcher: manages active hub (`none` | `local` | `remote`),
// persisted `hub-state.json`, recent hubs, saved remote hubs, scoped client, epoch/AbortController
// race guards, and remote connectivity/sign-in state.

import {createContext, useCallback, useContext, useEffect, useMemo, useRef, useState, type ReactNode} from 'react';
import {
  createClient,
  createScopedClient,
  emptyHubState,
  type Client,
  type DiscoveredPstStation,
  type HubConnectivity,
  type HubScope,
  type HubState,
  type LocalHubRef,
  type RecentHubEntry,
  type RemoteFetchFn,
  type RemoteHubConnection,
  type ScopedClient,
  type ScopedStatus,
  type Transport,
} from '@paperboat/client/browser';
import type {Bridge} from '../electron/bridge.ts';
import {bridge, bridgeTransport, partitionRemoteFetch} from './bridge.ts';
import {
  failureSays,
  remoteHostLabel,
  remotePill,
  remoteTrouble,
  scopeKeyOf,
  signInSays,
  toKitHub,
  toRecentHubItems,
} from './hubScopeModel.ts';

export {failureSays, remoteHostLabel, remotePill, remoteTrouble, scopeKeyOf, signInSays, toKitHub, toRecentHubItems};

export interface HubScopeBridge {
  hubStateGet(): Promise<unknown>;
  hubStateSetActive(scope: unknown): Promise<unknown>;
  hubRemoteSave(input: {url: string; name?: string}): Promise<unknown>;
  hubRemoteMake: Bridge['hubRemoteMake'];
  hubRemoteRemove(idOrUrl: string): Promise<unknown>;
  hubRemoteFetch: Bridge['hubRemoteFetch'];
  hubRemoteSignIn(hubUrl: string, title?: string): Promise<boolean>;
  hubStationsList(hubPath: string): Promise<unknown>;
}

export interface HubScopeValue {
  scope: HubScope;
  scopeKey: string;
  scopeEpoch: number;
  signal: AbortSignal;
  recentHubs: RecentHubEntry[];
  savedRemoteHubs: RemoteHubConnection[];
  scopedClient: ScopedClient;
  client: Client;
  localClient: Client;
  connectivity: HubConnectivity;
  authRequired: boolean;
  remoteError?: string;
  localHubMissing: boolean;
  /** The active local hub's folder is there and has no hub settings: it isn't a hub. */
  localHubNotHub: boolean;
  setLocalHubMissing: (missing: boolean) => void;
  checkRemoteHealth: () => Promise<ScopedStatus>;
  signInRemote: (hub?: RemoteHubConnection) => Promise<boolean>;
  connectLocal: (hub: LocalHubRef) => Promise<void>;
  connectRemote: (input: {url: string; name?: string} | RemoteHubConnection) => Promise<RemoteHubConnection>;
  disconnect: () => Promise<void>;
  forgetRemoteHub: (idOrUrl: string) => Promise<void>;
  /** Makes the hub `name` on the server of the saved hub `through`, and saves it. */
  makeRemoteHub: (through: string, name: string) => ReturnType<Bridge['hubRemoteMake']>;
  connectRecent: (entry: RecentHubEntry) => Promise<void>;
  remoteFetchFor: (hubId: string) => RemoteFetchFn;
}

const HubScopeContext = createContext<HubScopeValue | null>(null);

function asHubState(raw: unknown): HubState {
  if (!raw || typeof raw !== 'object') return emptyHubState();
  const r = raw as Partial<HubState>;
  return {
    active: r.active ?? {kind: 'none'},
    remoteHubs: Array.isArray(r.remoteHubs) ? r.remoteHubs : [],
    recent: Array.isArray(r.recent) ? r.recent : [],
  };
}

export function HubScopeProvider({
  initialState,
  baseTransport,
  hubBridge,
  remoteFetchFactory,
  children,
}: {
  initialState?: HubState;
  baseTransport?: Transport;
  hubBridge?: HubScopeBridge;
  remoteFetchFactory?: (hubId: string) => RemoteFetchFn;
  children: ReactNode;
}) {
  const b: HubScopeBridge = hubBridge ?? bridge();
  const localTransport = useMemo(() => baseTransport ?? bridgeTransport(), [baseTransport]);
  const localClient = useMemo(() => createClient(localTransport, {computer: true}), [localTransport]);
  const lastHere = useRef(localClient); // the client of this computer made last: its lists are the newest read
  const remoteFetchFor = useCallback(
    (hubId: string): RemoteFetchFn =>
      remoteFetchFactory ? remoteFetchFactory(hubId) : partitionRemoteFetch(hubId, b as unknown as Bridge),
    [remoteFetchFactory, b],
  );

  const [hubState, setHubState] = useState<HubState>(() => initialState ?? emptyHubState());
  const [scopeEpoch, setScopeEpoch] = useState(1);
  const epochRef = useRef(1);
  const [status, setStatus] = useState<ScopedStatus>(() => ({
    connectivity: (initialState?.active.kind ?? 'none') === 'remote' ? 'connecting' : 'available',
    authRequired: false,
  }));
  const [localHubMissing, setLocalHubMissing] = useState(false);
  const [localHubNotHub, setLocalHubNotHub] = useState(false);

  const scope = hubState.active;
  const scopeKey = useMemo(() => scopeKeyOf(scope), [scope]);

  // A client and an AbortController per hub, and for a remote hub per connect: its check goes with its client, so the one in
  // use, connected to again, is checked afresh. A local hub keeps its client, and with it the jobs the Console shows.
  const remoteConnect = scope.kind === 'remote' ? scopeEpoch : 0;
  const abortRef = useRef<AbortController>(new AbortController());
  const scopedBundle = useMemo(() => {
    abortRef.current.abort();
    const ac = new AbortController();
    abortRef.current = ac;
    const myEpoch = epochRef.current;
    const remoteFetch = scope.kind === 'remote' ? remoteFetchFor(scope.hub.id) : undefined;
    const sc = createScopedClient({
      local: localTransport,
      scope,
      remoteFetch,
      listHubPst: hubPath => b.hubStationsList(hubPath) as Promise<DiscoveredPstStation[]>,
      onStatus: next => {
        if (epochRef.current !== myEpoch || ac.signal.aborted) return;
        setStatus(next);
      },
    });
    const computer = scope.kind !== 'remote';
    // another hub of this computer starts with the lists it has, not with none (paperboat#994); a remote one lists its own
    const known = computer ? lastHere.current.getState() : undefined;
    const c =
      scope.kind === 'none'
        ? localClient
        : createClient(sc.transport, {computer, from: known && {apps: known.apps, commands: known.commands, runtimes: known.runtimes}});
    if (computer) lastHere.current = c;
    return {scopedClient: sc, client: c, signal: ac.signal, epoch: myEpoch};
  }, [scopeKey, remoteConnect, scope.kind, localClient, localTransport, remoteFetchFor, b]);
  const scopedBundleRef = useRef(scopedBundle);
  scopedBundleRef.current = scopedBundle;

  useEffect(() => {
    return () => abortRef.current.abort();
  }, []);

  // Load persisted hub state on mount if not pre-loaded.
  useEffect(() => {
    if (initialState) return;
    let cancelled = false;
    void b
      .hubStateGet()
      .then(raw => {
        if (cancelled) return;
        const next = asHubState(raw);
        if (scopeKeyOf(next.active) !== scopeKey) {
          epochRef.current += 1;
          setScopeEpoch(epochRef.current);
          setStatus({
            connectivity: next.active.kind === 'remote' ? 'connecting' : 'available',
            authRequired: false,
          });
        }
        setHubState(next);
      })
      .catch(() => {});
    return () => {
      cancelled = true;
    };
  }, [initialState, b]);

  const applyHubState = useCallback((nextRaw: unknown, forceEpochBump = false) => {
    const next = asHubState(nextRaw);
    setHubState(prev => {
      const changed = forceEpochBump || scopeKeyOf(prev.active) !== scopeKeyOf(next.active);
      if (changed) {
        epochRef.current += 1;
        setScopeEpoch(epochRef.current);
        setLocalHubMissing(false);
        setLocalHubNotHub(false);
        setStatus({
          connectivity: next.active.kind === 'remote' ? 'connecting' : 'available',
          authRequired: false,
        });
      }
      return next;
    });
    return next;
  }, []);

  const checkRemoteHealth = useCallback(async (): Promise<ScopedStatus> => {
    const {scopedClient: sc, signal, epoch} = scopedBundleRef.current;
    // a check the hub was switched away from is no failure (the new hub has its own under way): it must not reach the page,
    // as "aborted" did in the Connect dialog when the hub left was one that couldn't be reached
    const res = await sc.checkHealth(signal).catch((err: unknown): ScopedStatus => {
      if (!signal.aborted) throw err;
      return {connectivity: 'connecting', authRequired: false};
    });
    if (epochRef.current === epoch && !signal.aborted) setStatus(res);
    return res;
  }, []);

  // Run initial health check whenever switching to a remote hub.
  useEffect(() => {
    if (scope.kind !== 'remote') {
      setStatus({connectivity: 'available', authRequired: false});
      return;
    }
    const {scopedClient: sc, client: c, signal, epoch} = scopedBundle;
    setStatus({connectivity: 'connecting', authRequired: false});
    void sc
      .checkHealth(signal)
      .then(res => {
        if (epochRef.current !== epoch || signal.aborted) return;
        setStatus(res);
        if (res.connectivity === 'available') {
          void c.refresh({runtimes: true});
        }
      })
      .catch(() => {});
  }, [scopeKey, scopedBundle]);

  // Verify local hub folder presence when active scope is local, each time it is picked.
  useEffect(() => {
    if (scope.kind !== 'local') {
      setLocalHubMissing(false);
      setLocalHubNotHub(false);
      return;
    }
    const {signal} = scopedBundle;
    const epoch = scopeEpoch;
    void b.hubStationsList(scope.hub.path).then(
      () => {
        if (epochRef.current === epoch && !signal.aborted) {
          setLocalHubMissing(false);
          setLocalHubNotHub(false);
        }
      },
      (err: unknown) => {
        if (epochRef.current !== epoch || signal.aborted) return;
        // a folder that is there and has no hub settings is not a folder that is gone
        const notHub = /is not a Paperboat hub/.test(err instanceof Error ? err.message : String(err));
        setLocalHubNotHub(notHub);
        setLocalHubMissing(!notHub);
      },
    );
  }, [scopeKey, scopeEpoch, scopedBundle, b]);

  const connectLocal = useCallback(
    async (hub: LocalHubRef) => {
      const next = await b.hubStateSetActive({kind: 'local', hub});
      applyHubState(next, true);
    },
    [b, applyHubState],
  );

  const connectRemote = useCallback(
    async (input: {url: string; name?: string} | RemoteHubConnection): Promise<RemoteHubConnection> => {
      const saved = ('hubId' in input ? input : ((await b.hubRemoteSave(input)) as RemoteHubConnection)) as RemoteHubConnection;
      const next = await b.hubStateSetActive({kind: 'remote', hub: saved});
      applyHubState(next, true);
      return saved;
    },
    [b, applyHubState],
  );

  const makeRemoteHub = useCallback(
    async (through: string, name: string) => {
      const made = await b.hubRemoteMake(through, name);
      // on the list now; the hub in use stays
      if ('hub' in made) applyHubState(await b.hubStateGet());
      return made;
    },
    [b, applyHubState],
  );

  const disconnect = useCallback(async () => {
    const next = await b.hubStateSetActive({kind: 'none'});
    applyHubState(next, true);
  }, [b, applyHubState]);

  const forgetRemoteHub = useCallback(
    async (idOrUrl: string) => {
      const next = await b.hubRemoteRemove(idOrUrl);
      applyHubState(next);
    },
    [b, applyHubState],
  );

  const connectRecent = useCallback(
    async (entry: RecentHubEntry) => {
      if (entry.kind === 'local') {
        await connectLocal({id: entry.id, name: entry.name, path: entry.path});
      } else {
        await connectRemote({url: entry.url, name: entry.name});
      }
    },
    [connectLocal, connectRemote],
  );

  const signInRemote = useCallback(
    async (hub?: RemoteHubConnection): Promise<boolean> => {
      const target = hub ?? (scope.kind === 'remote' ? scope.hub : null);
      if (!target) return false;
      const ok = await b.hubRemoteSignIn(target.url, target.name);
      if (ok && scopedBundleRef.current.scopedClient.getScope().kind === 'remote') {
        const res = await checkRemoteHealth();
        if (res.connectivity === 'available') {
          void scopedBundleRef.current.client.refresh({runtimes: true, packages: true});
        }
      }
      return ok;
    },
    [b, scope, checkRemoteHealth],
  );

  const value = useMemo<HubScopeValue>(
    () => ({
      scope,
      scopeKey,
      scopeEpoch,
      signal: scopedBundle.signal,
      recentHubs: hubState.recent,
      savedRemoteHubs: hubState.remoteHubs,
      scopedClient: scopedBundle.scopedClient,
      client: scopedBundle.client,
      localClient,
      connectivity: status.connectivity,
      authRequired: status.authRequired,
      remoteError: status.error,
      localHubMissing,
      localHubNotHub,
      setLocalHubMissing,
      checkRemoteHealth,
      signInRemote,
      connectLocal,
      connectRemote,
      disconnect,
      forgetRemoteHub,
      makeRemoteHub,
      connectRecent,
      remoteFetchFor,
    }),
    [
      scope,
      scopeKey,
      scopeEpoch,
      scopedBundle,
      hubState.recent,
      hubState.remoteHubs,
      localClient,
      status.connectivity,
      status.authRequired,
      status.error,
      localHubMissing,
      localHubNotHub,
      checkRemoteHealth,
      signInRemote,
      connectLocal,
      connectRemote,
      disconnect,
      forgetRemoteHub,
      makeRemoteHub,
      connectRecent,
      remoteFetchFor,
    ],
  );

  return <HubScopeContext.Provider value={value}>{children}</HubScopeContext.Provider>;
}

export function useHubScope(): HubScopeValue {
  const ctx = useContext(HubScopeContext);
  if (!ctx) throw new Error('useHubScope must be used inside HubScopeProvider');
  return ctx;
}
