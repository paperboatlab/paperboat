// Packages (pb#258): the page in Toolkits' place. Every kind at once, from `paperboat package status` (what you have), the
// indexes (`package search`) and `package doctor`; every key runs a `paperboat package …` line. Tabs: Installed (yours,
// then those that come with your apps), Available, Updates, Waiting, Developer (the `addon` layer and the doctor). A
// change from anywhere comes back as packages.changed and the page reads the status again (the client does). Make a
// package… (paperboat#259, Make.tsx) on the bar; a hub's packages are their own group, From your hubs.

import {useEffect, useMemo, useRef, useState} from 'react';
import {createPortal} from 'react-dom';
import {Dialog, Icon, Key, Spinner, Switch, Tabs, Tag} from '@paperboatlab/ui';
import {
  AddonTable,
  appOf,
  compareVersions,
  DoctorList,
  ExampleRow,
  PackageFacts,
  PackageHead,
  PackageList,
  PackageRow,
  PinnedNote,
  UsedBy,
  kindLabel,
  packageTabs,
  searchPackages,
  updatable,
  type DoctorFinding,
  type PackageItem,
  type PackageTab,
} from '@paperboatlab/ui/packages';
import {
  CliError,
  plural,
  quoteWord as q,
  refusalReason,
  type App,
  type Client,
  type Job,
  type IndexPackage,
  type PackageAddonStatus,
  type PackageStatus,
  type PackageStatusItem,
} from '@paperboat/client/browser';
import {useStore} from '@paperboat/client/react';
import type {Act, Show} from './act.ts';
import {bridge} from './bridge.ts';
import {MakeDialog} from './Make.tsx';
import type {Goto} from '../electron/bridge.ts';
import {availableEmpty, indexFoot, indexInUse, indexSentence, updateFailed, type IndexRow} from './indexes.ts';
import {detailsAction, expectEvent, settle} from './notes.ts';
import {HELP, cliHelp, toast} from './docs.ts';
import {remoteHostLabel, useHubScope} from './hubScope.tsx';
import {Failure, RemoteGate} from './RemoteGate.tsx';

type Item = PackageItem & {status?: PackageStatusItem; entry?: IndexPackage};

const addon = (a: PackageAddonStatus) => ({kind: a.kind, name: a.name, version: a.version, state: a.state, goesTo: a.goes_to});
// a file in the package's kept copy: an image, never run
export const iconUrl = (path?: string | null) => (path ? `file://${path.split('/').map(encodeURIComponent).join('/')}` : undefined);
/** An installed app's own icon, named with its version: an update's new icon shows at once, never the one the page
 *  kept from before (QA of 0.6.0, N8). */
export const appIcon = (a?: Pick<App, 'icon' | 'installed'>) => {
  const url = iconUrl(a?.icon);
  return url && a?.installed ? `${url}?v=${encodeURIComponent(a.installed.version)}` : url;
};
const fromIndex = (p: PackageStatusItem) => (p.source.startsWith('index:') ? p.source.slice(6, p.source.indexOf(' ')) : '');

/** The installed packages as the kit's items, each with the newer version its own index has (none for a pinned one's Update).
 *  An app's package (P9) has its app's icon (`app list`'s), which the kit shows where it has no mark for the app. */
function installedItems(status: PackageStatus | null, index: IndexPackage[], busy: Record<string, string>, apps: App[]): Item[] {
  return (status?.packages ?? []).map(p => {
    const newest = index.find(e => e.name === p.name && e.index === fromIndex(p) && !e.shadowed);
    const app = p.addons.find(a => a.kind === 'app');
    return {
      name: p.name,
      version: p.version,
      description: p.description,
      icon: app ? appIcon(apps.find(a => a.name === app.name)) : iconUrl(p.icon),
      license: p.license,
      status: p,
      addons: p.addons.map(addon),
      examples: p.addons.filter(a => a.kind === 'example').length || undefined,
      update: newest && compareVersions(newest.version, p.version) > 0 ? newest.version : undefined,
      pinnedBy: p.pinned_by ?? null,
      fromHub: p.hub ? {id: p.hub.id, name: p.hub.name} : null,
      step: busy[p.name],
    };
  });
}

