// Stations: built-in and example/package stations, plus either machine-user stations (`none`)
// or file-wise custom `.pst` stations inside the active hub (`local` and `remote`).

import {Fragment, useCallback, useEffect, useRef, useState} from 'react';
import {composing, AskDialog, Dialog, formatBytes, ItemList, Key, NameTags, Pill, Tag} from '@paperboatlab/ui';
import {quoteWord as q, type Client, type ScopedStation, type StationKind} from '@paperboat/client/browser';
import {useStore} from '@paperboat/client/react';
import {stopRun, type Act, type Show} from './act.ts';
import {home, reopen} from './Apps.tsx';
import {bridge, isBrowser} from './bridge.ts';
import {HELP, toast} from './docs.ts';
import {useHubScope} from './hubScope.tsx';
import {stationLanguage} from './languages.ts';
import {Failure, RemoteGate} from './RemoteGate.tsx';
import {Running} from './Running.tsx';
import {useReveal} from './reveal.ts';
import {stationQuery} from './stationLink.ts';
import {localMinute} from './when.ts';

const USER_GROUPS: [StationKind[], string][] = [
  [['builtin'], 'Built-in'],
  [['custom-pst'], 'Installed'],
  [['example'], 'Examples'],
  [['package'], 'Packages'],
];

const HUB_GROUPS: [StationKind[], string][] = [
  [['builtin'], 'Built-in'],
  [['example', 'package'], 'Examples & packages'],
  [['custom-pst'], 'In this hub'],
];

