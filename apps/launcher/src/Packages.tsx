// Packages (pb#258): the page in Toolkits' place. Every kind at once, from `paperboat package status` (what you have), the
// indexes (`package search`) and `package doctor`; every key runs a `paperboat package …` line. Tabs: Installed (yours,
// then those that come with your apps), Available, Updates, Waiting (only when something does), Developer (the `addon`
// layer and the doctor). A change from anywhere comes back as packages.changed and the page reads the status again (the
// client does). Install from… and Make a package… (paperboat#259, Make.tsx) are on the + at the end of the tabs; a
// hub's packages are their own group, From your hubs.

import {useEffect, useMemo, useRef, useState} from 'react';
import {composing, Dialog, FindField, Icon, Key, MenuKey, Spinner, Tabs, Tag} from '@paperboatlab/ui';
import {
  AddonTable,
  appOf,
  compareVersions,
  DoctorList,
  ExampleRow,
  PackageFacts,
  PackageHead,
  PackageList,
  PinnedNote,
  UsedBy,
  licenceWords,
  packageSummary,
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
  type App,
  type Client,
  type Job,
  type IndexPackage,
  type PackageAddonStatus,
  type PackageStatus,
  type PackageStatusItem,
  type Waits,
} from '@paperboat/client/browser';
import {useStore} from '@paperboat/client/react';
import type {Show} from './act.ts';
import {bridge, isBrowser} from './bridge.ts';
import {MakeDialog} from './Make.tsx';
import {UpdateQuestion} from './UpdateQuestion.tsx';
import type {Goto} from '../electron/bridge.ts';
import {availableEmpty, indexFoot, indexInUse, indexSentence, type IndexRow} from './indexes.ts';
import {expectEvent, settle} from './notes.ts';
import {HELP, jobFailed, toast} from './docs.ts';
import {useHubScope} from './hubScope.tsx';
import {Failure, RemoteGate} from './RemoteGate.tsx';
import {localDay} from './when.ts';

type Item = PackageItem & {status?: PackageStatusItem; entry?: IndexPackage; waits?: Waits};

/** Nothing in its index fits this Paperboat: no Install of it can succeed. */
const tooNew = (p: Item) => Boolean(p.waits && !p.waits.instead);

/** What a message calls a package: its label, else its name. */
const called = (p: Item) => p.status?.label || p.entry?.label || p.name;

const addon = (a: PackageAddonStatus) => ({kind: a.kind, name: a.name, version: a.version, state: a.state, goesTo: a.goes_to});
// a file in the package's kept copy: an image, never run
export const iconUrl = (path?: string | null) => (path ? `file://${path.split('/').map(encodeURIComponent).join('/')}` : undefined);
/** An installed app's own icon, named with its version: an update's new icon shows at once, never the one the page
 *  kept from before (QA of 0.6.0, N8). */
export const appIcon = (a?: Pick<App, 'icon' | 'installed'>) => {
  const url = iconUrl(a?.icon);
  return url && a?.installed ? `${url}?v=${encodeURIComponent(a.installed.version)}` : url;
};
const home = (p: string) => p.replace(/^\/(home|Users)\/[^/]+/, '~');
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
      waits: newest?.waits && compareVersions(newest.waits.version, p.version) > 0 ? newest.waits : undefined,
      pinnedBy: p.pinned_by ?? null,
      fromHub: p.hub ? {id: p.hub.id, name: p.hub.name} : null,
      step: busy[p.name],
    };
  });
}

/** A package as its row has it: a part that waits for an app is said on the package's page, never in a list. */
const working = (p: Item): Item => ({...p, addons: p.addons.filter(a => a.state !== 'pending')});

/** A row's second line, in the kit's words ("the app", "1 app package"), its examples counted apart; a package nothing
 *  of which works here yet says what it waits for. */
function rowWords(p: Item) {
  const waits = p.status?.waits_for;
  if (waits) return `${p.version} · waits for ${waits}`;
  const examples = p.addons.filter(a => a.kind === 'example').length;
  return packageSummary({...p, addons: p.addons.filter(a => a.kind !== 'example'), examples: examples || undefined});
}

