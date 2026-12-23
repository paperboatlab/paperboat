// Stations: built-in and example/package stations, plus either machine-user stations (`none`)
// or file-wise custom `.pst` stations inside the active hub (`local` and `remote`).

import {useCallback, useEffect, useRef, useState} from 'react';
import {AskDialog, Dialog, formatBytes, Key, NameTags, Pill, Tag} from '@paperboatlab/ui';
import {quoteWord as q, type Client, type ScopedStation, type StationKind} from '@paperboat/client/browser';
import {useStore} from '@paperboat/client/react';
import type {Act, Show} from './act.ts';
import {reopen} from './Apps.tsx';
import {bridge} from './bridge.ts';
import {HELP, toast} from './docs.ts';
import {useHubScope} from './hubScope.tsx';
import {Failure, RemoteGate} from './RemoteGate.tsx';
import {useReveal} from './reveal.ts';
import {localMinute} from './when.ts';

const home = (p: string) => p.replace(/^\/(home|Users)\/[^/]+/, '~');
const SHORT: Record<string, string> = {cpp: 'c++', python: 'py', julia: 'jl', pst: 'pst'};
const LANG: Record<string, string> = {cpp: 'C++', python: 'Python', julia: 'Julia', pst: 'Simplicial .pst'};

const USER_GROUPS: [StationKind, string][] = [
  ['builtin', 'Built-in'],
  ['custom-pst', 'Installed'],
  ['example', 'Examples'],
  ['package', 'Packages'],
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

  const {sessions, jobs, apps, commands} = useStore(client, s => s);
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
    void scopedClient.listStations(ac.signal).then(
      rows => {
        if (ac.signal.aborted || epochRef.current !== myEpoch || reqIdRef.current !== myReq) return;
        setList(rows);
        setError('');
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
  const session = (x: ScopedStation) => sessions.find(s => s.project === x.path);
  const serving = (x: ScopedStation) => jobs.some(j => j.state === 'running' && j.line === `run ${x.name}`);
  const st = list?.find(x => (x.relPath ?? x.name) === pick || x.name === pick) ?? list?.[0];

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
      const openUrl = `${base}?open=${encodeURIComponent(target.relPath ?? target.path)}`;
      bridge().openWindow(openUrl, `Simplicial · ${target.name}`);
      return;
    }
    const existing = session(target);
    if (existing) {
      await reopen(client, existing, 'Simplicial');
      return;
    }
    const folder = target.kind === 'custom-pst' && scope.kind === 'local' ? scope.hub.path : target.path;
    await reopen(client, {app: 'simplicial', project: folder}, `Simplicial · ${target.name}`);
  }

  const rowKey = (x: ScopedStation) => x.relPath ?? `${x.kind}:${x.name}`;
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

  const renderRow = (x: ScopedStation) => (
    <div
      key={rowKey(x)}
      className="item-row"
      role="option"
      aria-selected={x === st}
      tabIndex={0}
      onClick={() => setPick(x.relPath ?? x.name)}
      onKeyDown={e => e.key === 'Enter' && setPick(x.relPath ?? x.name)}
    >
      <span className="item-mark">{SHORT[x.language] ?? x.language}</span>
      <span className="item-row-name">
        <b>{x.name}</b>
        <small>{x.relPath ?? x.description}</small>
      </span>
      {session(x) || serving(x) ? (
        <span className="app-simplicial">
          <Pill state="live" label="live" />
        </span>
      ) : (
        <span />
      )}
    </div>
  );

  return (
    <div className="main">
      <section className="panel" aria-label="Stations">
        <div className="scroll">
          <div className="item-list" role="listbox" aria-label="Stations">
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
            {hubActive
              ? HUB_GROUPS.map(([kinds, label]) => {
                  const rows = list?.filter(x => kinds.includes(x.kind)) ?? [];
                  return (
                    rows.length > 0 && (
                      <div key={label} role="group" aria-label={label}>
                        <div className="item-group">{label}</div>
                        {rows.map(renderRow)}
                      </div>
                    )
                  );
                })
              : USER_GROUPS.map(([kind, label]) => {
                  const rows = list?.filter(x => x.kind === kind) ?? [];
                  return (
                    rows.length > 0 && (
                      <div key={kind} role="group" aria-label={label}>
                        <div className="item-group">{label}</div>
                        {rows.map(renderRow)}
                      </div>
                    )
                  );
                })}
          </div>
        </div>
      </section>

      <div className="bay">
        {st && (
          <section className="panel" aria-label={st.name}>
            <div className="detail-head">
              <span className="item-mark big">{SHORT[st.language] ?? st.language}</span>
              <div className="detail-head-text">
                {/* what only describes it is on its name, on hover or focus; a running station says so in view */}
                <NameTags
                  name={st.name}
                  className="detail-name"
                  tags={
                    <>
                      <Tag>{LANG[st.language] ?? st.language}</Tag>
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
                  <Key kind="primary" icon="link-external" onClick={() => void openInSimplicial(st)}>
                    Open in Simplicial
                  </Key>
                )}
                {!isRemote && hasStationCli && !isCustomHubPst(st) && !session(st) && (
                  <Key
                    kind={simplicialApp ? undefined : 'primary'}
                    icon="play"
                    busy={serving(st)}
                    disabled={serving(st)}
                    onClick={() => void act(`run ${st.name}`, `Running ${st.name}`)}
                  >
                    {serving(st) ? 'Running' : 'Run'}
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
                  danger: true,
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
      help={HELP['rename-station']}
      title="Rename station"
      onClose={onClose}
      actions={
        <>
          <Key kind="primary" disabled={!valid} onClick={ok}>
            Rename
          </Key>
          <Key shortcut="Esc" onClick={onClose}>
            Cancel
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
          onKeyDown={e => e.key === 'Enter' && ok()}
        />
      </label>
    </Dialog>
  );
}