export function Stations({client, act, show, onOpenHubs}: {client: Client; act: Act; show: Show; onOpenHubs?: () => void}) {
  const {scope, scopeKey, scopeEpoch, scopedClient, connectivity} = useHubScope();
  const isRemote = scope.kind === 'remote';
  const hubActive = scope.kind !== 'none';
  const epochRef = useRef(scopeEpoch);
  epochRef.current = scopeEpoch;
  const reqIdRef = useRef(0);

  const {sessions, jobs, apps, commands, runtimes} = useStore(client, s => s);
  const hasStationCli = commands.some(c => c.group === 'Stations');
  const simplicialApp = apps.find(a => a.name === 'simplicial' && a.installed);

  const [list, setList] = useState<ScopedStation[] | null>(null);
  const [error, setError] = useState('');
  const [pick, setPick] = useState('');
  const [ask, setAsk] = useState<'rename' | 'uninstall' | null>(null);
  const [revealing, reveal] = useReveal();
  const openFolder = (path: string) =>
    reveal(
      () => bridge().revealFolder(path),
      why => show({...toast('launcher.msg.open-folder-failed', {error: why})}),
    );

  const load = useCallback(() => {
    if (isRemote && connectivity !== 'available') return;
    const myEpoch = scopeEpoch;
    const myReq = ++reqIdRef.current;
    const ac = new AbortController();
    let missing = ''; // what a remote hub's server didn't answer with: said above what it did
    void scopedClient
      .listStations(ac.signal, words => (missing = words))
      .then(
        rows => {
          if (ac.signal.aborted || epochRef.current !== myEpoch || reqIdRef.current !== myReq) return;
          setList(rows);
          setError(missing);
        },
        err => {
          if (ac.signal.aborted || epochRef.current !== myEpoch || reqIdRef.current !== myReq) return;
          setError(err instanceof Error ? err.message : 'failed');
        },
      );
    return () => ac.abort();
  }, [scopedClient, scopeKey, scopeEpoch, isRemote, connectivity]);

  useEffect(() => load(), [load]);

  if (isRemote && connectivity !== 'available') {
    return <RemoteGate pageLabel="Stations" onOpenHubs={onOpenHubs} />;
  }

  const run = (line: string, title: string) => act(line, title).then(j => (load(), j));
  const session = (x: ScopedStation) => sessions.find(s => !s.run && s.project === x.path);
  // its Run key's job, or a session of one this Launcher didn't start
  const serving = (x: ScopedStation) =>
    jobs.some(j => j.state === 'running' && j.line === `run ${x.name}`) || sessions.some(s => s.run === x.name);
  const rowKey = (x: ScopedStation) => x.relPath ?? `${x.kind}:${x.name}`;
  const st = list?.find(x => rowKey(x) === pick) ?? list?.[0];

  async function pack(x: ScopedStation) {
    const folder = await bridge().pickFolder(`Where to write ${x.name}.pst`);
    if (folder) void act(`pack ${x.name} --out ${q(`${folder}/${x.name}.pst`)}`, `Packing ${x.name}`);
  }

  async function renameHubPst(target: ScopedStation, nextInput: string) {
    if (scope.kind !== 'local' || !target.relPath) return;
    const clean = nextInput.trim().replace(/\\/g, '/').replace(/^\/+/, '');
    const nextRel = clean.toLowerCase().endsWith('.pst') ? clean : `${clean}.pst`;
    try {
      const renamed = (await bridge().hubStationRename(scope.hub.path, target.relPath, nextRel)) as {name: string; relPath: string};
      show({...toast('launcher.msg.station-renamed', {station: renamed.name, path: renamed.relPath})});
      setPick(renamed.relPath);
      load();
    } catch (e) {
      show({
        ...toast('launcher.msg.station-file-failed', {
          action: `Rename ${target.relPath}`,
          error: e instanceof Error ? e.message : String(e),
        }),
      });
    }
  }

  async function deleteHubPst(target: ScopedStation) {
    if (scope.kind !== 'local' || !target.relPath) return;
    try {
      await bridge().hubStationDelete(scope.hub.path, target.relPath);
      show({...toast('launcher.msg.station-deleted', {station: target.name, path: target.relPath})});
      setPick('');
      load();
    } catch (e) {
      show({
        ...toast('launcher.msg.station-file-failed', {
          action: `Move ${target.relPath} to the trash`,
          error: e instanceof Error ? e.message : String(e),
        }),
      });
    }
  }

  async function openInSimplicial(target: ScopedStation) {
    if (isRemote) {
      if (!simplicialApp?.launchUrl) {
        show({
          ...toast('launcher.msg.remote-open-failed', {
            app: 'Simplicial',
            error: 'Simplicial is not mounted on this remote hub',
          }),
        });
        return;
      }
      const base = new URL(simplicialApp.launchUrl, new URL(scope.hub.url).origin).href;
      bridge().openWindow(base + (stationQuery(target) ?? ''), `Simplicial · ${target.name}`);
      return;
    }
    const existing = session(target);
    if (existing) {
      await reopen(client, existing, 'Simplicial', show);
      return;
    }
    const folder = target.kind === 'custom-pst' && scope.kind === 'local' ? scope.hub.path : target.path;
    await reopen(client, {app: 'simplicial', project: folder}, `Simplicial · ${target.name}`, show);
  }

  const isCustomHubPst = (x: ScopedStation) => hubActive && x.kind === 'custom-pst';
  const kindOf = (x: ScopedStation) =>
    x.kind === 'builtin'
      ? 'Built-in'
      : x.kind === 'example'
        ? 'Example'
        : x.kind === 'package'
          ? x.package
            ? `Package · ${x.package}`
            : 'Package'
          : hubActive
            ? '' // a hub's own: its group says so
            : 'Installed';

  return (
    <div className="main">
      <section className="panel" aria-label="Stations">
        <div className="scroll">
          <div className="item-list">
            {error && (
              <p className="empty-note">
                <Failure error={error} />
              </p>
            )}
            {list?.length === 0 && !error && (
              <p className="empty-note">
                {simplicialApp ? 'No stations yet.' : 'No stations yet. Install Simplicial to get its stations.'}
              </p>
            )}
            {(hubActive ? HUB_GROUPS : USER_GROUPS).map(([kinds, label]) => {
              const rows = list?.filter(x => kinds.includes(x.kind)) ?? [];
              return (
                rows.length > 0 && (
                  <Fragment key={label}>
                    <div className="item-group">{label}</div>
                    <ItemList
                      label={label}
                      flush
                      single
                      chosen={st && rows.includes(st) ? [rowKey(st)] : []}
                      onChoose={(_, id) => setPick(id)}
                      items={rows.map(x => ({
                        id: rowKey(x),
                        mark: <>{stationLanguage(x.language).mark}</>, // a node: of a text the list shows two letters, and c++ has three
                        name: x.name,
                        sub: x.relPath ?? x.description,
                        end: (session(x) || serving(x)) && (
                          <span className="app-simplicial">
                            <Pill state="live" label="live" />
                          </span>
                        ),
                      }))}
                    />
                  </Fragment>
                )
              );
            })}
          </div>
        </div>
      </section>

      <div className="bay">
        {/* what runs on this computer: a browser and a remote hub have none of it to stop */}
        {!isRemote && !isBrowser() && <Running client={client} act={act} apps={apps} />}
        {st && (
          <section className="panel" aria-label={st.name}>
            <div className="detail-head">
              <span className="item-mark big">{stationLanguage(st.language).mark}</span>
              <div className="detail-head-text">
                {/* what only describes it is on its name, on hover or focus; a running station says so in view */}
                <NameTags
                  name={st.name}
                  className="detail-name"
                  tags={
                    <>
                      <Tag>{stationLanguage(st.language, runtimes?.runtimes).name}</Tag>
                      {kindOf(st) && <Tag>{kindOf(st)}</Tag>}
                    </>
                  }
                  keep={
                    (session(st) || serving(st)) && (
                      <span className="app-simplicial">
                        <Pill state="live" label="running" />
                      </span>
                    )
                  }
                />
              </div>
              <span className="detail-end">
                {!isRemote && hasStationCli && !isCustomHubPst(st) && (
                  <>
                    <Key onClick={() => void act(`check ${st.name}`, `Checking ${st.name}`)}>Check</Key>
                    {st.language === 'cpp' && <Key onClick={() => void act(`build ${st.name}`, `Building ${st.name}`)}>Build</Key>}
                    <Key icon="file-zip" onClick={() => void pack(st)}>
                      Pack…
                    </Key>
                  </>
                )}
                {isCustomHubPst(st) && scope.kind === 'local' && (
                  <>
                    <Key icon="rename" onClick={() => setAsk('rename')}>
                      Rename…
                    </Key>
                    <Key kind="danger" icon="trash" onClick={() => setAsk('uninstall')}>
                      Move to trash…
                    </Key>
                  </>
                )}
                {(simplicialApp || session(st)) && (
                  <Key
                    kind="primary"
                    icon="link-external"
                    disabled={isRemote && stationQuery(st) === undefined}
                    title={
                      isRemote && stationQuery(st) === undefined
                        ? 'From here only the hub’s own stations open. Open this one on the computer that has the hub.'
                        : undefined
                    }
                    onClick={() => void openInSimplicial(st)}
                  >
                    Open in Simplicial
                  </Key>
                )}
                {!isRemote && hasStationCli && !isCustomHubPst(st) && !session(st) && (
                  <Key
                    kind={simplicialApp ? undefined : 'primary'}
                    icon={serving(st) ? 'debug-stop' : 'play'}
                    onClick={() => void (serving(st) ? stopRun(client, st.name) : act(`run ${st.name}`, `Running ${st.name}`))}
                  >
                    {serving(st) ? 'Stop' : 'Run'}
                  </Key>
                )}
              </span>
            </div>

            <div className="scroll">
              <div className="dbody">
                {/* a hub's station file says nothing about itself that its name and its path don't */}
                {!isCustomHubPst(st) && (
                  <div className="detail-card">
                    <div className="detail-card-head">
                      <b>About</b>
                    </div>
                    <p className="pad">{st.description || 'Station project.'}</p>
                  </div>
                )}
                {/* a remote hub's built-in and package stations have no folder or file to name */}
                {(!isRemote || isCustomHubPst(st)) && (
                  <div className="detail-card">
                    <div className="detail-card-head">
                      <b>Location</b>
                      {!isRemote && st.path && (
                        <span className="detail-end">
                          <Key
                            size="sm"
                            kind="quiet"
                            icon="folder-opened"
                            busy={revealing}
                            disabled={revealing}
                            onClick={() => void openFolder(st.path)}
                          >
                            Reveal folder
                          </Key>
                        </span>
                      )}
                    </div>
                    <dl className="facts2">
                      <dt>{isCustomHubPst(st) ? 'File' : 'Folder'}</dt>
                      <dd title={st.path}>{isRemote ? st.path : home(st.path)}</dd>
                      {!isRemote && st.port !== undefined && (
                        <>
                          <dt>Address</dt>
                          <dd>ws://127.0.0.1:{st.port}</dd>
                        </>
                      )}
                      {st.size !== undefined && (
                        <>
                          <dt>Size</dt>
                          <dd>{formatBytes(st.size)}</dd>
                        </>
                      )}
                      {st.modifiedAt && (
                        <>
                          <dt>Modified</dt>
                          <dd>{localMinute(st.modifiedAt)}</dd>
                        </>
                      )}
                    </dl>
                    {!hubActive && st.kind === 'custom-pst' && (
                      <div className="detail-card-foot">
                        <span className="grow">installed in your stations folder</span>
                        <Key size="sm" kind="danger" onClick={() => setAsk('uninstall')}>
                          Uninstall…
                        </Key>
                      </div>
                    )}
                    {isRemote && isCustomHubPst(st) && (
                      <div className="detail-card-foot">Custom .pst stations are read-only on a remote hub.</div>
                    )}
                  </div>
                )}
              </div>
            </div>
          </section>
        )}
      </div>

      {ask === 'rename' && scope.kind === 'local' && st && isCustomHubPst(st) && (
        <RenameHubStation
          current={st.relPath ?? `${st.name}.pst`}
          onClose={() => setAsk(null)}
          onRename={next => void renameHubPst(st, next)}
        />
      )}
      {ask === 'uninstall' && st && (
        <AskDialog
          onClose={() => setAsk(null)}
          ask={
            isCustomHubPst(st)
              ? {
                  help: HELP['uninstall-station'],
                  title: `Move ${st.relPath ?? st.name} to the trash?`,
                  note: `It goes to the trash of ${scope.kind === 'local' ? scope.hub.name : 'this hub'}: Malachite can restore it.`,
                  ok: 'Move to trash',
                  run: () => void deleteHubPst(st),
                }
              : {
                  help: HELP['uninstall-station'],
                  title: `Uninstall ${st.name}?`,
                  note: `Its folder ${home(st.path)} is removed from your stations.`,
                  ok: 'Uninstall',
                  danger: true,
                  run: () => void run(`station uninstall ${st.name}`, `Removing ${st.name}`),
                }
          }
        />
      )}
    </div>
  );
}

function RenameHubStation({current, onClose, onRename}: {current: string; onClose: () => void; onRename: (nextPath: string) => void}) {
  const [path, setPath] = useState(current);
  const valid = path.trim() && path.trim() !== current && !path.trim().endsWith('/');
  const ok = () => valid && (onClose(), onRename(path.trim()));
  return (
    <Dialog
      type="form"
      help={HELP['rename-station']}
      title="Rename station"
      onClose={onClose}
      actions={
        <>
          <Key shortcut="Esc" onClick={onClose}>
            Cancel
          </Key>
          <Key kind="primary" disabled={!valid} onClick={ok}>
            Rename
          </Key>
        </>
      }
    >
      <p>Rename or move this .pst station file inside the hub.</p>
      <label className="well">
        <input
          autoFocus
          aria-label="New station path"
          value={path}
          onChange={e => setPath(e.target.value)}
          onKeyDown={e => e.key === 'Enter' && !composing(e) && ok()}
        />
      </label>
    </Dialog>
  );
}
