// Hub Manager (paperboat#16, paperboat#732): manages local hubs (`paperboat hub …`) and saved hubs on a server,
// sets the Launcher's global active `HubScope`, and renders the Hub Overview
// (`Location` + `Reveal folder` + `HubOverview` 5-category pie chart and recent modifications). A hub on a server has
// People too, and for its host Invite….

import {useCallback, useEffect, useRef, useState, type KeyboardEvent, type MouseEvent} from 'react';
import {
  AskDialog,
  Dialog,
  Key,
  Panel,
  Pill,
  Spinner,
  Tabs,
  formatBytes,
  useDismiss,
  usePanelFit,
  type Ask,
  type PanelsHidden,
  composing,
} from '@paperboatlab/ui';
import {
  HubGone,
  HubHead,
  HubInvite,
  HubList,
  HubOverview,
  HubPeopleTab,
  HubSettings,
  PLACE_NAMES,
  hubStatus,
  hubTrouble,
  isHost,
  useHubPeople,
  type Hub as KitHub,
  type HubFileTypeCounts,
  type HubListRow,
  type HubPlace,
} from '@paperboatlab/ui/hub';
import {
  keptApps,
  needsHttps,
  parseRemoteHubUrl,
  quoteWord as q,
  type HubConnectivity,
  type HubOverview as HubOverviewData,
  type HubRecentChange,
  type RemoteHubConnection,
  type Waits,
} from '@paperboat/client/browser';
import {makeAct, type Show} from './act.ts';
import type {Bridge} from '../electron/bridge.ts';
import {bridge} from './bridge.ts';
import {HELP, toast} from './docs.ts';
import {useReveal} from './reveal.ts';
import {remoteHostLabel, remotePill, remoteTrouble, signInSays, useHubScope} from './hubScope.tsx';
import {RemoveHubDialog, type Removal} from './RemoveHub.tsx';
import {HUB_LIST} from './hubScopeModel.ts';
import {NewHub} from './NewHub.tsx';
import {RemoveFromList, useListedHubs, useServers, type Server} from './serverHubs.tsx';
import {pageLink} from '../electron/joinLink.ts';
import {localDay, localMinute} from './when.ts';