export function Packages({
  client,
  show,
  want,
  onApp,
  onExample,
  onOpenHubs,
}: {
  client: Client;
  show: Show;
  want?: Goto;
  onApp: (app: string) => void;
  /** Opens an installed example in its app, asking for the app first where it wants one. */
  onExample: (id: string, name: string) => void;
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
    // what the copies here have shows before the indexes are fetched (#994); an older command line has no --kept
    await client.query('package search --kept', {signal}).then(
      j => {
        if (!signal?.aborted && epochRef.current === myEpoch) setIndex(j as IndexPackage[]);
      },
      () => {},
    );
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
            waits: e.waits ?? undefined,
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
    expectEvent(id, line);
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
    else if (indexInUse(why)) show({id, ...jobFailed('launcher.msg.index-in-use', job)});
    else {
      // the page's sentence in the toast (pb#687: it had git's words), the command's words after it in Details
      const says = indexSentence(rows);
      show({
        id,
        ...jobFailed('launcher.msg.command-failed', says ? {...job, error: `${says}\n${why}`} : job, {title}),
        ...(says ? {detail: says} : {}),
      });
    }
  };

  const updates = updatable(items);
  const list: Item[] = tab === 'available' ? available : tab === 'updates' ? updates : items;
  const chosen = list.find(p => p.name === pick) ?? list[0];
  // one Available lists that is installed is shown as installed: its own version, and the key that updates it
  const shown = (tab === 'available' && items.find(p => p.name === chosen?.name)) || chosen;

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

  return (
    <div className="main packages-page">
      <section className="panel" aria-label="Packages">
        <div className="pp-tabs">
          <Tabs
            label="Packages"
            value={tab}
            onChange={t => (setTab(t), setPick(''))}
            tabs={packageTabs({installed: items, waiting: 0})
              .filter(t => t.id !== 'waiting')
              .map(t => ({value: t.id, label: t.label, count: t.count || undefined}))}
          />
          {!isRemote && (
            <MenuKey
              size="sm"
              kind="quiet"
              round
              icon="add"
              label="Add a package"
              menu="Add a package"
              align="end"
              items={[
                {
                  id: 'from',
                  label: 'Install from…',
                  icon: 'cloud-download',
                  hint: 'Install from a Git address, a folder or a .pbpkg file',
                  run: () => setFrom(true),
                },
                {id: 'make', label: 'Make a package…', icon: 'package', run: () => setMaking(true)},
              ]}
            />
          )}
        </div>
        {tab === 'available' && (
          <div className="pp-find">
            <FindField
              label="Search packages and examples"
              placeholder="Search packages and examples…"
              autoFocus
              value={query}
              onChange={setQuery}
            />
          </div>
        )}
        <div className="scroll">
          {tab === 'updates' && !isRemote && updates.length > 0 && (
            <div className="pp-all">
              <Key
                size="sm"
                icon="cloud-download"
                onClick={() => void run('package update', `Updating ${plural(updates.length, 'package')}`)}
              >
                Update all
              </Key>
            </div>
          )}
          {(tab === 'installed' || tab === 'updates') && (
            <PackageList
              packages={list.map(working)}
              selected={chosen?.name}
              onSelect={p => setPick(p.name)}
              groups={tab === 'installed'}
              sub={rowWords}
              empty={
                tab === 'installed' ? 'No packages yet: Available lists what the indexes have.' : 'Everything is the newest its index has.'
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
              sub={p => p.description || rowWords(p)}
              end={p =>
                installed.has(p.name) ? (
                  <Tag>installed</Tag>
                ) : isRemote || p.step || p.entry?.app_update ? undefined : ( // that one is installed from its page, which says why
                  <Key
                    size="sm"
                    kind="primary"
                    disabled={tooNew(p)}
                    title={tooNew(p) ? p.waits!.words : undefined}
                    onClick={e => (e.stopPropagation(), void run(`package install ${q(p.name)}`, `Installing ${called(p)}`, p.name))}
                  >
                    Install
                  </Key>
                )
              }
              empty={
                isRemote
                  ? 'Packages can’t be added from here. Install them on the computer that has this hub, in Paperboat or with paperboat package install.'
                  : availableEmpty(indexes, query, reading)
              }
            />
          )}
          {tab === 'developer' && <Loose status={status} run={run} remote={isRemote} />}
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
        {tab === 'developer' && <Developer client={client} status={status} run={run} remote={isRemote} />}
        {(tab === 'installed' || tab === 'updates' || tab === 'available') && chosen && (
          <Detail
            client={client}
            pkg={shown}
            installed={installed.has(chosen.name)}
            items={items}
            status={status}
            run={run}
            openExample={onExample}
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
  openExample,
  onApp,
  remote,
}: {
  client: Client;
  pkg: Item;
  installed: boolean;
  items: Item[];
  status: PackageStatus;
  run: (line: string, title: string, name?: string, step?: string) => Promise<Job>;
  openExample: (id: string, name: string) => void;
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
  // nothing of it would work until an app is updated (`package search`'s app_update): one key does both
  const step = installed ? undefined : e?.app_update;
  const stepApp = step ? apps.find(a => a.name === step.app) : undefined;
  // the app a newer version of this package waits for: its update is offered here, asked as on its card
  const needsApp = stepApp ?? (pkg.waits?.app && !pkg.waits.paperboat ? apps.find(a => a.name === pkg.waits?.app) : undefined);
  const [asking, setAsking] = useState(false);
  // on this computer an app that is open is closed for its update and opened again, as on its card
  const here = !remote && !isBrowser();
  const updateApp = () =>
    run(`app update ${needsApp?.name}${here ? ' --reopen' : ''}`, `Updating ${needsApp?.label}`, pkg.name, 'updating its app…');
  const install = () => run(`package install ${q(pkg.name)}`, `Installing ${called(pkg)}`, pkg.name);
  const updateAndInstall = () => updateApp().then(j => void (j.state === 'done' && install()));
  const examples = ((p?.addons ?? e?.addons ?? []) as {kind: string; name: string; app?: string}[])
    .filter(a => a.kind === 'example')
    .map(x => ({name: x.name, app: x.app ?? '', appLabel: apps.find(a => a.name === x.app)?.label || x.app || 'an app'}));
  // its id is <package>/<name>; an index's entry names it without the package
  const open = (name: string) => openExample(name.includes('/') ? name : `${pkg.name}/${name}`, name);
  const parts = pkg.addons.filter(a => a.kind !== 'example');
  const needs = Object.entries(p?.dependencies ?? e?.dependencies ?? {})
    .map(([n, range]) => {
      const have = items.find(x => x.name === n);
      const update = !p && e?.updates?.find(u => u.name === n);
      if (update) return `${n} ${range} (${update.to ? `updates ${update.from} → ${update.to}` : `${update.from} installed`})`;
      return `${n} ${range}${have ? ` ✓ ${have.version}` : ' (not installed)'}`;
    })
    .join(', ');
  // where it came from, and whether anybody vouches for it
  const appIndex = !p?.hub && appEntry?.source === 'index' && appEntry.index ? appEntry : undefined;
  const elsewhere = !p?.hub && !appIndex && p && !p.source.startsWith('index:');
  const from = elsewhere ? (p.source.endsWith('.pbpkg') ? 'a file' : p.source.startsWith('/') ? 'a folder' : 'git') : '';
  const publisher = p?.hub || appIndex || elsewhere ? undefined : p?.publisher || e?.publisher;
  const signed = appIndex ? (appIndex.signed ? 'signed' : 'unsigned') : publisher && e?.signed ? 'signed' : undefined;
  const warning = p?.hub || elsewhere ? 'unverified' : signed === 'unsigned' ? 'unsigned' : '';
  const keys = remote ? null : installed ? (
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
          onClick={() => void run(`package update ${q(pkg.name)}`, `Updating ${called(pkg)} to ${pkg.update}`, pkg.name)}
        >
          Update to {pkg.update}
        </Key>
      )}
      <Key onClick={() => void run(`package remove ${q(pkg.name)}`, `Removing ${called(pkg)}`, pkg.name, 'removing…')}>Remove</Key>
    </>
  ) : (
    <Key
      kind="primary"
      icon="cloud-download"
      disabled={tooNew(pkg)}
      title={tooNew(pkg) ? pkg.waits!.words : undefined}
      onClick={() => (stepApp ? (stepApp.leaves ? setAsking(true) : void updateAndInstall()) : void install())}
    >
      {stepApp ? `Install and update ${stepApp.label}` : 'Install'}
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
        warning={
          warning && (
            <Tag>
              <Icon name="warning" />
              {warning}
            </Tag>
          )
        }
        tags={
          <>
            {/* M1: an app's package names its app and where it came from, as its card does (QA of 0.6.0, N9); the
                kit's head has its license */}
            {app && <Tag>App · {appEntry?.label || app}</Tag>}
            {from && <Tag>from {from}</Tag>}
            {appIndex && (
              <Tag>
                <Icon name="shield" />
                {appIndex.index}
                {appIndex.signed ? ' · signed' : ''}
              </Tag>
            )}
            {publisher && (
              <Tag>
                {publisher}
                {signed ? ` · ${signed}` : ''}
              </Tag>
            )}
          </>
        }
      />
      <div className="scroll">
        <div className="dbody">
          {pkg.description && <p className="pp-desc">{pkg.description}</p>}
          {p?.left && <p className="pp-desc">{p.left}</p>}
          {/* a newer version that waits for a newer Paperboat (`package search`'s waits) */}
          {pkg.waits && <p className="pp-desc">{pkg.waits.words}</p>}
          {step && <p className="pp-desc">{step.words}</p>}
          {needsApp?.installed && !stepApp && !remote && !pkg.step && (
            <div>
              <Key size="sm" icon="cloud-download" onClick={() => (needsApp.leaves ? setAsking(true) : void updateApp())}>
                Update {needsApp.label}
              </Key>
            </div>
          )}
          {asking && needsApp && (
            <UpdateQuestion
              app={needsApp}
              onClose={() => setAsking(false)}
              onUpdate={() => void (stepApp ? updateAndInstall() : updateApp())}
            />
          )}
          {pkg.pinnedBy && (
            <div className="detail-card">
              <PinnedNote pkg={{...pkg, pinnedBy: pkg.pinnedBy}} />
            </div>
          )}
          {/* its examples have their own card, below */}
          {parts.length > 0 && (
            <div className="detail-card">
              <div className="detail-card-head">
                <b>App packages</b>
                <span className="count">{parts.length}</span>
              </div>
              <AddonTable addons={parts} third={installed ? 'Version' : ''} value={installed ? undefined : () => ''} />
            </div>
          )}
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
                      <Key size="sm" onClick={() => open(x.name)}>
                        Open
                      </Key>
                    ) : (
                      <Key
                        size="sm"
                        disabled={tooNew(pkg)}
                        title={tooNew(pkg) ? pkg.waits!.words : undefined}
                        onClick={() =>
                          void run(`package install ${q(pkg.name)}`, `Installing ${called(pkg)}`, pkg.name).then(
                            j => void (j.state === 'done' && open(x.name)),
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
                    : p
                      ? home(p.source)
                      : e && `index:${e.index} ${e.name}@${e.version}`,
                ],
                ['App', app && (appEntry?.label || app)],
                ['Licence', licenceWords(pkg)],
                ['Publisher', publisher],
                ['Signature', signed],
                [
                  'Installed',
                  p?.installed &&
                    `${localDay(p.installed)}${pkg.pinnedBy ? `, with ${pkg.pinnedBy.label}` : p?.hub ? ', when the hub opened' : ''}`,
                ],
                ['Used by', p?.used_by?.length ? <UsedBy apps={p.used_by} /> : undefined],
                [
                  'Kinds',
                  !installed &&
                    [...new Set(pkg.addons.map(a => a.kind))]
                      .filter(k => !status.kinds.some(x => x.kind === k))
                      .map(k => `${k} waits for an app that can use it`)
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

// The `addon` layer's loose app packages (each with Remove), in the list column of Developer.
function Loose({status, run, remote}: {status: PackageStatus; run: (line: string, title: string) => Promise<unknown>; remote?: boolean}) {
  return (
    <div className="dbody">
      <div className="detail-card">
        <div className="detail-card-head">
          <b>Loose app packages</b>
          <span className="label">paperboat addon</span>
        </div>
        {status.loose.length ? (
          status.loose.map(a => (
            <div className="pp-example bare" key={`${a.kind}/${a.name}`}>
              <span>
                <b>{a.name}</b>
                <small>
                  {a.kind} · {home(a.source)}
                  {a.version ? ` · ${a.version}` : ''}
                </small>
              </span>
              {!remote && (
                <Key size="sm" onClick={() => void run(`addon remove ${q(a.kind)} ${q(a.name)}`, `Removing ${a.name}`)}>
                  Remove
                </Key>
              )}
            </div>
          ))
        ) : (
          <p className="pp-empty">None: every app package came with a package.</p>
        )}
      </div>
    </div>
  );
}

// Beside it: package doctor, run when the tab opens and repaired only on Repair, and the kinds with who takes each.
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
  const apps = useStore(client, s => s.apps);
  // who takes a kind, named once: the app, the runtime, or Paperboat itself
  const who = (by: string) => {
    if (by === 'paperboat') return 'Paperboat';
    const [what, name] = by.split(' ');
    if (what === 'runtime') return `${name} runtime`;
    return apps.find(a => a.name === name)?.label || name;
  };
  const epochRef = useRef(scopeEpoch);
  epochRef.current = scopeEpoch;
  // `unchecked`: the runtime a note says wasn't looked at
  const [doctor, setDoctor] = useState<{
    problems: DoctorFinding[];
    fixed: string[];
    notes?: (DoctorFinding & {unchecked?: string})[];
  } | null>(null);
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
            ? (e.extra as NonNullable<typeof doctor>)
            : {problems: [{what: (e as Error).message, fix: ''}], fixed: []},
        );
      },
    );
    return () => ac.abort();
  };
  useEffect(() => check(), [client, scopeKey, scopeEpoch, remote]);
  return (
    <section className="panel" aria-label="Developer">
      <div className="scroll">
        <div className="dbody">
          <div className="detail-card">
            <div className="detail-card-head">
              <b title="Checks your packages and repairs what it can">Doctor</b>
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
              // what couldn't be looked at stands with what is wrong, so nothing says all is well of it
              <DoctorList
                findings={[...(doctor?.problems ?? []), ...(doctor?.notes?.filter(n => n.unchecked) ?? [])]}
                fixed={doctor?.fixed}
                checking={!doctor}
              />
            )}
          </div>
          <div className="detail-card">
            <div className="detail-card-head">
              <b>Kinds</b>
              <span className="count">{status.kinds.length}</span>
            </div>
            {status.kinds.map(k => (
              <div className="pp-example bare" key={`${k.kind}/${k.by}`}>
                <span>
                  <b>{k.kind}</b>
                  <small>{who(k.by)}</small>
                </span>
              </div>
            ))}
          </div>
        </div>
      </div>
    </section>
  );
}

function InstallFrom({run, onClose}: {run: (line: string, title: string) => Promise<unknown>; onClose: () => void}) {
  const [from, setFrom] = useState('');
  const go = () => (onClose(), void run(`package install --from ${q(from.trim())}`, `Installing from ${from.trim()}`));
  return (
    <Dialog
      type="form"
      help={HELP['install-from']}
      title="Install from Git or disk"
      onClose={onClose}
      actions={
        <>
          <Key onClick={onClose}>Cancel</Key>
          <Key kind="primary" disabled={!from.trim()} onClick={go}>
            Install
          </Key>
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
          onKeyDown={e => e.key === 'Enter' && !composing(e) && from.trim() && go()}
        />
        <Key
          onClick={() =>
            void bridge()
              .pickFile(['pbpkg'], 'A package file')
              .then(f => f && setFrom(f))
          }
        >
          Choose a file…
        </Key>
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
