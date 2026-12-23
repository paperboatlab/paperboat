// Stations: built-in and example/package stations, plus either machine-user stations (`none`)
// or file-wise custom `.pst` stations inside the active hub (`local` and `remote`).

import {useCallback, useEffect, useRef, useState} from 'react';
import {AskDialog, Dialog, formatBytes, Icon, Key, Pill, Segmented, Tag} from '@paperboatlab/ui';
import {plural, quoteWord as q, type Client, type ScopedStation, type StationKind} from '@paperboat/client/browser';
import {useStore} from '@paperboat/client/react';
import type {Act, Show} from './act.ts';
import {reopen} from './Apps.tsx';
import {bridge} from './bridge.ts';
import {HELP, toast} from './docs.ts';
import {remoteHostLabel, useHubScope} from './hubScope.tsx';
import {Failure, RemoteGate} from './RemoteGate.tsx';
import {useReveal} from './reveal.ts';
import {localMinute} from './when.ts';

type Lang = 'cpp' | 'python' | 'julia';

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
  [['custom-pst'], 'Hub stations (.pst)'],
];

export function Stations({client, act, show, onOpenHubs}: {client: Client; act: Act; show: Show; onOpenHubs?: () => void}) {
  const {scope, scopeKey, scopeEpoch, scopedClient, connectivity, localHubMissing} = useHubScope();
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
  const [ask, setAsk] = useState<'new' | 'rename' | 'uninstall' | null>(null);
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

  async function createMachineStation(name: string, lang: Lang) {
    const folder = await bridge().pickFolder(`Where to make ${name}`);
    if (!folder) return;
    const dir = `${folder}/${name}`;
    const j = await run(`new ${q(name)} --${lang} --dir ${q(dir)}`, `Making ${name}`);
    if (j.state === 'done') void openFolder(dir);
  }

  async function createHubPst(relInput: string) {
    if (scope.kind !== 'local') return;
    const clean = relInput.trim().replace(/\\/g, '/').replace(/^\/+/, '');
    const relPath = clean.toLowerCase().endsWith('.pst') ? clean : `${clean}.pst`;
    try {
      const created = (await bridge().hubStationCreate(scope.hub.path, relPath, '')) as {name: string; relPath: string};
      show({...toast('launcher.msg.station-created', {station: created.name, path: created.relPath})});
      setPick(created.relPath);
      load();
    } catch (e) {
      show({
        ...toast('launcher.msg.station-file-failed', {action: `Create ${relPath}`, error: e instanceof Error ? e.message : String(e)}),
      });
    }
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
          action: `Delete ${target.relPath}`,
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
        <div className="phead">
          {scope.kind !== 'none' && (
            <Tag title={scope.hub.name}>
              <Icon name="hub" />
              <span>
                {scope.hub.name} · {scope.kind === 'local' ? 'local' : remoteHostLabel(scope.hub.url)}
              </span>
            </Tag>
          )}
          <span className="count">{list ? plural(list.length, 'station') : ''}</span>
        </div>
        <div className="list-keys">
          <Key
            size="sm"
            icon="add"
            disabled={isRemote || (scope.kind === 'local' && localHubMissing)}
            title={
              isRemote
                ? 'Custom .pst stations are read-only on a remote hub'
                : scope.kind === 'local' && localHubMissing
                  ? 'Hub folder not found'
                  : undefined
            }
            onClick={() => setAsk('new')}
          >
            New station…
          </Key>
        </div>
        <div className="scroll">
          <div className="item-list" role="listbox" aria-label="Stations">
            {error && (
              <p className="empty-note">
                <Failure error={error} />
              </p>
            )}
            {list?.length === 0 && !error && (
              <p className="empty-note">
                {hubActive ? 'No stations found. Create a custom .pst station in this hub or install Simplicial.' : 'No stations yet.'}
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
                <div className="detail-name">{st.name}</div>
                <div className="detail-tags">
                  <Tag>{LANG[st.language] ?? st.language}</Tag>
                  <Tag>
                    {st.kind === 'builtin'
                      ? 'Built-in'
                      : st.kind === 'example'
                        ? 'Example'
                        : st.kind === 'package'
                          ? st.package
                            ? `Package · ${st.package}`
                            : 'Package'
                          : hubActive
                            ? 'Hub .pst'
                            : 'Installed'}
                  </Tag>
                  {!isRemote && st.port !== undefined && <Tag>ws://127.0.0.1:{st.port}</Tag>}
                  {(session(st) || serving(st)) && (
                    <span className="app-simplicial">
                      <Pill state="live" label="running" />
                    </span>
                  )}
                </div>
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
                    <Key size="sm" icon="rename" onClick={() => setAsk('rename')}>
                      Rename…
                    </Key>
                    <Key size="sm" kind="danger" icon="trash" onClick={() => setAsk('uninstall')}>
                      Delete…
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
                <div className="detail-card">
                  <div className="detail-card-head">
                    <b>About</b>
                  </div>
                  <p className="pad">
                    {st.kind === 'custom-pst' && hubActive
                      ? `Custom Simplicial station file (${st.relPath ?? st.path}) inside ${scope.hub.name}.`
                      : st.description || 'Station project.'}
                  </p>
                </div>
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

      {ask === 'new' && scope.kind === 'none' && (
        <NewStation onClose={() => setAsk(null)} onCreate={(n, l) => void createMachineStation(n, l)} />
      )}
      {ask === 'new' && scope.kind === 'local' && <NewHubStation onClose={() => setAsk(null)} onCreate={rel => void createHubPst(rel)} />}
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
                  title: `Delete ${st.relPath ?? st.name}?`,
                  note: `Removes ${st.relPath ?? st.name} from ${scope.kind === 'local' ? scope.hub.name : 'this hub'}.`,
                  ok: 'Delete',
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

function NewStation({onClose, onCreate}: {onClose: () => void; onCreate: (name: string, lang: Lang) => void}) {
  const [name, setName] = useState('');
  const [lang, setLang] = useState<Lang>('cpp');
  const ok = () => name.trim() && (onClose(), onCreate(name.trim(), lang));
  return (
    <Dialog
      help={HELP['new-station']}
      title="New station"
      onClose={onClose}
      actions={
        <>
          <Key kind="primary" disabled={!name.trim()} onClick={ok}>
            Create…
          </Key>
          <Key shortcut="Esc" onClick={onClose}>
            Cancel
          </Key>
        </>
      }
    >
      <p>A station that passes check, in a folder you pick next.</p>
      <label className="well">
        <input
          autoFocus
          aria-label="Name"
          placeholder="my-station"
          value={name}
          onChange={e => setName(e.target.value)}
          onKeyDown={e => e.key === 'Enter' && ok()}
        />
      </label>
      <Segmented
        label="Language"
        value={lang}
        onChange={setLang}
        options={[
          {value: 'cpp', label: 'C++'},
          {value: 'python', label: 'Python'},
          {value: 'julia', label: 'Julia'},
        ]}
      />
    </Dialog>
  );
}

function NewHubStation({onClose, onCreate}: {onClose: () => void; onCreate: (relPath: string) => void}) {
  const [path, setPath] = useState('stations/');
  const valid = path.trim() && !path.trim().endsWith('/');
  const ok = () => valid && (onClose(), onCreate(path.trim()));
  return (
    <Dialog
      help={HELP['new-station']}
      title="New hub station (.pst)"
      onClose={onClose}
      actions={
        <>
          <Key kind="primary" disabled={!valid} onClick={ok}>
            Create
          </Key>
          <Key shortcut="Esc" onClick={onClose}>
            Cancel
          </Key>
        </>
      }
    >
      <p>Creates a custom .pst station file inside the active hub.</p>
      <label className="well">
        <input
          autoFocus
          aria-label="Station path"
          placeholder="stations/pump.pst"
          value={path}
          onChange={e => setPath(e.target.value)}
          onKeyDown={e => e.key === 'Enter' && ok()}
        />
      </label>
    </Dialog>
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