export function Packages({
  client,
  show,
  act,
  want,
  onApp,
  onOpenHubs,
}: {
  client: Client;
  show: Show;
  act: Act;
  want?: Goto;
  onApp: (app: string) => void;
  onOpenHubs?: () => void;
}) {
  const {scope, scopeKey, scopeEpoch, connectivity} = useHubScope();
  const isRemote = scope.kind === 'remote';
  const epochRef = useRef(scopeEpoch);
  epochRef.current = scopeEpoch;
  const status = useStore(client, s => s.packages);
  const apps = useStore(client, s => s.apps);
  const error = useStore(client, s => s.errors.packages);
  const [index, setIndex] = useState<IndexPackage[]>([]);
  const [indexes, setIndexes] = useState<IndexRow[]>([]);
  const [reading, setReading] = useState(true); // the indexes are being read: Available says so, not that they have no packages
  const [tab, setTab] = useState<PackageTab>('installed');
  const [pick, setPick] = useState(want?.package ?? '');
  useEffect(() => void (want?.package && (setTab('installed'), setPick(want.package))), [want]);
  const [query, setQuery] = useState('');
  const [busy, setBusy] = useState<Record<string, string>>({});
  const [from, setFrom] = useState(false); // the Install from Git or disk… dialog
  const [making, setMaking] = useState(false); // the Make a package… dialog

  const readIndex = async (signal?: AbortSignal): Promise<IndexRow[]> => {
    if (isRemote) {
      setIndex([]);
      setIndexes([]);
      setReading(false);
      return [];
    }
    const myEpoch = scopeEpoch;
    setReading(true);
    let rows: IndexRow[] = [];
    await Promise.allSettled([
      client.query('package search', {signal}).then(
        j => {
          if (!signal?.aborted && epochRef.current === myEpoch) setIndex(j as IndexPackage[]);
        },
        () => {
          if (!signal?.aborted && epochRef.current === myEpoch) setIndex([]);
        },
      ),
      client.query('index list', {signal}).then(
        j => {
          if (!signal?.aborted && epochRef.current === myEpoch) setIndexes((rows = j as IndexRow[]));
        },
        () => {},
      ),
    ]);
    if (!signal?.aborted && epochRef.current === myEpoch) setReading(false);
    return rows;
  };
  useEffect(() => {
    if (isRemote && connectivity !== 'available') return;
    const ac = new AbortController();
    void client.refresh({packages: true});
    void readIndex(ac.signal);
    return () => ac.abort();
  }, [client, scopeKey, scopeEpoch, isRemote, connectivity]);
  // Available is read again each time it is opened: an index fetched meanwhile, or one that was offline, shows as it is now
  const opened = useRef(false);
  useEffect(() => {
    if (isRemote) return;
    if (tab === 'available' && opened.current) void readIndex();
    opened.current = opened.current || tab === 'available';
  }, [tab, isRemote]);

  const items = useMemo(() => installedItems(status, index, busy, apps), [status, index, busy, apps]);
  const installed = new Set(items.map(p => p.name));
  const available: Item[] = useMemo(
    () =>
      searchPackages(
        index
          .filter(e => !e.shadowed)
          .map(e => ({
            name: e.name,
            version: e.version,
            description: e.description,
            license: e.license,
            entry: e,
            step: busy[e.name],
            addons: (e.addons ?? []).map(a => ({kind: a.kind, name: a.name, goesTo: status?.kinds.find(k => k.kind === a.kind) ?? null})),
          })),
        query,
      ),
    [index, query, status, busy],
  );

  if (isRemote && connectivity !== 'available') {
    return <RemoteGate pageLabel="Packages" onOpenHubs={onOpenHubs} />;
  }

  // a line run for a package: its row shows the step, a toast works until paperboatd's event says how it ended
  const run = async (line: string, title: string, name = '', step = 'checking it fits with what you have…') => {
    if (name) setBusy(b => ({...b, [name]: step}));
    const id = show({...toast('launcher.msg.command-running', {title, line}), state: 'working'});
    expectEvent(id);
    const job = await client.run(line, {text: true});
    if (name) setBusy(({[name]: _, ...b}) => b);
    settle(id, job, show, title);
    return job;
  };

  // Update index: an index another command has is kept as it was, said as a note; one that can't be reached, in the page's words
  const updateIndex = async () => {
    const title = 'Updating the indexes',
      line = 'index update';
    const id = show({...toast('launcher.msg.command-running', {title, line}), state: 'working'});
    const job = await client.run(line, {text: true});
    const rows = await readIndex();
    const why = job.error ?? '';
    if (job.state !== 'failed') show({id, ...toast('launcher.msg.command-done', {title, said: String(job.result ?? '').trim() || 'done'})});
    else if (indexInUse(why)) show({id, ...toast('launcher.msg.index-in-use', {why: refusalReason(why)}), ...cliHelp(job)});
    else
      show({
        id,
        ...toast('launcher.msg.command-failed', {title, error: updateFailed(why, rows)}),
        ...cliHelp(job),
        actions: why ? detailsAction({title, text: why}) : undefined,
      });
  };

  const updates = updatable(items);
  const waiting = status?.waiting ?? [];
  const list: Item[] = tab === 'available' ? available : tab === 'updates' ? updates : items;
  const chosen = list.find(p => p.name === pick) ?? list[0];

  if (!status)
    return (
      <div className="bay">
        <section className="panel page" aria-label="Packages">
          <div className="empty-state">
            {error ? (
              <Failure error={error} />
            ) : (
              <span>
                <Spinner /> reading what is installed
              </span>
            )}
          </div>
        </section>
      </div>
    );

  const toggleInherit = async (next: boolean) => {
    if (scope.kind !== 'local') return;
    await act(`package hub-policy ${q(scope.hub.path)} --inherit-user ${next}`, `${scope.hub.name}: inherit user packages`);
    await client.refresh({packages: true});
  };

  const barKeys = document.getElementById('page-keys');
  return (
    <div className="main packages-page">
      {barKeys &&
        !isRemote &&
        createPortal(
          <>
            <Key icon="add" onClick={() => setFrom(true)}>
              <span className="bar-label">Install from Git or disk…</span>
            </Key>
            <Key icon="package" onClick={() => setMaking(true)}>
              <span className="bar-label">Make a package…</span>
            </Key>
            <Key
              icon="cloud-download"
              disabled={!updates.length}
              onClick={() => void run('package update', `Updating ${plural(updates.length, 'package')}`)}
            >
              <span className="bar-label">Update all ({updates.length})</span>
            </Key>
          </>,
          barKeys,
        )}
      <section className="panel" aria-label="Packages">
        {scope.kind !== 'none' && (
          <div className="pp-hub-bar">
            <span className="pp-hub-bar-label">
              <Icon name="hub" size={14} />
              <b>{scope.hub.name}</b>
              <Tag>{status.inheritUser === false ? 'isolated depot' : 'inherits user'}</Tag>
            </span>
            {scope.kind === 'local' ? (
              <span className="pp-hub-inherit">
                <span>Inherit user packages</span>
                <Switch label="Inherit user packages" checked={status.inheritUser ?? true} onChange={next => void toggleInherit(next)} />
              </span>
            ) : (
              <span className="muted small">read-only · {remoteHostLabel(scope.hub.url)}</span>
            )}
          </div>
        )}
        <Tabs
          label="Packages"
          value={tab}
          onChange={t => (setTab(t), setPick(''))}
          tabs={packageTabs({installed: items, waiting: waiting.length}).map(t => ({
            value: t.id,
            label: t.label,
            count: t.count || undefined,
          }))}
        />
        {tab === 'available' && (
          <div className="pp-find">
            <input
              className="well"
              aria-label="Search packages and examples"
              placeholder="Search packages and examples…"
              autoFocus
              value={query}
              onChange={e => setQuery(e.target.value)}
            />
          </div>
        )}
        <div className="scroll">
          {(tab === 'installed' || tab === 'updates') && (
            <PackageList
              packages={list}
              selected={chosen?.name}
              onSelect={p => setPick(p.name)}
              groups={tab === 'installed'}
              sub={
                scope.kind !== 'none'
                  ? p => `${p.version} · ${p.addons.length} app packages${p.status?.inherited ? ' · inherited from user' : ''}`
                  : undefined
              }
              empty={
                tab === 'installed'
                  ? scope.kind === 'local' && status.inheritUser === false
                    ? 'No packages in this isolated hub yet.'
                    : 'No packages yet: Available lists what the indexes have.'
                  : 'Everything is the newest its index has.'
              }
            />
          )}
          {tab === 'available' && !reading && indexSentence(indexes) && <p className="pp-desc pp-index">{indexSentence(indexes)}</p>}
          {tab === 'available' && (
            <PackageList
              packages={available}
              selected={chosen?.name}
              onSelect={p => setPick(p.name)}
              groups={false}
              absent={p => !installed.has(p.name)}
              sub={p => p.description || `${p.version} · ${p.addons.length} app packages`}
              end={p =>
                installed.has(p.name) ? (
                  <Tag>installed</Tag>
                ) : isRemote ? (
                  <Tag>read-only</Tag>
                ) : p.step ? undefined : (
                  <Key
                    size="sm"
                    kind="primary"
                    onClick={e => (e.stopPropagation(), void run(`package install ${q(p.name)}`, `Installing ${p.name}`, p.name))}
                  >
                    Install
                  </Key>
                )
              }
              empty={isRemote ? 'Index browsing is available for local hubs and this machine.' : availableEmpty(indexes, query, reading)}
            />
          )}
          {tab === 'waiting' && <Waiting waiting={waiting} />}
          {tab === 'developer' && <Developer client={client} status={status} run={run} remote={isRemote} />}
        </div>
        <div className="foot">
          <span>
            {isRemote
              ? 'Remote hub packages (read-only)'
              : reading && !indexes.length
                ? 'reading the indexes…'
                : indexes.map(i => indexFoot(i)).join(' · ') || 'no index'}
          </span>
          {!isRemote && (
            <Key size="sm" icon="cloud-download" onClick={() => void updateIndex()}>
              Update index
            </Key>
          )}
        </div>
      </section>
      <div className="bay">
        {(tab === 'installed' || tab === 'updates' || tab === 'available') && chosen && (
          <Detail
            client={client}
            pkg={chosen}
            installed={installed.has(chosen.name)}
            items={items}
            status={status}
            run={run}
            onApp={onApp}
            remote={isRemote}
          />
        )}
      </div>
      {from && <InstallFrom run={run} onClose={() => setFrom(false)} />}
      {making && (
        <MakeDialog client={client} show={show} onClose={() => setMaking(false)} onShow={n => (setTab('installed'), setPick(n))} />
      )}
    </div>
  );
}

