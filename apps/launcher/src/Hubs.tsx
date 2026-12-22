// Hub Manager (paperboat#16, paperboat#732): manages local hubs (`paperboat hub …`) and saved remote
// hub connections, sets the Launcher's global active `HubScope`, and renders the Hub Overview
// (`Location` + `Open in file explorer` + `HubOverview` 5-category pie chart and recent modifications).

import {useCallback, useEffect, useRef, useState} from 'react';
import {AskDialog, Dialog, formatBytes, Icon, Key, Pill, Spinner, Switch, Tabs, Tag, type Ask} from '@paperboatlab/ui';
import {
  HubOverview,
  HubSettings,
  PLACE_NAMES,
  hubStatus,
  type Hub as KitHub,
  type HubFileTypeCounts,
  type HubPlace,
} from '@paperboatlab/ui/hub';
import {isOpening, useOpening} from '@paperboatlab/ui/workspace';
import {
  parseRemoteHubUrl,
  quoteWord as q,
  type HubConnectivity,
  type HubOverview as HubOverviewData,
  type HubRecentChange,
  type RemoteHubConnection,
  type Session,
} from '@paperboat/client/browser';
import {useStore} from '@paperboat/client/react';
import {makeAct, type Show} from './act.ts';
import {bridge} from './bridge.ts';
import {HELP, toast} from './docs.ts';
import {remoteHostLabel, useHubScope} from './hubScope.tsx';

/** `hub list --json` */
interface HubInfo {
  id: string;
  path: string;
  shown: string;
  place: HubPlace;
  name: string;
  /** The hub can't be used (what every app reads): its folder is gone, or it is there and `notHub` or `problem` say why. */
  missing?: boolean;
  /** The folder is there and has no hub settings (.paperboat/hub.toml): it isn't a hub. */
  notHub?: boolean;
  /** The folder is there and its hub.toml can't be read (why). */
  problem?: string;
}

/** `hub show --json` */
interface Shown extends HubInfo {
  author: string;
  created: string;
  keep: '90d' | '1y' | 'always';
  ignore: string;
  schema: number;
  inheritUser?: boolean;
  /** The totals line: .md files, runs, .mo, .psf and .pst files, files and bytes. */
  holds: {notes: number; runs: number; models: number; files: number; bytes: number};
  /** The five categories of the pie: not the same counts as the totals line. */
  fileTypes: HubFileTypeCounts;
  recent?: HubRecentChange[];
}

/** `hub history --json` */
interface Version {
  id: string;
  time: string;
  author: string;
  what: string;
}

type Selection = {kind: 'local'; id: string} | {kind: 'remote'; url: string};
type RemoteProbe = {connectivity: HubConnectivity; authRequired: boolean; error?: string};

const when = (t: string) => t.slice(0, 16).replace('T', ' ');
/** The folder is gone: `missing` without what says it is there (notHub, problem). The kit draws "can't find the folder" for this alone. */
const gone = (h: HubInfo) => Boolean(h.missing && !h.notHub && !h.problem);
const kit = (h: HubInfo): KitHub => ({id: h.id, name: h.name, place: h.place, path: h.shown, missing: gone(h)});
/** A hub that can't be used as one: its folder is gone, has no hub settings, or its hub.toml can't be read. */
const unusable = (h: HubInfo) => Boolean(h.missing || h.notHub || h.problem);
const st = (h: HubInfo) => {
  if (h.notHub) return <span className="bad">isn't a hub</span>;
  if (h.problem) return <span className="bad">can't read its hub.toml</span>;
  const s = hubStatus(kit(h));
  return s ? <span className={s.bad ? 'bad' : undefined}>{s.text}</span> : h.shown;
};
const KEEP = {'90d': '90 days', '1y': '1 year', always: 'always'};
// a file or folder as typed is a name: one that starts with a dash is not an option of the command
const literal = (name: string) => q(name.startsWith('-') ? `./${name}` : name);
const selectionKey = (s: Selection | null): string => (!s ? '' : s.kind === 'local' ? `local:${s.id}` : `remote:${s.url}`);