/** `hub list --no-counts --json` */
interface HubInfo {
  id: string;
  path: string;
  shown: string;
  /** On this computer, a cloud folder's too: a hub reached over the network is never in the list. */
  place: Exclude<HubPlace, 'remote' | 'server'>;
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

/** The folder is gone: `missing` without what says it is there (notHub, problem). */
const gone = (h: HubInfo) => Boolean(h.missing && !h.notHub && !h.problem);
/** The kit's Hub, with why it can't be used: the kit says it (hubTrouble), "isn't a hub" or the problem before "can't find the folder". */
const kit = (h: HubInfo): KitHub & Pick<HubInfo, 'place'> => ({
  id: h.id,
  name: h.name,
  place: h.place,
  path: h.shown,
  missing: h.missing,
  notHub: h.notHub,
  problem: h.problem,
});
/** A hub that can't be used as one: its folder is gone, has no hub settings, or its hub.toml can't be read. */
const unusable = (h: HubInfo) => Boolean(h.missing || h.notHub || h.problem);
const st = (h: HubInfo) => {
  const s = hubStatus(kit(h));
  return s ? <span className={s.bad ? 'bad' : undefined}>{s.text}</span> : h.shown;
};
const KEEP = {'90d': '90 days', '1y': '1 year', always: 'always'};
// a file or folder as typed is a name: one that starts with a dash is not an option of the command
const literal = (name: string) => q(name.startsWith('-') ? `./${name}` : name);
/** The hub list's width. */
const LIST = 312;
/** What the list and the view don't share of the window: the dialog's margins and its edges, the frame round the bay, the
 *  bay's edges and padding. */
const around = (width: number) => width - Math.min(1060, width - 32) + 28;

/** The Hubs dialog's first focus: the list's first key, or, folded in a narrow window, the bar that shows the list. */
export const HUBS_FOCUS = '.hubs-ws .panel.side:not(.hidden) .tools .key, .hubs-ws .panel-slim';

/** `over`: the window is over an app's (HubsOver), showing `over.app`, on the folder `over.path` if it is on one of this
 *  computer, else the scope is that window's remote hub. "Use this hub", a double click and
 *  Enter then take that window to the hub chosen, and "Close hub" closes it there; the Launcher's own hub stays. */
export function Hubs({show, onClose, over}: {show: Show; onClose?: () => void; over?: {app: string; path: string}}) {
  const {
    scope,
    localClient,
    savedRemoteHubs,
    connectivity,
    authRequired,
    remoteError,
    connectLocal,
    connectRemote,
    disconnect,
    forgetRemoteHub,
    makeRemoteHub,
    checkRemoteHealth,
    signInRemote,
    remoteFetchFor,
    setLocalHubMissing,
  } = useHubScope();
  const localAct = useCallback(
    (line: string, title: string, opts?: {quiet?: boolean}) => makeAct(localClient, show)(line, title, opts),
    [localClient, show],
  );

  const [list, setList] = useState<HubInfo[] | null>(null);
  const [listError, setListError] = useState('');
  const [pick, setPick] = useState<Selection | null>(() => {
    if (scope.kind === 'local') return {kind: 'local', id: scope.hub.id};
    if (scope.kind === 'remote') return {kind: 'remote', url: scope.hub.url};
    return null;
  });
  // a window opened on a hub on a server starts with who is in it
  const [tab, setTab] = useState<'overview' | 'people' | 'history' | 'settings'>(scope.kind === 'remote' ? 'people' : 'overview');
  const [shown, setShown] = useState<Shown | null>(null);
  const [overviewError, setOverviewError] = useState('');
  const [remoteOverview, setRemoteOverview] = useState<HubOverviewData | null>(null);
  const [remoteProbes, setRemoteProbes] = useState<Record<string, RemoteProbe>>({});
  const [versions, setVersions] = useState<Version[] | null>(null);
  const [only, setOnly] = useState('');
  const [cli, setCli] = useState(false);
  const [ask, setAsk] = useState<Ask | null>(null);
  const [making, setMaking] = useState(false);
  const [removing, setRemoving] = useState<{hub: HubInfo; note?: string; removal: Removal} | null>(null);
  const [connectOpen, setConnectOpen] = useState(false);
  const [revealing, reveal] = useReveal();
  const [rev, setRev] = useState(0);
  // over an app's window: that app as `app list` names it, whether this computer has it, and the remote hub that does not
  // share it. A name the list doesn't have is a remote page's own word: it is shown nowhere and goes into no command
  const [here, setHere] = useState<{name?: string; label: string; installed: boolean; waits?: Waits | null} | null>(null);
  const [unshared, setUnshared] = useState('');
  useEffect(() => {
    if (!over) return;
    void keptApps(argv => localClient.query(argv.join(' '))).then(
      list => {
        const a = (list as {name: string; label?: string; installed?: unknown; waits?: Waits | null}[]).find(x => x.name === over.app);
        setHere({name: a?.name, label: a ? (a.label ?? a.name) : 'This app', installed: Boolean(a?.installed), waits: a?.waits});
      },
      () => {},
    );
  }, [localClient, over?.app, rev]);
  const notHere = here && !here.installed; // the window is on a remote hub, and this computer has no such app
  const unlisted = notHere && !here.name;
  // nothing in the index fits this Paperboat: no Install that can succeed, and why
  const tooNew = notHere && here.waits && !here.waits.instead ? here.waits.words : '';
  // the list folds to its slim bar when the view would get less than 420 px beside it, and then opens over the view
  const [hidden, setHidden] = useState<PanelsHidden>({hubs: false});
  const fit = usePanelFit({hidden, onHidden: setHidden, panels: {hubs: LIST}, main: 420, fixed: around});
  const frame = useRef<HTMLDivElement>(null);
  // Escape folds a list that lies over the view before it closes the window
  useDismiss(frame, () => fit.fold('hubs'), {enabled: fit.overlay === 'hubs', counts: () => false});

  // Race-free guards for switching between hubs.
  const requestIdRef = useRef(0);
  const selectedKeyRef = useRef('');

  const load = useCallback(
    () =>
      localClient.run(HUB_LIST).then(j => {
        setListError(j.state === 'done' ? '' : (j.error ?? ''));
        if (j.state !== 'done') return;
        const rows = j.result as HubInfo[];
        setList(rows);
        if (scope.kind === 'local') {
          const activeRow = rows.find(r => r.id === scope.hub.id);
          setLocalHubMissing(Boolean(activeRow && gone(activeRow)));
        }
        // over a window on a folder of this computer: that hub is the active and chosen one, now it is known
        const on = scope.kind === 'none' && rows.find(r => r.path === over?.path);
        if (!on) return;
        setPick(p => p ?? {kind: 'local', id: on.id});
        void connectLocal({id: on.id, name: on.name, path: on.path});
      }),
    [localClient, scope, setLocalHubMissing, connectLocal, over?.path],
  );
  useEffect(() => {
    void load();
  }, [load, rev]);

  const selectedLocal: HubInfo | undefined =
    pick?.kind === 'remote'
      ? undefined
      : (list?.find(x => x.id === (pick?.kind === 'local' ? pick.id : '')) ?? (pick ? undefined : list?.[0]));
  const selectedRemote: RemoteHubConnection | undefined =
    pick?.kind === 'remote'
      ? savedRemoteHubs.find(r => r.url === pick.url)
      : !selectedLocal && !list?.length && (list || !over) // over a window, none is chosen until the list is in
        ? savedRemoteHubs[0]
        : undefined;

  const activeSelKey = selectedLocal ? `local:${selectedLocal.id}` : selectedRemote ? `remote:${selectedRemote.url}` : '';
  selectedKeyRef.current = activeSelKey;

  useEffect(() => {
    if (selectedRemote ? tab !== 'overview' && tab !== 'people' : tab === 'people') setTab('overview');
  }, [selectedRemote, tab]);

  // a link led to a hub on a server: it is the chosen one, if this window was open meanwhile
  useEffect(() => bridge().onJoined(hub => setPick({kind: 'remote', url: hub.url})), []);

  // the chosen hub on a server: who is in it, kept up to date while it is shown
  const people = useHubPeople(selectedRemote && `${selectedRemote.url}/`, {
    fetch: selectedRemote && (remoteFetchFor(selectedRemote.id) as typeof fetch),
    show,
  });
  const listed = useListedHubs(
    savedRemoteHubs,
    remoteFetchFor,
    rev,
    selectedRemote && people?.data && {url: selectedRemote.url, people: people.data.people.length},
  );
  const servers = useServers(savedRemoteHubs, remoteFetchFor, rev);
  const goneBy = selectedRemote && (people?.gone?.by ?? listed[selectedRemote.url]?.goneBy);
  // one that doesn't answer yet, or has no People to give, keeps to its overview
  const hasPeople = Boolean(people && !goneBy && (people.data || !people.error));
  const remoteTab = hasPeople && tab === 'people' ? 'people' : 'overview';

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
        // a 403 is a server that doesn't share this hub there, not one that waits for a sign-in
        if (res.status === 401) {
          setRemoteProbes(p => ({...p, [remote.url]: {connectivity: 'unavailable', authRequired: true}}));
          return;
        }
        if (!res.ok) {
          setRemoteProbes(p => ({...p, [remote.url]: {connectivity: 'unavailable', authRequired: false, error: `HTTP ${res.status}`}}));
          return;
        }
        const data = (await res.json()) as HubOverviewData;
        if (ac.signal.aborted || requestIdRef.current !== myReq || selectedKeyRef.current !== myKey) return;
        setRemoteProbes(p => ({...p, [remote.url]: {connectivity: 'available', authRequired: false}}));
        setRemoteOverview(data);
        if (!over) return;
        // the hub's server says which apps it serves: the window's app may not be one
        const apps = await fetcher(`${remote.url}/api/launcher/apps`, {credentials: 'include', signal: ac.signal});
        if (!apps.ok) return;
        const served = ((await apps.json()) as {apps?: {name: string; launchUrl?: string}[]}).apps ?? [];
        if (ac.signal.aborted || requestIdRef.current !== myReq || selectedKeyRef.current !== myKey) return;
        // every shared hub serves some app: an empty list is a server that couldn't read its own, and says nothing of this one
        if (!served.length) return;
        setUnshared(served.some(a => a.name === over.app && a.launchUrl) ? '' : remote.url);
      } catch (err) {
        if (ac.signal.aborted || requestIdRef.current !== myReq || selectedKeyRef.current !== myKey) return;
        const msg = err instanceof Error ? err.message : String(err);
        setRemoteProbes(p => ({...p, [remote.url]: {connectivity: 'unavailable', authRequired: false, error: msg}}));
      }
    },
    [remoteFetchFor, over?.app],
  );

  useEffect(() => {
    setRemoteOverview(null);
    if (!selectedRemote) return;
    void loadRemoteOverview(selectedRemote);
    if (scope.kind === 'remote' && scope.hub.url === selectedRemote.url) {
      void checkRemoteHealth();
    }
    const {url} = selectedRemote;
    // left before it answered, a hub is "saved" again, not "connecting" for good: its late answer is dropped
    return () =>
      setRemoteProbes(p => {
        if (p[url]?.connectivity !== 'connecting') return p;
        const rest = {...p};
        delete rest[url];
        return rest;
      });
  }, [selectedRemote?.url, rev, loadRemoteOverview, scope, checkRemoteHealth]);

  const run = async (line: string, title: string) => {
    const j = await localAct(line, title);
    setRev(r => r + 1);
    return j;
  };

  async function newHub(n: string, on?: Server) {
    if (!on) {
      const j = await run(`hub new ${q(n)}`, `Making ${n}`);
      if (j.state === 'done' && j.result && typeof j.result === 'object') {
        const created = j.result as {id?: string};
        if (created.id) setPick({kind: 'local', id: created.id});
      }
      return;
    }
    const id = show({...toast('launcher.msg.hub-making', {name: n}), state: 'working'});
    const made = await makeRemoteHub(on.through.id, n).catch((e: Error) => ({error: e.message}));
    if ('error' in made) {
      show({...toast('launcher.msg.hub-not-made', {name: n, why: made.error}), id});
      return;
    }
    // chosen in the list, under Server; the hub in use stays
    show({...toast('launcher.msg.command-done', {title: `Making ${n}`, said: 'done'}), id});
    setPick({kind: 'remote', url: made.hub.url});
    setTab('overview');
    setRev(r => r + 1);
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
    // over an app's window: it stays on its files (the command's own notice says the hub is off the list), and reopens
    // on a folder's new place once its app is asked
    if (gone && over) return;
    if (gone) return disconnect();
    const now = ((await localClient.query(HUB_LIST)) as HubInfo[]).find(r => r.id === x.id);
    if (!now || unusable(now)) return;
    await connectLocal({id: now.id, name: now.name, path: now.path});
    if (over && now.path !== x.path) await goThere(now.name, {kind: 'local', path: now.path});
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

  // what would go with it is asked of the CLI first; where it can't say, the hub leaves the list and nothing is removed
  async function askRemove(x: HubInfo, note?: string) {
    const removal = (await localClient.query(`hub remove ${x.id} --dry-run`).catch(() => ({brought: [], stays: []}))) as Removal;
    setRemoving({hub: x, note, removal});
  }

  async function removeHub(x: HubInfo, packages: boolean) {
    const j = await run(
      `hub remove ${x.id}${packages ? ' --yes' : ''}`,
      packages ? `Removing ${x.name} and its packages` : `Removing ${x.name}`,
    );
    // a package that couldn't be removed fails the command, and the hub has left the list all the same
    const off = j.state === 'done' || !((await localClient.query(HUB_LIST)) as HubInfo[]).some(r => r.id === x.id);
    await followActive(x, off, true);
  }

  const openFolder = (hubPath: string) =>
    reveal(
      () => bridge().openFolder(hubPath),
      why => show({...toast('launcher.msg.open-folder-failed', {error: why})}),
    );

  async function signInRemoteHub(r: RemoteHubConnection) {
    const ok = await signInRemote(r);
    if (ok) {
      if (scope.kind === 'remote' && scope.hub.url === r.url) await checkRemoteHealth();
      setRev(v => v + 1);
    }
  }

  // over an app's window the choice is that window's: the Launcher asks the app, then takes it there
  async function goThere(name: string, to: Parameters<Bridge['goToHub']>[0]) {
    const why = await bridge()
      .goToHub(to)
      .catch(e => (e instanceof Error ? e.message : String(e)));
    if (why) show({...toast('launcher.msg.hub-not-opened', {hub: name, error: why})});
  }
  const takeLocal = (x: HubInfo) =>
    over ? goThere(x.name, {kind: 'local', path: x.path}) : connectLocal({id: x.id, name: x.name, path: x.path, place: x.place});
  const takeRemote = (r: RemoteHubConnection) => (over ? goThere(r.name, {kind: 'remote', url: r.url}) : connectRemote(r));
  const row = (target: EventTarget) => (target as Element).closest<HTMLElement>('[data-item]');
  // a double click or Enter on a row is its "Use this hub"; on the window's own hub, back to the window
  const opening = (use: (id: string) => void) => {
    if (!over) return {};
    return {
      onDoubleClick: (e: MouseEvent) => {
        const at = row(e.target);
        if (at) use(at.dataset.item!);
      },
      // (captured: the list takes Enter for itself, and chooses the row too)
      onKeyDownCapture: (e: KeyboardEvent) => {
        const at = row(e.target);
        if (e.key === 'Enter' && at === e.target) use(at.dataset.item!);
      },
    };
  };

  // a row is a folder of this computer or the address of a hub on a server
  const rowOf = (id: string): Selection =>
    id.startsWith('local:') ? {kind: 'local', id: id.slice('local:'.length)} : {kind: 'remote', url: id.slice('remote:'.length)};
  // the press chooses a hub on a server, not the click: this computer's hubs come in above those rows and move them, and
  // a click let go over another row than it was pressed on is no row's
  const pressing = {
    onMouseDown: (e: MouseEvent) => {
      const at = row(e.target);
      if (at && e.button === 0 && rowOf(at.dataset.item!).kind === 'remote') setPick(rowOf(at.dataset.item!));
    },
  };
  const use = (id: string) => {
    const at = rowOf(id);
    if (at.kind === 'local') {
      const x = list?.find(x => x.id === at.id);
      if (x && isLocalActive(x)) bridge().closeView();
      else if (x && !unusable(x) && !notHere) void takeLocal(x);
    } else {
      const r = savedRemoteHubs.find(r => r.url === at.url);
      if (r && isRemoteActive(r)) bridge().closeView();
      else if (r && r.url !== unshared && !listed[r.url]?.goneBy) void takeRemote(r);
    }
  };

  const isLocalActive = (x: HubInfo) => scope.kind === 'local' && scope.hub.id === x.id;
  const isRemoteActive = (r: RemoteHubConnection) => scope.kind === 'remote' && scope.hub.url === r.url;
  const remoteStatusFor = (r: RemoteHubConnection): RemoteProbe =>
    isRemoteActive(r)
      ? {connectivity, authRequired, error: remoteError}
      : (remoteProbes[r.url] ?? {connectivity: 'available', authRequired: false});

  const totalCount = (list?.length ?? 0) + savedRemoteHubs.length;
  const rows: HubListRow[] = [
    ...(list ?? []).map(x => ({
      id: `local:${x.id}`,
      name: x.name,
      place: x.place,
      sub: (
        <>
          {PLACE_NAMES[x.place]} · {st(x)}
        </>
      ),
      active: isLocalActive(x),
    })),
    ...savedRemoteHubs.map(r => {
      const out = Boolean(listed[r.url]?.goneBy);
      const trouble = out ? null : remotePill(remoteStatusFor(r));
      const count = listed[r.url]?.people;
      return {
        id: `remote:${r.url}`,
        name: r.name,
        place: 'server' as const,
        people: count,
        sub: count === undefined ? remoteHostLabel(r.url) : undefined,
        active: !out && isRemoteActive(r),
        end: trouble && <Pill {...trouble} />,
      };
    }),
  ];

  return (
    <div className="hubs-ws" ref={frame}>
      <Panel
        side="left"
        name="Hubs"
        showName={false}
        icon="hub"
        width={LIST}
        count={list ? `${totalCount} hub${totalCount === 1 ? '' : 's'}` : ''}
        tools={
          <>
            <Key size="sm" kind="quiet" round icon="add" label="New hub…" onClick={() => setMaking(true)} />
            <Key size="sm" kind="quiet" round icon="folder-opened" label="Add a hub folder…" onClick={addHub} />
            <Key size="sm" kind="quiet" round icon="hub" label="Connect to remote hub…" onClick={() => setConnectOpen(true)} />
          </>
        }
        {...fit.panel('hubs')}
      >
        {over && !list && (
          <p className="empty-note">
            {listError ? (
              `Couldn't read the hubs: ${listError}`
            ) : (
              <>
                <Spinner size={12} /> reading the hubs
              </>
            )}
          </p>
        )}
        {list?.length === 0 && savedRemoteHubs.length === 0 && (
          <p className="empty-note">No hubs yet. Make one, add a folder, or connect to a remote hub.</p>
        )}
        {rows.length > 0 && (
          <div {...pressing} {...opening(use)}>
            <HubList
              rows={rows}
              chosen={selectedLocal ? `local:${selectedLocal.id}` : selectedRemote ? `remote:${selectedRemote.url}` : undefined}
              onChoose={id => setPick(rowOf(id))}
            />
          </div>
        )}
      </Panel>

      <div className="bay" data-main>
        {selectedLocal && (
          <Panel
            name={selectedLocal.name}
            showName={false}
            fill
            head={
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
            }
            tools={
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
            }
          >
            <HubHead
              name={selectedLocal.name}
              status={isLocalActive(selectedLocal) ? {state: 'live', label: 'active'} : undefined}
              facts={unlisted ? ['this app is not installed on this computer'] : notHere && here.waits ? [here.waits.words] : []}
            >
              {isLocalActive(selectedLocal) ? (
                <Key size="sm" onClick={() => void (over ? goThere(selectedLocal.name, {kind: 'none'}) : disconnect())}>
                  Close hub
                </Key>
              ) : notHere && here.name && !unusable(selectedLocal) ? (
                <Key
                  size="sm"
                  kind="primary"
                  disabled={Boolean(tooNew)}
                  title={tooNew || undefined}
                  onClick={() => void run(`app install ${here.name}`, `Installing ${here.label}`)}
                >
                  Install {here.label}
                </Key>
              ) : (
                <Key
                  size="sm"
                  kind="primary"
                  disabled={unusable(selectedLocal) || Boolean(unlisted)}
                  title={
                    unlisted
                      ? 'This app is not installed on this computer'
                      : gone(selectedLocal)
                        ? "Can't activate a hub whose folder is missing"
                        : selectedLocal.notHub
                          ? "Can't activate a folder that isn't a hub"
                          : selectedLocal.problem
                            ? "Can't activate a hub whose hub.toml can't be read"
                            : undefined
                  }
                  onClick={() => void takeLocal(selectedLocal)}
                >
                  Use this hub
                </Key>
              )}
            </HubHead>

            <div className="scroll">
              <div className="dbody">
                {(selectedLocal.notHub || selectedLocal.problem) && (
                  <div className="detail-card">
                    <div className="detail-card-head">
                      <b className="bad">{hubTrouble(kit(selectedLocal))}</b>
                    </div>
                    <p className="pad">
                      {selectedLocal.notHub
                        ? `${selectedLocal.shown} is there, but it has no hub settings (.paperboat/hub.toml).`
                        : `${selectedLocal.shown} is there, but its hub.toml can't be read.`}{' '}
                      Take it off the list.
                    </p>
                    <div className="detail-card-foot">
                      <Key size="sm" onClick={() => void askRemove(selectedLocal)}>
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
                      {selectedLocal.shown} was moved or deleted. Point the hub at where it is now, or take it off the list.
                    </p>
                    <div className="detail-card-foot">
                      <Key size="sm" onClick={() => void move(selectedLocal)}>
                        Find folder…
                      </Key>
                      <Key size="sm" onClick={() => void askRemove(selectedLocal)}>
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
                    <div className="detail-card">
                      <div className="detail-card-head">
                        <b>Location</b>
                        {cli && <code className="hub-cmd">paperboat hub show {shown.name}</code>}
                        {!unusable(selectedLocal) && (
                          <span className="detail-end">
                            <Key
                              size="sm"
                              kind="quiet"
                              icon="folder-opened"
                              busy={revealing}
                              disabled={revealing}
                              onClick={() => void openFolder(shown.path)}
                            >
                              Reveal folder
                            </Key>
                          </span>
                        )}
                      </div>
                      <dl className="facts2">
                        <dt>Folder</dt>
                        <dd title={shown.path}>{shown.shown}</dd>
                        <dt>On disk</dt>
                        <dd>{formatBytes(shown.holds.bytes)}</dd>
                        <dt>History</dt>
                        <dd>
                          {versions ? (
                            `${versions.length} version${versions.length === 1 ? '' : 's'}`
                          ) : (
                            <Spinner size={12} label="reading the history" />
                          )}{' '}
                          · kept {KEEP[shown.keep]}
                        </dd>
                        <dt>Made</dt>
                        <dd>
                          {localDay(shown.created)} by {shown.author || 'unknown'}
                        </dd>
                        <dt title="The layout of the hub's folder">Format</dt>
                        <dd title="The layout of the hub's folder">{shown.schema}</dd>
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
                        <time>{localMinute(v.time)}</time>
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
                                title: `Restore ${only || `all of ${selectedLocal.name}`} as it was ${localMinute(v.time)}?`,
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
                        void askRemove(selectedLocal, 'Paperboat forgets it; the folder and its files stay. Opening it again adds it back.')
                      }
                    />
                  </div>
                )}
              </div>
            </div>
          </Panel>
        )}

        {!selectedLocal && selectedRemote && (
          <Panel
            name={selectedRemote.name}
            showName={false}
            fill
            head={
              <Tabs
                label="Hub"
                value={remoteTab}
                onChange={setTab}
                tabs={[
                  {value: 'overview', label: 'Overview'},
                  ...(hasPeople ? [{value: 'people' as const, label: 'People', count: people?.data?.people.length}] : []),
                ]}
              />
            }
          >
            {(() => {
              const forget = () => void forgetRemoteHub(selectedRemote.url);
              if (goneBy)
                return (
                  <>
                    <HubHead name={selectedRemote.name} />
                    <div className="scroll">
                      <div className="dbody">
                        <div className="detail-card">
                          <div className="pb-people-gone" role="status">
                            <HubGone by={goneBy} />
                          </div>
                          <div className="detail-card-foot">
                            <RemoveFromList onRemove={forget} />
                          </div>
                        </div>
                      </div>
                    </div>
                  </>
                );
              const probe = remoteStatusFor(selectedRemote);
              const host = remoteHostLabel(selectedRemote.url);
              const active = isRemoteActive(selectedRemote);
              const notShared = !active && unshared === selectedRemote.url ? `${here?.label ?? 'This app'} isn't shared on this hub` : '';
              // the hub in use goes by the Launcher's check; what only its overview ran into shows here too
              const trouble =
                remoteTrouble(probe) ??
                (probe.connectivity === 'available' && !remoteOverview && remoteProbes[selectedRemote.url]
                  ? remoteTrouble(remoteProbes[selectedRemote.url]!)
                  : null);
              const troubleCard = trouble && (
                <div className="detail-card remote-trouble">
                  {/* the code is on the words, not on the status itself, where it would be read out as its name */}
                  <p role="status">
                    <span title={trouble.code}>{trouble.words}</span>
                  </p>
                  {trouble.signIn ? (
                    <Key size="sm" onClick={() => void signInRemoteHub(selectedRemote)}>
                      Sign in…
                    </Key>
                  ) : (
                    <Key size="sm" icon="debug-restart" onClick={() => setRev(v => v + 1)}>
                      Try again
                    </Key>
                  )}
                </div>
              );
              return (
                <>
                  <HubHead
                    name={selectedRemote.name}
                    status={remotePill(probe) ?? {state: 'live', label: over && active ? 'active' : 'available'}}
                    facts={notShared ? [notShared] : []}
                  >
                    {people && <HubInvite people={people} />}
                    {active ? (
                      <Key size="sm" onClick={() => void (over ? goThere(selectedRemote.name, {kind: 'none'}) : disconnect())}>
                        Close hub
                      </Key>
                    ) : (
                      <Key
                        size="sm"
                        kind={people?.data && isHost(people.data) ? undefined : 'primary'}
                        disabled={Boolean(notShared)}
                        title={notShared || undefined}
                        onClick={() => void takeRemote(selectedRemote)}
                      >
                        Use this hub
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
                          run: forget,
                        })
                      }
                    >
                      Forget…
                    </Key>
                  </HubHead>
                  <div className="scroll">
                    <div className="dbody">
                      {remoteTab === 'people' && people ? (
                        <>
                          {/* what is wrong with the hub as a whole is said on whichever tab it opened on */}
                          {troubleCard}
                          <HubPeopleTab hub={selectedRemote.name} people={people} />
                        </>
                      ) : (
                        <>
                          <div className="detail-card">
                            <div className="detail-card-head">
                              <b>Location</b>
                            </div>
                            <dl className="facts2">
                              <dt>On</dt>
                              <dd>Server</dd>
                              <dt>Address</dt>
                              <dd title={selectedRemote.url}>{selectedRemote.url}</dd>
                              {remoteOverview && (
                                <>
                                  <dt>On disk</dt>
                                  <dd>{formatBytes(remoteOverview.holds.bytes)}</dd>
                                </>
                              )}
                            </dl>
                          </div>
                          {probe.connectivity === 'connecting' && !remoteOverview && (
                            <div className="empty-state">
                              <Spinner /> connecting to {host}
                            </div>
                          )}
                          {probe.connectivity !== 'connecting' && !trouble && remoteOverview && (
                            <HubOverview counts={remoteOverview.fileTypes} recent={remoteOverview.recent} />
                          )}
                          {troubleCard}
                        </>
                      )}
                    </div>
                  </div>
                </>
              );
            })()}
          </Panel>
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
      {making && (
        <NewHub servers={servers} help={HELP['new-hub']} onMake={(n, on) => void newHub(n, on)} onClose={() => setMaking(false)} />
      )}
      {removing && (
        <RemoveHubDialog
          name={removing.hub.name}
          note={removing.note}
          removal={removing.removal}
          onRemove={() => void removeHub(removing.hub, removing.removal.brought.length > 0)}
          onClose={() => setRemoving(null)}
        />
      )}
      {connectOpen && (
        <ConnectRemoteDialog
          onClose={() => setConnectOpen(false)}
          onConnected={async (url, name, code, displayName) => {
            const saved = (await bridge().hubRemoteSave({url, name})) as RemoteHubConnection;
            if (code.trim()) {
              // a name the server would refuse would read as a wrong code
              const who = displayName.trim().slice(0, 60);
              const body = new URLSearchParams({
                name: /[\p{L}\p{N}]/u.test(who) ? who : 'Launcher',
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
                show({...toast('launcher.msg.remote-open-failed', {app: saved.name, error: signInSays(res.status)})});
              }
            }
            // over an app's window the new hub is only chosen: its view says if it wants a sign-in
            if (!over) {
              await connectRemote(saved);
              if (!code.trim()) {
                // ask the hub being connected: the Launcher's own check holds the one in use until the page has switched
                const health = await remoteFetchFor(saved.id)(`${saved.url}/api/launcher/health`, {credentials: 'include'}).catch(
                  () => null,
                );
                if (health?.status === 401) await signInRemote(saved);
              }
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

  // an invitation's own address asks in the window of a link, and nothing below is asked of it
  const invitation = pageLink(url) !== null;
  const parsed = url.trim() ? parseRemoteHubUrl(url) : null;
  const urlInvalid = Boolean(url.trim()) && !parsed && !invitation;
  const canSubmit = Boolean(parsed || invitation) && !busy;

  const submit = async () => {
    if (!canSubmit) return;
    // closed before the question is there: what this window gives the focus back to would take it from the question
    if (invitation) return void (onClose(), await bridge().invitationFollow(url));
    if (!parsed) return;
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
      type="form"
      help={HELP['connect-remote']}
      title="Connect to remote hub"
      focus="input[name=remote-url]"
      onClose={onClose}
      actions={
        <>
          <Key shortcut="Esc" onClick={onClose}>
            Cancel
          </Key>
          <Key kind="primary" busy={busy} disabled={!canSubmit} onClick={() => void submit()}>
            Connect
          </Key>
        </>
      }
    >
      <p>Paste a shared Paperboat hub URL. Cookies and credentials stay isolated per remote hub.</p>
      <label className={`well${urlInvalid ? ' error' : ''}`}>
        <input
          name="remote-url"
          aria-label="Remote hub URL"
          placeholder="https://hub.example.org/h/my-hub"
          value={url}
          onChange={e => setUrl(e.target.value)}
          onKeyDown={e => e.key === 'Enter' && !composing(e) && canSubmit && void submit()}
        />
      </label>
      {urlInvalid && (
        <p className="field-error" role="alert">
          {needsHttps(url) ? 'An address outside your network needs https.' : 'Use https://host/h/<hubId>.'}
        </p>
      )}
      {!invitation && (
        <>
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
              type="password"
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
        </>
      )}
      {submitErr && (
        <p className="field-error" role="alert">
          {submitErr}
        </p>
      )}
    </Dialog>
  );
}