function Detail({
  client,
  pkg,
  installed,
  items,
  status,
  run,
  onApp,
  remote,
}: {
  client: Client;
  pkg: Item;
  installed: boolean;
  items: Item[];
  status: PackageStatus;
  run: (line: string, title: string, name?: string, step?: string) => Promise<Job>;
  onApp: (app: string) => void;
  remote?: boolean;
}) {
  const app = appOf(pkg);
  const p = pkg.status,
    e = pkg.entry;
  // each with the icon of the app it opens in: its own `app` where the entry says it (the example kind, P8), and the
  // app's label from the apps installed
  const apps = useStore(client, s => s.apps);
  const appEntry = app ? apps.find(a => a.name === app) : undefined;
  const examples = ((p?.addons ?? e?.addons ?? []) as {kind: string; name: string; app?: string}[])
    .filter(a => a.kind === 'example')
    .map(x => ({name: x.name, app: x.app ?? '', appLabel: apps.find(a => a.name === x.app)?.label || x.app || 'an app'}));
  const needs = Object.entries(p?.dependencies ?? e?.dependencies ?? {})
    .map(([n, range]) => {
      const have = items.find(x => x.name === n);
      return `${n} ${range}${have ? ` ✓ ${have.version}` : ' (not installed)'}`;
    })
    .join(', ');
  const keys = remote ? (
    <Tag>read-only remote hub</Tag>
  ) : installed ? (
    <>
      {app && (
        <Key icon="arrow-right" onClick={() => onApp(app)}>
          Open on the Apps page
        </Key>
      )}
      {pkg.update && (
        <Key
          kind="primary"
          icon="cloud-download"
          onClick={() => void run(`package update ${q(pkg.name)}`, `Updating ${pkg.name} to ${pkg.update}`, pkg.name)}
        >
          Update to {pkg.update}
        </Key>
      )}
      <Key
        disabled={Boolean(p?.inherited)}
        title={p?.inherited ? 'Inherited from user scope — turn off Inherit user packages or disconnect to remove' : undefined}
        onClick={() => void run(`package remove ${q(pkg.name)}`, `Removing ${pkg.name}`, pkg.name, 'removing…')}
      >
        Remove
      </Key>
    </>
  ) : (
    <Key
      kind="primary"
      icon="cloud-download"
      onClick={() => void run(`package install ${q(pkg.name)}`, `Installing ${pkg.name}`, pkg.name)}
    >
      Install
    </Key>
  );
  return (
    <section className="panel" aria-label={pkg.name}>
      <PackageHead
        pkg={pkg}
        absent={!installed}
        actions={
          pkg.step ? (
            <span className="pp-end step">
              <Spinner size={12} /> {pkg.step}
            </span>
          ) : (
            keys
          )
        }
        tags={
          <>
            {/* M1: an app's package names its app and where it came from, as its card does (QA of 0.6.0, N9); the
                kit's head has its license */}
            {p?.inherited && <Tag>inherited from user</Tag>}
            {app && <Tag>App · {appEntry?.label || app}</Tag>}
            {p?.hub ? (
              <Tag>unverified</Tag>
            ) : appEntry?.source === 'index' && appEntry.index ? (
              <Tag>
                <Icon name="shield" />
                {appEntry.index} · {appEntry.signed ? 'signed' : 'unsigned'}
              </Tag>
            ) : p && !p.source.startsWith('index:') ? (
              <Tag>
                <Icon name="warning" />
                from {p.source.endsWith('.pbpkg') ? 'a file' : p.source.startsWith('/') ? 'a folder' : 'git'} · unverified
              </Tag>
            ) : (
              (p?.publisher || e?.publisher) && (
                <Tag>
                  {p?.publisher || e?.publisher}
                  {e?.signed ? ' · signed' : ''}
                </Tag>
              )
            )}
          </>
        }
      />
      <div className="scroll">
        <div className="dbody">
          {pkg.description && <p className="pp-desc">{pkg.description}</p>}
          {pkg.pinnedBy && (
            <div className="detail-card">
              <PinnedNote pkg={{...pkg, pinnedBy: pkg.pinnedBy}} />
            </div>
          )}
          <div className="detail-card">
            <div className="detail-card-head">
              <b>App packages</b>
              <span className="count">{pkg.addons.length}</span>
            </div>
            <AddonTable addons={pkg.addons} third={installed ? 'Version' : ''} value={installed ? undefined : () => ''} />
          </div>
          {examples.length > 0 && (
            <div className="detail-card">
              <div className="detail-card-head">
                <b>Examples</b>
                <span className="detail-end">
                  <Tag>{installed ? 'open read-only' : 'not installed yet'}</Tag>
                </span>
              </div>
              {examples.map(x => (
                <ExampleRow
                  key={x.name}
                  example={x}
                  actions={
                    installed ? (
                      <Key size="sm" onClick={() => void run(`example open ${q(x.name)}`, `Opening ${x.name}`)}>
                        Open
                      </Key>
                    ) : (
                      <Key
                        size="sm"
                        onClick={() =>
                          void run(`package install ${q(pkg.name)}`, `Installing ${pkg.name}`, pkg.name).then(
                            j => void (j.state === 'done' && run(`example open ${q(x.name)}`, `Opening ${x.name}`)),
                          )
                        }
                      >
                        Install and open
                      </Key>
                    )
                  }
                />
              ))}
            </div>
          )}
          <div className="detail-card">
            <div className="detail-card-head">
              <b>Package</b>
            </div>
            <PackageFacts
              rows={[
                [
                  'Pinned by',
                  pkg.pinnedBy &&
                    `${pkg.pinnedBy.label}${pkg.pinnedBy.version ? ` ${pkg.pinnedBy.version}` : ''} · ${pkg.name} = ${pkg.version}`,
                ],
                ['Needs', needs],
                // a hub's: its folder in the hub, which nobody checked (unverified)
                [
                  'Source',
                  p?.hub
                    ? `hub:${p.hub.name} ${p.source.startsWith(`${p.hub.path}/`) ? p.source.slice(p.hub.path.length + 1) : p.source}`
                    : (p?.source ?? (e && `index:${e.index} ${e.name}@${e.version}`)),
                ],
                [
                  'Installed',
                  p?.installed &&
                    `${p.installed.slice(0, 10)}${pkg.pinnedBy ? `, with ${pkg.pinnedBy.label}` : p?.hub ? ', when the hub opened' : ''}`,
                ],
                ['Used by', p?.used_by?.length ? <UsedBy apps={p.used_by} /> : undefined],
                [
                  'Kinds',
                  !installed &&
                    [...new Set(pkg.addons.map(a => a.kind))]
                      .filter(k => !status.kinds.some(x => x.kind === k))
                      .map(k => `${k} waits for an app or runtime that takes it`)
                      .join(' · '),
                ],
              ]}
            />
          </div>
        </div>
      </div>
    </section>
  );
}