export function Hubs({show, onClose}: {show: Show; onClose?: () => void}) {
  const {
    scope,
    client: scopedClient,
    localClient,
    savedRemoteHubs,
    connectivity,
    authRequired,
    remoteError,
    connectLocal,
    connectRemote,
    disconnect,
    forgetRemoteHub,
    checkRemoteHealth,
    signInRemote,
    remoteFetchFor,
    setLocalHubMissing,
  } = useHubScope();
  const localApps = useStore(localClient, s => s.apps);
  const localAct = useCallback(
    (line: string, title: string, opts?: {quiet?: boolean}) => makeAct(localClient, show)(line, title, opts),
    [localClient, show],
  );
  const malachiteInstalled = Boolean(localApps.find(a => a.name === 'malachite')?.installed);

  const [list, setList] = useState<HubInfo[] | null>(null);
  const [pick, setPick] = useState<Selection | null>(() => {
    if (scope.kind === 'local') return {kind: 'local', id: scope.hub.id};
    if (scope.kind === 'remote') return {kind: 'remote', url: scope.hub.url};
    return null;
  });
  const opener = useOpening();
  const [tab, setTab] = useState<'overview' | 'history' | 'settings'>('overview');
  const [shown, setShown] = useState<Shown | null>(null);
  const [overviewError, setOverviewError] = useState('');
  const [remoteOverview, setRemoteOverview] = useState<HubOverviewData | null>(null);
  const [remoteProbes, setRemoteProbes] = useState<Record<string, RemoteProbe>>({});
  const [versions, setVersions] = useState<Version[] | null>(null);
  const [only, setOnly] = useState('');
  const [cli, setCli] = useState(false);
  const [ask, setAsk] = useState<Ask | null>(null);
  const [connectOpen, setConnectOpen] = useState(false);
  const [openingFolder, setOpeningFolder] = useState(false);
  const [rev, setRev] = useState(0);

  // Race-free guards for switching between hubs.
  const requestIdRef = useRef(0);
  const selectedKeyRef = useRef('');

  const load = useCallback(
    () =>
      localClient.run('hub list').then(j => {
        if (j.state !== 'done') return;
        const rows = j.result as HubInfo[];
        setList(rows);
        if (scope.kind === 'local') {
          const activeRow = rows.find(r => r.id === scope.hub.id);
          setLocalHubMissing(Boolean(activeRow && gone(activeRow)));
        }
      }),
    [localClient, scope, setLocalHubMissing],
  );
  useEffect(() => {
    void load();
    if (!localApps.length) void localClient.refresh();
  }, [load, localApps.length, localClient, rev]);

  const selectedLocal: HubInfo | undefined =
    pick?.kind === 'remote'
      ? undefined
      : (list?.find(x => x.id === (pick?.kind === 'local' ? pick.id : '')) ?? (pick ? undefined : list?.[0]));
  const selectedRemote: RemoteHubConnection | undefined =
    pick?.kind === 'remote'
      ? savedRemoteHubs.find(r => r.url === pick.url)
      : !selectedLocal && !list?.length
        ? savedRemoteHubs[0]
        : undefined;

  const activeSelKey = selectedLocal ? `local:${selectedLocal.id}` : selectedRemote ? `remote:${selectedRemote.url}` : '';
  selectedKeyRef.current = activeSelKey;

  useEffect(() => {
    if (selectedRemote && tab !== 'overview') setTab('overview');
  }, [selectedRemote, tab]);

  // Load local hub overview (`hub show`) with strict requestId + hubId + AbortController race guards.
  useEffect(() => {
    setShown(null);
    setOverviewError('');
    if (!selectedLocal || unusable(selectedLocal)) return;
    const myReq = ++requestIdRef.current;
    const myKey = `local:${selectedLocal.id}`;
    const ac = new AbortController();
    void localClient.query(`hub show ${selectedLocal.id}`, {signal: ac.signal}).then(
      res => {
        if (ac.signal.aborted || requestIdRef.current !== myReq || selectedKeyRef.current !== myKey) return;
        setShown(res as Shown);
        setOverviewError('');
      },
      err => {
        if (ac.signal.aborted || requestIdRef.current !== myReq || selectedKeyRef.current !== myKey) return;
        setOverviewError(err instanceof Error ? err.message : String(err));
      },
    );
    return () => ac.abort();
  }, [localClient, selectedLocal?.id, selectedLocal?.missing, selectedLocal?.notHub, selectedLocal?.problem, rev]);

  // Load local hub history (`hub history`) with strict requestId + hubId + AbortController race guards.
  useEffect(() => {
    setVersions(null);
    if (!selectedLocal || unusable(selectedLocal)) return;
    const myReq = requestIdRef.current;
    const myKey = `local:${selectedLocal.id}`;
    const ac = new AbortController();
    void localClient.query(`hub history ${selectedLocal.id}${only ? ` ${literal(only)}` : ''}`, {signal: ac.signal}).then(
      res => {
        if (ac.signal.aborted || requestIdRef.current !== myReq || selectedKeyRef.current !== myKey) return;
        setVersions(res as Version[]);
      },
      () => {
        if (ac.signal.aborted || requestIdRef.current !== myReq || selectedKeyRef.current !== myKey) return;
        setVersions([]);
      },
    );
    return () => ac.abort();
  }, [localClient, selectedLocal?.id, selectedLocal?.missing, selectedLocal?.notHub, selectedLocal?.problem, only, rev]);

  // Load remote hub probe & overview with strict requestId + url + AbortController race guards.
  const loadRemoteOverview = useCallback(
    async (remote: RemoteHubConnection) => {
      const myReq = ++requestIdRef.current;
      const myKey = `remote:${remote.url}`;
      setRemoteOverview(null);
      setOverviewError('');
      setRemoteProbes(p => ({...p, [remote.url]: {connectivity: 'connecting', authRequired: false}}));
      const fetcher = remoteFetchFor(remote.id);
      const ac = new AbortController();
      try {
        const res = await fetcher(`${remote.url}/api/launcher/overview`, {
          credentials: 'include',
          signal: ac.signal,
          headers: {accept: 'application/json'},
        });
        if (ac.signal.aborted || requestIdRef.current !== myReq || selectedKeyRef.current !== myKey) return;
        if (res.status === 401 || res.status === 403) {
          setRemoteProbes(p => ({...p, [remote.url]: {connectivity: 'unavailable', authRequired: true}}));
          setOverviewError('Sign in required to view this remote hub.');
          return;
        }
        if (!res.ok) {
          setRemoteProbes(p => ({...p, [remote.url]: {connectivity: 'unavailable', authRequired: false, error: `HTTP ${res.status}`}}));
          setOverviewError(`Remote hub returned HTTP ${res.status}.`);
          return;
        }
        const data = (await res.json()) as HubOverviewData;
        if (ac.signal.aborted || requestIdRef.current !== myReq || selectedKeyRef.current !== myKey) return;
        setRemoteProbes(p => ({...p, [remote.url]: {connectivity: 'available', authRequired: false}}));
        setRemoteOverview(data);
        setOverviewError('');
      } catch (err) {
        if (ac.signal.aborted || requestIdRef.current !== myReq || selectedKeyRef.current !== myKey) return;
        const msg = err instanceof Error ? err.message : String(err);
        setRemoteProbes(p => ({...p, [remote.url]: {connectivity: 'unavailable', authRequired: false, error: msg}}));
        setOverviewError(msg);
      }
    },
    [remoteFetchFor],
  );

  useEffect(() => {
    setRemoteOverview(null);
    if (!selectedRemote) return;
    void loadRemoteOverview(selectedRemote);
    if (scope.kind === 'remote' && scope.hub.url === selectedRemote.url) {
      void checkRemoteHealth();
    }
  }, [selectedRemote?.url, rev, loadRemoteOverview, scope, checkRemoteHealth]);

  const run = async (line: string, title: string) => {
    const j = await localAct(line, title);
    setRev(r => r + 1);
    return j;
  };

  async function newHub() {
    setAsk({
      help: HELP['new-hub'],
      title: 'New hub',
      label: 'Name',
      ok: 'Create',
      note: 'It goes in ~/Documents/paperboat.',
      run: async n => {
        const j = await run(`hub new ${q(n)}`, `Making ${n}`);
        if (j.state === 'done' && j.result && typeof j.result === 'object') {
          const created = j.result as {id?: string};
          if (created.id) setPick({kind: 'local', id: created.id});
        }
      },
    });
  }

  async function addHub() {
    const folder = await bridge().pickFolder('A hub folder that is already there');
    if (!folder) return;
    const j = await run(`hub add ${q(folder)}`, 'Adding a hub');
    if (j.state === 'done' && j.result && typeof j.result === 'object') {
      const added = j.result as {id?: string};
      if (added.id) setPick({kind: 'local', id: added.id});
    }
  }

  // The hub in use follows what was done to it here: its folder after a move, its name after a rename; a hub taken off the list is
  // in use no more. Its scope is made again from what `hub list` says now, so nothing scoped to it keeps a folder or a name it no longer
  // has, and none is left pointing at a folder that isn't there.
  async function followActive(x: HubInfo, done: boolean, gone = false) {
    if (!done || !isLocalActive(x)) return;
    if (gone) return disconnect();
    const now = ((await localClient.query('hub list')) as HubInfo[]).find(r => r.id === x.id);
    if (now && !unusable(now)) await connectLocal({id: now.id, name: now.name, path: now.path});
  }

  async function move(x: HubInfo) {
    const parent = await bridge().pickFolder(gone(x) ? `Where is ${x.name} now?` : `Move ${x.name} into…`);
    if (!parent) return;
    // a folder of the hub itself is no place for it (the CLI refuses it too: this says so before anything is asked of it)
    if (!gone(x) && (parent === x.path || parent.startsWith(`${x.path}/`))) {
      show({
        ...toast('launcher.msg.command-failed', {
          title: `Moving ${x.name}`,
          error: `${parent} is inside ${x.name}: pick a folder outside it.`,
        }),
      });
      return;
    }
    const j = await run(
      `hub move ${x.id} ${q(gone(x) ? parent : `${parent}/${x.path.split('/').pop()}`)}`,
      gone(x) ? `Finding ${x.name}` : `Moving ${x.name}`,
    );
    await followActive(x, j.state === 'done');
  }

  async function removeHub(x: HubInfo) {
    const j = await run(`hub remove ${x.id}`, `Removing ${x.name}`);
    await followActive(x, j.state === 'done', true);
  }

  async function openFolder(hubPath: string) {
    setOpeningFolder(true);
    try {
      const res = await bridge().openFolder(hubPath);
      if (!res.ok) {
        show({...toast('launcher.msg.open-folder-failed', {error: res.message ?? 'Unknown error'})});
      }
    } finally {
      setOpeningFolder(false);
    }
  }

  async function openInMalachite(x: HubInfo) {
    let id: number | undefined;
    await opener
      .open({name: x.name, hub: x.id}, async () => {
        id = show({...toast('launcher.msg.hub-opening', {hub: x.name, path: x.shown}), state: 'working'});
        const j = await localClient.run(`app open malachite ${q(x.path)} --no-open`);
        if (j.state === 'failed') throw new Error(j.error);
        show({id, ...toast('launcher.msg.hub-opened', {hub: x.name})});
        bridge().openWindow((j.result as Session).url, 'Malachite');
      })
      .catch((e: Error) => show({id, ...toast('launcher.msg.malachite-not-started', {error: e.message})}));
  }

  async function toggleInheritUser(x: HubInfo, next: boolean) {
    const j = await run(`package hub-policy ${q(x.path)} --inherit-user ${next}`, `${x.name}: inherit user packages`);
    if (j.state === 'done' && scope.kind === 'local' && scope.hub.id === x.id) {
      void scopedClient.refresh({packages: true});
    }
  }

  async function signInRemoteHub(r: RemoteHubConnection) {
    const ok = await signInRemote(r);
    if (ok) {
      if (scope.kind === 'remote' && scope.hub.url === r.url) await checkRemoteHealth();
      setRev(v => v + 1);
    }
  }

  const opening = (x: HubInfo) => isOpening(opener.opening, {id: x.id}) && !opener.opening?.error;
  const isLocalActive = (x: HubInfo) => scope.kind === 'local' && scope.hub.id === x.id;
  const isRemoteActive = (r: RemoteHubConnection) => scope.kind === 'remote' && scope.hub.url === r.url;
  const remoteStatusFor = (r: RemoteHubConnection): RemoteProbe =>
    isRemoteActive(r)
      ? {connectivity, authRequired, error: remoteError}
      : (remoteProbes[r.url] ?? {connectivity: 'available', authRequired: false});

  const totalCount = (list?.length ?? 0) + savedRemoteHubs.length;

  return (
    <div className="main">
      <section className="panel" aria-label="Hubs">
        <div className="phead">
          <span className="count">{list ? `${totalCount} known` : ''}</span>
        </div>
        <div className="list-keys">
          <Key size="sm" kind="primary" icon="add" onClick={newHub}>
            New hub…
          </Key>
          <Key size="sm" icon="folder-opened" onClick={addHub}>
            Add a hub folder…
          </Key>
          <Key size="sm" icon="hub" onClick={() => setConnectOpen(true)}>
            Connect to remote hub…
          </Key>
        </div>
        <div className="scroll">
          <div className="item-list" role="listbox" aria-label="Hubs">
            {list?.length === 0 && savedRemoteHubs.length === 0 && (
              <p className="empty-note">No hubs yet. Make one, add a folder, or connect to a remote hub.</p>
            )}
            {list && list.length > 0 && (
              <div role="group" aria-label="Local hubs">
                {savedRemoteHubs.length > 0 && <div className="item-group">Local hubs</div>}
                {list.map(x => {
                  const active = isLocalActive(x);
                  return (
                    <div
                      key={x.id}
                      className="item-row"
                      role="option"
                      aria-selected={selectionKey(pick) === `local:${x.id}` || (!pick && x === selectedLocal)}
                      tabIndex={0}
                      onClick={() => setPick({kind: 'local', id: x.id})}
                      onKeyDown={e => e.key === 'Enter' && setPick({kind: 'local', id: x.id})}
                    >
                      <span className="item-mark">
                        <Icon name="hub" size={18} />
                      </span>
                      <span className="item-row-name">
                        <b>{x.name}</b>
                        <small>
                          {PLACE_NAMES[x.place]} · {st(x)}
                        </small>
                      </span>
                      {active ? <Pill state="live" label="active" /> : <span />}
                    </div>
                  );
                })}
              </div>
            )}
            {savedRemoteHubs.length > 0 && (
              <div role="group" aria-label="Remote hubs">
                <div className="item-group">Remote hubs</div>
                {savedRemoteHubs.map(r => {
                  const active = isRemoteActive(r);
                  const probe = remoteStatusFor(r);
                  const pillState =
                    probe.connectivity === 'connecting'
                      ? 'working'
                      : probe.connectivity === 'unavailable'
                        ? 'failed'
                        : active
                          ? 'live'
                          : 'idle';
                  const pillLabel =
                    probe.connectivity === 'unavailable'
                      ? 'unavailable'
                      : probe.connectivity === 'connecting'
                        ? 'connecting'
                        : active
                          ? 'active'
                          : 'saved';
                  return (
                    <div
                      key={r.url}
                      className="item-row"
                      role="option"
                      aria-selected={selectedRemote?.url === r.url}
                      tabIndex={0}
                      onClick={() => setPick({kind: 'remote', url: r.url})}
                      onKeyDown={e => e.key === 'Enter' && setPick({kind: 'remote', url: r.url})}
                    >
                      <span className="item-mark">
                        <Icon name="hub" size={18} />
                      </span>
                      <span className="item-row-name">
                        <b>{r.name}</b>
                        <small>remote · {remoteHostLabel(r.url)}</small>
                      </span>
                      <Pill state={pillState} label={pillLabel} />
                    </div>
                  );
                })}
              </div>
            )}
          </div>
        </div>
      </section>

      <div className="bay">
        {selectedLocal && (
          <section className="panel" aria-label={selectedLocal.name}>
            <div className="detail-head">
              <span className="item-mark big">
                <Icon name="hub" size={24} />
              </span>
              <div className="detail-head-text">
                <div className="detail-name">{selectedLocal.name}</div>
                <div className="detail-tags">
                  <Tag>{selectedLocal.place === 'local' ? 'this computer' : PLACE_NAMES[selectedLocal.place]}</Tag>
                  <Tag>{selectedLocal.shown}</Tag>
                  {shown && <Tag>hub format {shown.schema}</Tag>}
                  {isLocalActive(selectedLocal) && <Pill state="live" label="active" />}
                </div>
              </div>
              <span className="detail-end">
                {isLocalActive(selectedLocal) ? (
                  <Key size="sm" onClick={() => void disconnect()}>
                    Disconnect (use this machine)
                  </Key>
                ) : (
                  <Key
                    size="sm"
                    kind="primary"
                    disabled={unusable(selectedLocal)}
                    title={
                      gone(selectedLocal)
                        ? "Can't activate a hub whose folder is missing"
                        : selectedLocal.notHub
                          ? "Can't activate a folder that isn't a hub"
                          : selectedLocal.problem
                            ? "Can't activate a hub whose hub.toml can't be read"
                            : undefined
                    }
                    onClick={() =>
                      void connectLocal({
                        id: selectedLocal.id,
                        name: selectedLocal.name,
                        path: selectedLocal.path,
                        place: selectedLocal.place,
                      })
                    }
                  >
                    Use this hub
                  </Key>
                )}
                <Key
                  icon="link-external"
                  busy={opening(selectedLocal)}
                  disabled={unusable(selectedLocal) || !malachiteInstalled || (!!opener.opening && !opener.opening.error)}
                  title={
                    gone(selectedLocal)
                      ? "Can't open a missing hub folder"
                      : selectedLocal.notHub || selectedLocal.problem
                        ? "Can't open a folder that isn't a hub as one"
                        : !malachiteInstalled
                          ? 'Malachite is not installed on this machine — install it on the Apps page'
                          : undefined
                  }
                  onClick={() => void openInMalachite(selectedLocal)}
                >
                  Open in Malachite
                </Key>
              </span>
            </div>

            <div className="hub-tabs">
              <Tabs
                label="Hub"
                value={tab}
                onChange={setTab}
                tabs={[
                  {value: 'overview', label: 'Overview'},
                  {value: 'history', label: 'History', count: versions?.length || undefined},
                  {value: 'settings', label: 'Settings'},
                ]}
              />
              <Key
                size="sm"
                kind="quiet"
                icon="a-console"
                onClick={() => setCli(c => !c)}
                aria-pressed={cli}
                title="Show the command behind each control"
              >
                Commands
              </Key>
            </div>

            <div className="scroll">
              <div className="dbody">
                {(selectedLocal.notHub || selectedLocal.problem) && (
                  <div className="detail-card">
                    <div className="detail-card-head">
                      <b className="bad">{selectedLocal.notHub ? "Isn't a hub" : "Can't read its hub.toml"}</b>
                    </div>
                    <p className="pad">
                      {selectedLocal.notHub
                        ? `${selectedLocal.shown} is there, but it has no hub settings (.paperboat/hub.toml), so it isn't a hub.`
                        : `${selectedLocal.shown}: ${selectedLocal.problem}.`}{' '}
                      Take it off the list. Open in file explorer and Open in Malachite stay disabled.
                    </p>
                    <div className="detail-card-foot">
                      <Key
                        size="sm"
                        onClick={() =>
                          setAsk({
                            help: HELP['remove-hub'],
                            title: `Take ${selectedLocal.name} off the list?`,
                            ok: 'Remove from the list',
                            danger: true,
                            run: () => void removeHub(selectedLocal),
                          })
                        }
                      >
                        Remove from the list
                      </Key>
                    </div>
                  </div>
                )}

                {gone(selectedLocal) && (
                  <div className="detail-card">
                    <div className="detail-card-head">
                      <b className="bad">Can't find the folder</b>
                    </div>
                    <p className="pad">
                      {selectedLocal.shown} was moved or deleted. Point the hub at where it is now, or take it off the list. Open in file
                      explorer and Open in Malachite stay disabled until the folder is found.
                    </p>
                    <div className="detail-card-foot">
                      <Key size="sm" onClick={() => void move(selectedLocal)}>
                        Find folder…
                      </Key>
                      <Key
                        size="sm"
                        onClick={() =>
                          setAsk({
                            help: HELP['remove-hub'],
                            title: `Take ${selectedLocal.name} off the list?`,
                            ok: 'Remove from the list',
                            danger: true,
                            run: () => void removeHub(selectedLocal),
                          })
                        }
                      >
                        Remove from the list
                      </Key>
                      {cli && <code>paperboat hub move {selectedLocal.id} &lt;folder&gt;</code>}
                    </div>
                  </div>
                )}

                {tab === 'overview' && !unusable(selectedLocal) && !shown && !overviewError && (
                  <div className="empty-state">
                    <Spinner /> reading hub overview
                  </div>
                )}

                {tab === 'overview' && !unusable(selectedLocal) && overviewError && !shown && (
                  <HubOverview state="unavailable" error={overviewError} />
                )}

                {tab === 'overview' && shown && (
                  <>
                    <div className="detail-card hub-stats">
                      {[
                        [shown.holds.notes, 'notes'],
                        [shown.holds.runs, 'runs'],
                        [shown.holds.models, 'models'],
                        [shown.holds.files, 'files'],
                        [formatBytes(shown.holds.bytes), 'on disk'],
                      ].map(([n, l]) => (
                        <div key={l}>
                          <b>{n}</b>
                          <small>{l}</small>
                        </div>
                      ))}
                    </div>
                    <div className="detail-card">
                      <div className="detail-card-head">
                        <b>Location</b>
                        {cli && <code className="hub-cmd">paperboat hub show {shown.name}</code>}
                      </div>
                      <dl className="facts2">
                        <dt>Folder</dt>
                        <dd className="hub-location-dd">
                          <span className="hub-location-path" title={shown.path}>
                            {shown.shown}
                          </span>
                          <Key
                            size="sm"
                            icon="folder-opened"
                            busy={openingFolder}
                            disabled={unusable(selectedLocal) || openingFolder}
                            onClick={() => void openFolder(shown.path)}
                          >
                            Open in file explorer
                          </Key>
                        </dd>
                        <dt>History</dt>
                        <dd>
                          {versions ? `${versions.length} versions` : <Spinner size={12} label="reading the history" />} · kept{' '}
                          {KEEP[shown.keep]}
                        </dd>
                        <dt>Made</dt>
                        <dd>
                          {shown.created.slice(0, 10)} by {shown.author || 'unknown'}
                        </dd>
                      </dl>
                    </div>
                    <HubOverview
                      counts={shown.fileTypes}
                      recent={shown.recent ?? []}
                      state={overviewError ? 'unavailable' : 'ready'}
                      error={overviewError || undefined}
                    />
                  </>
                )}

                {tab === 'history' && !unusable(selectedLocal) && (
                  <div className="detail-card">
                    <div className="detail-card-head">
                      <b>Versions</b>
                      <span className="label">saved automatically · kept {shown ? KEEP[shown.keep] : ''}</span>
                      <span className="detail-end">
                        <label className="well" style={{minWidth: 240}}>
                          <input
                            placeholder="Only this file or folder…"
                            value={only}
                            onChange={e => setOnly(e.target.value)}
                            aria-label="Only this file or folder"
                          />
                        </label>
                      </span>
                    </div>
                    {versions?.length === 0 && (
                      <p className="empty-note">No versions{only ? ` of ${only}` : ''} yet: saved changes become versions.</p>
                    )}
                    {versions?.map((v, i) => (
                      <div key={v.id} className="hub-ver">
                        <time>{when(v.time)}</time>
                        <span>
                          {v.what}
                          <small>{v.author}</small>
                        </span>
                        {i > 0 && (
                          <Key
                            size="sm"
                            onClick={() =>
                              setAsk({
                                help: HELP['restore-version'],
                                title: `Restore ${only || `all of ${selectedLocal.name}`} as it was ${when(v.time)}?`,
                                note: 'The current version stays in the history; you can come back to it.',
                                ok: 'Restore',
                                run: () =>
                                  void run(
                                    `hub restore ${selectedLocal.id} ${v.id}${only ? ` ${literal(only)}` : ''}`,
                                    `Restoring ${only || selectedLocal.name}`,
                                  ),
                              })
                            }
                          >
                            Restore…
                          </Key>
                        )}
                      </div>
                    ))}
                    {cli && (
                      <div className="detail-card-foot">
                        <code>
                          paperboat hub history {selectedLocal.name}
                          {only ? ` ${only}` : ''}
                        </code>
                      </div>
                    )}
                  </div>
                )}

                {tab === 'settings' && shown && (
                  <div className="hub-settings">
                    <HubSettings
                      hub={kit(selectedLocal)}
                      values={{author: shown.author, keep: shown.keep, ignore: shown.ignore}}
                      commands={cli}
                      onSet={(k, v) => void run(`hub config ${selectedLocal.id} ${k} ${q(String(v))}`, `${selectedLocal.name}: ${k}`)}
                      onRename={() =>
                        setAsk({
                          help: HELP['rename-hub'],
                          title: 'Rename the hub',
                          label: 'Name',
                          value: selectedLocal.name,
                          ok: 'Rename',
                          note: 'The folder keeps its name; apps show this one.',
                          run: async n => {
                            const j = await run(`hub rename ${selectedLocal.id} ${q(n)}`, `Renaming ${selectedLocal.name}`);
                            await followActive(selectedLocal, j.state === 'done');
                          },
                        })
                      }
                      onMove={() => void move(selectedLocal)}
                      onRemove={() =>
                        setAsk({
                          help: HELP['remove-hub'],
                          title: `Take ${selectedLocal.name} off the list?`,
                          note: 'Paperboat forgets it; the folder and its files stay. Opening it again adds it back.',
                          ok: 'Remove from the list',
                          danger: true,
                          run: () => void removeHub(selectedLocal),
                        })
                      }
                    />
                    <section className="settings-section">
                      <h3>Packages</h3>
                      <div className="set-row">
                        <div className="sl">
                          <b>Inherit user packages</b>
                          <small>
                            When on, packages and runtime dependencies installed for your user also apply in this hub. Turn off for strict
                            per-hub isolation.
                          </small>
                          {cli && (
                            <code className="hub-cmd">
                              paperboat package hub-policy {q(selectedLocal.path)} --inherit-user {String(!(shown.inheritUser ?? true))}
                            </code>
                          )}
                        </div>
                        <div className="sctl">
                          <Switch
                            label="Inherit user packages"
                            checked={shown.inheritUser ?? true}
                            onChange={next => void toggleInheritUser(selectedLocal, next)}
                          />
                        </div>
                      </div>
                    </section>
                  </div>
                )}
              </div>
            </div>
          </section>
        )}

        {!selectedLocal && selectedRemote && (
          <section className="panel" aria-label={selectedRemote.name}>
            {(() => {
              const probe = remoteStatusFor(selectedRemote);
              const host = remoteHostLabel(selectedRemote.url);
              const active = isRemoteActive(selectedRemote);
              return (
                <>
                  <div className="detail-head">
                    <span className="item-mark big">
                      <Icon name="hub" size={24} />
                    </span>
                    <div className="detail-head-text">
                      <div className="detail-name">{selectedRemote.name}</div>
                      <div className="detail-tags">
                        <Tag>remote</Tag>
                        <Tag>{host}</Tag>
                        <Pill
                          state={probe.connectivity === 'connecting' ? 'working' : probe.connectivity === 'unavailable' ? 'failed' : 'live'}
                          label={probe.connectivity}
                        />
                      </div>
                    </div>
                    <span className="detail-end">
                      {active ? (
                        <Key size="sm" onClick={() => void disconnect()}>
                          Disconnect (use this machine)
                        </Key>
                      ) : (
                        <Key size="sm" kind="primary" onClick={() => void connectRemote(selectedRemote)}>
                          Use this hub
                        </Key>
                      )}
                      {probe.authRequired && (
                        <Key size="sm" onClick={() => void signInRemoteHub(selectedRemote)}>
                          Sign in…
                        </Key>
                      )}
                      <Key
                        size="sm"
                        kind="quiet"
                        onClick={() =>
                          setAsk({
                            help: HELP['remove-hub'],
                            title: 'Forget the remote hub',
                            note: `${selectedRemote.name}: removes this saved remote URL from your computer; nothing on the remote server is changed.`,
                            ok: 'Forget',
                            danger: true,
                            run: () => void forgetRemoteHub(selectedRemote.url),
                          })
                        }
                      >
                        Forget…
                      </Key>
                    </span>
                  </div>
                  <div className="scroll">
                    <div className="dbody">
                      {remoteOverview && (
                        <div className="detail-card hub-stats">
                          {[
                            [remoteOverview.holds.notes, 'notes'],
                            [remoteOverview.holds.runs, 'runs'],
                            [remoteOverview.holds.models, 'models'],
                            [remoteOverview.holds.files, 'files'],
                            [formatBytes(remoteOverview.holds.bytes), 'on disk'],
                          ].map(([n, l]) => (
                            <div key={l}>
                              <b>{n}</b>
                              <small>{l}</small>
                            </div>
                          ))}
                        </div>
                      )}
                      <div className="detail-card">
                        <div className="detail-card-head">
                          <b>Location</b>
                        </div>
                        <dl className="facts2">
                          <dt>Server</dt>
                          <dd className="hub-location-dd">
                            <span className="hub-location-path">remote · {host}</span>
                            <Key size="sm" icon="folder-opened" disabled title="Remote hubs live on the server">
                              Open in file explorer
                            </Key>
                          </dd>
                          <dt>Address</dt>
                          <dd title={selectedRemote.url}>{selectedRemote.url}</dd>
                        </dl>
                        <div className="detail-card-foot">Remote hubs live on the server.</div>
                      </div>
                      {probe.connectivity === 'connecting' && !remoteOverview && (
                        <div className="empty-state">
                          <Spinner /> connecting to {host}
                        </div>
                      )}
                      {probe.connectivity !== 'connecting' && remoteOverview && (
                        <HubOverview counts={remoteOverview.fileTypes} recent={remoteOverview.recent} />
                      )}
                      {probe.connectivity === 'unavailable' && (
                        <HubOverview
                          state="unavailable"
                          error={
                            probe.authRequired
                              ? 'Sign in required to load overview.'
                              : overviewError || probe.error || 'Remote hub is unavailable.'
                          }
                        />
                      )}
                    </div>
                  </div>
                </>
              );
            })()}
          </section>
        )}

        {!selectedLocal && !selectedRemote && (
          <section className="panel" aria-label="No hub selected">
            <div className="empty-state">
              <span>Select a hub, create one, or connect to a remote hub.</span>
            </div>
          </section>
        )}
      </div>

      {ask && <AskDialog ask={ask} onClose={() => setAsk(null)} />}
      {connectOpen && (
        <ConnectRemoteDialog
          onClose={() => setConnectOpen(false)}
          onConnected={async (url, name, code, displayName) => {
            const saved = (await bridge().hubRemoteSave({url, name})) as RemoteHubConnection;
            if (code.trim()) {
              const body = new URLSearchParams({
                name: displayName.trim() || 'Launcher',
                code: code.trim(),
              }).toString();
              const res = await bridge()
                .hubRemoteFetch(saved.id, `${saved.url}/auth/sign-in`, {
                  method: 'POST',
                  headers: {'content-type': 'application/x-www-form-urlencoded'},
                  body,
                })
                .catch(() => null);
              if (res && res.status >= 400) {
                show({...toast('launcher.msg.remote-open-failed', {app: saved.name, error: `Sign-in failed (${res.status})`})});
              }
            }
            await connectRemote(saved);
            const status = await checkRemoteHealth();
            if (status.authRequired && !code.trim()) {
              await signInRemote(saved);
            }
            setPick({kind: 'remote', url: saved.url});
            setConnectOpen(false);
            setRev(v => v + 1);
          }}
        />
      )}
      {onClose && <span hidden aria-hidden="true" />}
    </div>
  );
}

function ConnectRemoteDialog({
  onClose,
  onConnected,
}: {
  onClose: () => void;
  onConnected: (url: string, name: string, code: string, displayName: string) => Promise<void>;
}) {
  const [url, setUrl] = useState('');
  const [name, setName] = useState('');
  const [code, setCode] = useState('');
  const [displayName, setDisplayName] = useState('');
  const [busy, setBusy] = useState(false);
  const [submitErr, setSubmitErr] = useState('');

  const parsed = url.trim() ? parseRemoteHubUrl(url) : null;
  const urlInvalid = Boolean(url.trim()) && !parsed;
  const canSubmit = Boolean(parsed) && !busy;

  const submit = async () => {
    if (!parsed || busy) return;
    setBusy(true);
    setSubmitErr('');
    try {
      await onConnected(parsed.url, name.trim() || parsed.hubId, code, displayName);
    } catch (e) {
      setSubmitErr(e instanceof Error ? e.message : String(e));
      setBusy(false);
    }
  };

  return (
    <Dialog
      help={HELP['connect-remote']}
      title="Connect to remote hub"
      focus="input[name=remote-url]"
      onClose={onClose}
      actions={
        <>
          <Key kind="primary" busy={busy} disabled={!canSubmit} onClick={() => void submit()}>
            Connect
          </Key>
          <Key shortcut="Esc" onClick={onClose}>
            Cancel
          </Key>
        </>
      }
    >
      <p>Paste a shared Paperboat hub URL. Cookies and credentials stay isolated per remote hub.</p>
      <label className={`well${urlInvalid ? ' error' : ''}`}>
        <input
          name="remote-url"
          aria-label="Remote hub URL"
          placeholder="https://hub.example.org/h/my-hub or http://127.0.0.1:30470/h/my-hub"
          value={url}
          onChange={e => setUrl(e.target.value)}
          onKeyDown={e => e.key === 'Enter' && canSubmit && void submit()}
        />
      </label>
      {urlInvalid && (
        <p className="field-error" role="alert">
          Use https://host/h/&lt;hubId&gt; (or http://127.0.0.1:port/h/&lt;hubId&gt; for local dev).
        </p>
      )}
      <label className="well">
        <input
          aria-label="Label (optional)"
          placeholder={parsed ? `Name (default: ${parsed.hubId})` : 'Label (optional)'}
          value={name}
          onChange={e => setName(e.target.value)}
        />
      </label>
      <label className="well">
        <input
          aria-label="Developer code (optional)"
          placeholder="Developer code (if required)"
          value={code}
          onChange={e => setCode(e.target.value)}
        />
      </label>
      {code.trim() && (
        <label className="well">
          <input
            aria-label="Your name"
            placeholder="Your name (shown to collaborators)"
            value={displayName}
            onChange={e => setDisplayName(e.target.value)}
          />
        </label>
      )}
      {submitErr && (
        <p className="field-error" role="alert">
          {submitErr}
        </p>
      )}
    </Dialog>
  );
}