function Waiting({waiting}: {waiting: PackageAddonStatus[]}) {
  if (!waiting.length) return <p className="pp-empty">Nothing is waiting: every app package went where its kind goes.</p>;
  return (
    <div className="pp-list" role="listbox" aria-label="Waiting">
      {waiting.map(a => (
        <PackageRow
          key={`${a.kind}/${a.name}`}
          pkg={{name: a.owners[0] ?? a.name, version: '', addons: [addon(a)]}}
          sub={`${kindLabel(a.kind)} ${a.name} waits for an app or runtime that takes ${a.kind}`}
          end={<span className="pp-end">waiting</span>}
        />
      ))}
    </div>
  );
}

// The `addon` layer: loose add-ons (each with remove), the kinds and who takes each, and package doctor, run when this
// tab opens and repaired only on Repair.
function Developer({
  client,
  status,
  run,
  remote,
}: {
  client: Client;
  status: PackageStatus;
  run: (line: string, title: string) => Promise<unknown>;
  remote?: boolean;
}) {
  const {scopeKey, scopeEpoch} = useHubScope();
  const epochRef = useRef(scopeEpoch);
  epochRef.current = scopeEpoch;
  const [doctor, setDoctor] = useState<{problems: DoctorFinding[]; fixed: string[]} | null>(null);
  const check = () => {
    if (remote) {
      setDoctor({problems: [], fixed: []});
      return;
    }
    const myEpoch = scopeEpoch;
    const ac = new AbortController();
    setDoctor(null);
    void client.query('package doctor', {signal: ac.signal}).then(
      j => {
        if (!ac.signal.aborted && epochRef.current === myEpoch) setDoctor(j as typeof doctor);
      },
      e => {
        if (ac.signal.aborted || epochRef.current !== myEpoch) return;
        setDoctor(
          e instanceof CliError && Array.isArray(e.extra.problems)
            ? (e.extra as {problems: DoctorFinding[]; fixed: string[]})
            : {problems: [{what: (e as Error).message, fix: ''}], fixed: []},
        );
      },
    );
    return () => ac.abort();
  };
  useEffect(() => check(), [client, scopeKey, scopeEpoch, remote]);
  return (
    <div className="dbody">
      <div className="detail-card">
        <div className="detail-card-head">
          <b>Doctor</b>
          {!remote && (
            <span className="detail-end">
              <Key size="sm" onClick={() => void check()}>
                Check again
              </Key>
              <Key
                size="sm"
                kind="primary"
                disabled={!doctor?.problems.length}
                onClick={() => void run('package doctor --fix', 'Repairing').then(() => check())}
              >
                Repair
              </Key>
            </span>
          )}
        </div>
        {remote ? (
          <p className="pp-empty">Doctor runs locally on the server.</p>
        ) : (
          <DoctorList findings={doctor?.problems ?? []} fixed={doctor?.fixed} checking={!doctor} />
        )}
      </div>
      <div className="detail-card">
        <div className="detail-card-head">
          <b>Loose app packages</b>
          <span className="label">paperboat addon</span>
        </div>
        {status.loose.length ? (
          status.loose.map(a => (
            <div className="pp-example" key={`${a.kind}/${a.name}`}>
              <span />
              <span>
                <b>{a.name}</b>
                <small>
                  {a.kind} · {a.source}
                  {a.version ? ` · ${a.version}` : ''}
                  {a.inherited ? ' · inherited from user' : ''}
                </small>
              </span>
              {!remote && (
                <Key
                  size="sm"
                  disabled={Boolean(a.inherited)}
                  onClick={() => void run(`addon remove ${q(a.kind)} ${q(a.name)}`, `Removing ${a.name}`)}
                >
                  Remove
                </Key>
              )}
            </div>
          ))
        ) : (
          <p className="pp-empty">None: every app package came with a package.</p>
        )}
      </div>
      <div className="detail-card">
        <div className="detail-card-head">
          <b>Kinds</b>
          <span className="count">{status.kinds.length}</span>
        </div>
        {status.kinds.map(k => (
          <div className="pp-example" key={`${k.kind}/${k.by}`}>
            <span />
            <span>
              <b>{k.kind}</b>
              <small>
                {k.label} · {k.by}
              </small>
            </span>
            <span />
          </div>
        ))}
      </div>
    </div>
  );
}

function InstallFrom({run, onClose}: {run: (line: string, title: string) => Promise<unknown>; onClose: () => void}) {
  const [from, setFrom] = useState('');
  const go = () => (onClose(), void run(`package install --from ${q(from.trim())}`, `Installing from ${from.trim()}`));
  return (
    <Dialog
      help={HELP['install-from']}
      title="Install from Git or disk"
      onClose={onClose}
      actions={
        <>
          <Key kind="primary" disabled={!from.trim()} onClick={go}>
            Install
          </Key>
          <Key onClick={onClose}>Cancel</Key>
        </>
      }
    >
      <p className="pp-desc">
        A package's folder, a <code>.pbpkg</code> file or a Git URL (<code>https://…/x.git@v1.0.0</code>).
      </p>
      <div className="pp-from">
        <input
          className="well"
          aria-label="Folder, file or Git URL"
          autoFocus
          value={from}
          onChange={e => setFrom(e.target.value)}
          onKeyDown={e => e.key === 'Enter' && from.trim() && go()}
        />
        <Key
          onClick={() =>
            void bridge()
              .pickFolder('A package folder')
              .then(d => d && setFrom(d))
          }
        >
          Choose a folder…
        </Key>
      </div>
    </Dialog>
  );
}
