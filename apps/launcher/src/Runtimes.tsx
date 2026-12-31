// Runtimes: only what paperboatd serves (docs/control.md). The catalog and the backends at the left; the
// chosen runtime's instances (stats, logs, interrupt), your packages (in every folder), its image, the events.

import {useCallback, useEffect, useRef, useState} from 'react';
import {AppMark, APPS, formatBytes, Icon, ItemList, Key, NameTags, Pill, RuntimeMark, Spinner, Tabs, Tag} from '@paperboatlab/ui';
import {PackagePanel, type InstalledPackage, type RegistryDetail, type RegistryItem} from '@paperboatlab/ui/packages';
import {
  engineStatuses,
  isPathWithinRoot,
  MAKE_MACHINE,
  plainText,
  quoteWord as q,
  refusalReason,
  type Client,
  type Lease,
  type Runtime,
  type RuntimeList,
} from '@paperboat/client/browser';
import {useStore} from '@paperboat/client/react';
import type {Goto} from '../electron/bridge.ts';
import type {Act, Show} from './act.ts';
import {toast} from './docs.ts';
import {EngineStatus} from './EngineStatus.tsx';
import {PartOfferDialog, type Offer, type PartOffers} from './PartOffer.tsx';
import {containerChecks, isolationTag} from './isolation.ts';
import {expectEvent, runtimePackage, settle} from './notes.ts';
import {backendWords, modeWords, needs, runsAs, runsOn} from './runsAs.ts';
import {labelOf} from './languages.ts';
import {lateWords} from './update.ts';
import {useHubScope} from './hubScope.tsx';
import {age} from './when.ts';
import {Failure, RemoteGate} from './RemoteGate.tsx';

type View = 'running' | 'packages' | 'image' | 'events';
const ownerApp = (owner: string) => owner.split(':')[0];
const home = (p: string) => p.replace(/^\/(home|Users)\/[^/]+/, '~');
/** The container that would run a runtime here: what a Download key is about. None when the runtime runs on this
 *  computer's own program (nothing to fetch) or nothing here can run it. */
const container = (r: Runtime, order?: string[]) => {
  const name = runsOn(r, order);
  return name && name !== 'native' ? r.backends[name] : undefined;
};
const alive = (l: Lease) => l.state !== 'exited' && l.state !== 'failed';

/** What this page is waiting for, by name (`pull julia`, `interrupt <id>`): a key shows the kit's spinner and says what it is
 *  doing while its job runs, so every wait on the page has the folding paper beside its words. */
function useWorking() {
  const [working, setWorking] = useState<ReadonlySet<string>>(new Set());
  const work = useCallback(async <T,>(id: string, job: () => Promise<T>): Promise<T> => {
    setWorking(s => new Set(s).add(id));
    try {
      return await job();
    } finally {
      setWorking(s => {
        const n = new Set(s);
        n.delete(id);
        return n;
      });
    }
  }, []);
  return {working: (id: string) => working.has(id), work};
}

/** A row's state words: what follows the version stays in one piece when the line breaks. */
function RunsAs({words}: {words: string}) {
  const [first, ...state] = words.split(' · ');
  return state.length ? (
    <>
      {first} <span>· {state.join(' · ')}</span>
    </>
  ) : (
    first
  );
}

export function Runtimes({
  client,
  act,
  show,
  want,
  onOpenHubs,
}: {
  client: Client;
  act: Act;
  show: Show;
  want?: Goto;
  onOpenHubs?: () => void;
}) {
  const {scope, scopeKey, scopeEpoch, connectivity} = useHubScope();
  const isRemote = scope.kind === 'remote';
  const {runtimes, instances, events, errors, jobs} = useStore(client, s => s);
  const list = runtimes?.runtimes ?? [];
  const [pick, setPick] = useState<string>(want?.runtime ?? '');
  // `paperboat launcher --page runtimes --runtime <name>` (an app's Manage runtimes…): that runtime, each time it asks
  useEffect(() => void (want?.runtime && setPick(want.runtime)), [want]);
  const [view, setView] = useState<View>('running');
  // an engine started since the list was read (as its advice says) shows when the page is opened, and back from a terminal
  const listed = runtimes !== null;
  useEffect(() => {
    if (isRemote && connectivity !== 'available') return;
    const again = () => void client.refresh({runtimes: true});
    if (listed) again(); // else the Launcher's first read is under way
    addEventListener('focus', again);
    return () => removeEventListener('focus', again);
  }, [client, isRemote, connectivity]);
  const rt = list.find(r => r.name === pick) ?? list[0];
  const leases = rt ? instances.filter(l => l.runtime.startsWith(rt.name + '@')) : [];
  const {working, work} = useWorking();
  // the machine is made only by this key (paperboat runtime machine init), never behind the user's back
  const make = () => void act(MAKE_MACHINE, "Making Podman's virtual machine", {quiet: true});
  const pull = (name: string) => void work(`pull ${name}`, () => act(`runtime pull ${name}`, `Downloading ${name}`));

  if (isRemote && connectivity !== 'available') {
    return <RemoteGate pageLabel="Runtimes" onOpenHubs={onOpenHubs} />;
  }

  if (!runtimes)
    return (
      <div className="bay">
        <section className="panel page" aria-label="Runtimes">
          <div className="empty-state">
            {errors.runtimes ? (
              <Failure error={errors.runtimes} />
            ) : (
              <span>
                <Spinner /> reading the runtimes
              </span>
            )}
          </div>
        </section>
      </div>
    );

  const scopedEvents =
    scope.kind === 'local'
      ? events.filter(e => {
          const proj = typeof e.project === 'string' ? e.project : '';
          if (proj) return isPathWithinRoot(proj, scope.hub.path);
          const leaseId = typeof e.lease === 'string' ? e.lease : '';
          if (leaseId) return instances.some(l => l.id === leaseId);
          return true;
        })
      : events;

  return (
    <div className="main">
      <section className="panel" aria-label="Runtimes">
        <div className="scroll">
          <ItemList
            label="Runtimes"
            single
            chosen={rt ? [rt.name] : []}
            onChoose={(_, name) => setPick(name)}
            items={list.map(r => {
              const n = instances.filter(l => l.runtime.startsWith(r.name + '@') && alive(l)).length;
              const box = container(r, runtimes.order);
              return {
                id: r.name,
                mark: <RuntimeMark lang={r.name} />,
                name: r.name,
                sub: (
                  <span className="runs-as" title={runsOn(r, runtimes.order) ? undefined : needs(r, isRemote)}>
                    <RunsAs words={runsAs(r, runtimes.order, isRemote)} />
                  </span>
                ),
                end: n ? (
                  <Pill state="live" label={`${n} running`} />
                ) : (
                  !isRemote &&
                  box &&
                  !box.ready && (
                    <Key
                      size="sm"
                      title={`paperboat runtime pull ${r.name}`}
                      busy={working(`pull ${r.name}`)}
                      disabled={working(`pull ${r.name}`)}
                      onClick={() => pull(r.name)}
                    >
                      {working(`pull ${r.name}`) ? 'Downloading…' : 'Download'}
                    </Key>
                  )
                ),
              };
            })}
          />
        </div>
        <div className="backends">
          <div className="label">{isRemote ? 'Where the server runs them' : 'Where runtimes run'}</div>
          {runtimes.backends.map(b => {
            const words = backendWords(b, isRemote);
            return (
              <div className="be" key={b.name}>
                <Icon name={b.available ? 'check' : 'circle-slash'} className={b.available ? '' : 'no'} />
                <span title={words.hint}>{words.name}</span>
                <small title={words.more}>{words.detail}</small>
              </div>
            );
          })}
          {!isRemote && <EngineStatus statuses={engineStatuses(events, runtimes.backends, jobs)} onMake={make} />}
        </div>
      </section>

      <div className="bay">
        {rt && (
          <section className="panel" aria-label={`${rt.name} ${rt.version}`}>
            <div className="detail-head">
              <span className="item-mark big">
                <RuntimeMark lang={rt.name} />
              </span>
              <div className="detail-head-text">
                <NameTags
                  name={
                    <>
                      {rt.name}
                      <small>{rt.version}</small>
                    </>
                  }
                  className="detail-name"
                  tags={
                    <>
                      <Tag title={rt.modes.join(', ')}>{modeWords(rt.modes)}</Tag>
                      {image(rt).digest && <Tag>pinned {image(rt).digest}</Tag>}
                      {image(rt).signer && <Tag>signed</Tag>}
                    </>
                  }
                  keep={!image(rt).signer && <Tag title={UNSIGNED}>unsigned</Tag>}
                />
              </div>
              <span className="detail-end">
                {!isRemote && container(rt, runtimes.order) && (
                  <Key
                    title={`paperboat runtime pull ${rt.name}`}
                    busy={working(`pull ${rt.name}`)}
                    disabled={working(`pull ${rt.name}`)}
                    onClick={() => pull(rt.name)}
                  >
                    {working(`pull ${rt.name}`) ? 'Downloading…' : container(rt, runtimes.order)?.ready ? 'Download again' : 'Download'}
                  </Key>
                )}
              </span>
            </div>
            <Tabs
              label="Runtime"
              value={view}
              onChange={setView}
              tabs={[
                {value: 'running', label: 'Running', count: leases.filter(alive).length},
                ...(packagesOf(rt) && !isRemote ? [{value: 'packages' as const, label: 'Packages'}] : []),
                {value: 'image', label: 'Image'},
                {value: 'events', label: 'Events'},
              ]}
            />
            <div className="scroll">
              <div className="dbody">
                {view === 'running' && (
                  <Running
                    client={client}
                    act={act}
                    leases={leases}
                    remote={isRemote}
                    hub={scope.kind !== 'none'}
                    scopeEpoch={scopeEpoch}
                  />
                )}
                {view === 'packages' && packagesOf(rt) && !isRemote && (
                  <Packages
                    key={`${scopeKey}:${rt.name}`}
                    client={client}
                    show={show}
                    rt={rt}
                    scopeKey={scopeKey}
                    scopeEpoch={scopeEpoch}
                  />
                )}
                {view === 'image' && <Image act={act} rt={rt} runs={runtimes} work={work} working={working} remote={isRemote} />}
                {view === 'events' && <Events events={scopedEvents} remote={isRemote} />}
              </div>
            </div>
          </section>
        )}
      </div>
    </div>
  );
}

const image = (rt: Runtime) => (rt.image ?? {}) as {ref?: string; digest: string; signer?: string};
const UNSIGNED = 'From its makers, not signed by Paperboat';

function Running({
  client,
  act,
  leases,
  remote,
  hub,
  scopeEpoch,
}: {
  client: Client;
  act: Act;
  leases: Lease[];
  remote?: boolean;
  /** A hub is in use: every instance here is its own, so no folder is named under each. */
  hub?: boolean;
  scopeEpoch: number;
}) {
  const [stats, setStats] = useState<Record<string, {cpu_percent: number; memory_bytes: number; pids: number}>>({});
  const [logs, setLogs] = useState<{id: string; text: string} | null>(null);
  const {working, work} = useWorking();
  const epochRef = useRef(scopeEpoch);
  epochRef.current = scopeEpoch;
  const live = leases.filter(alive);
  const ids = live.map(l => l.id).join(' ');
  useEffect(() => {
    setStats({});
    setLogs(null);
    if (!ids || remote) return;
    const myEpoch = scopeEpoch;
    const ac = new AbortController();
    const poll = () =>
      // a poll: no job and no refresh of every list after it (pb#171)
      ids.split(' ').forEach(
        id =>
          void client.query(`runtime stats ${id}`, {signal: ac.signal}).then(
            r => {
              if (!ac.signal.aborted && epochRef.current === myEpoch) {
                setStats(s => ({...s, [id]: (r as {stats: (typeof s)[string]}).stats}));
              }
            },
            () => {},
          ),
      );
    poll();
    const t = setInterval(poll, 3000);
    return () => {
      ac.abort();
      clearInterval(t);
    };
  }, [ids, client, remote, scopeEpoch]);
  const showLogs = (id: string) => {
    const myEpoch = scopeEpoch;
    void work(`logs ${id}`, () => client.run(`runtime logs ${id}`)).then(j => {
      if (epochRef.current === myEpoch && j.state === 'done') setLogs({id, text: (j.result as {text: string}).text});
    });
  };

  return (
    <>
      <div className="detail-card">
        {live.length === 0 ? (
          <div className="empty-note">None running. An app starts one when it needs it.</div>
        ) : (
          <div className="held-wrap">
            <table className="table held">
              <thead>
                <tr>
                  <th>Used by</th>
                  <th>Mode</th>
                  <th>State</th>
                  <th>CPU</th>
                  <th>Memory</th>
                  <th>Processes</th>
                  <th>Sandbox</th>
                  <th></th>
                </tr>
              </thead>
              <tbody>
                {live.map(l => {
                  const st = stats[l.id];
                  const app = ownerApp(l.owner);
                  const folder = hub ? '' : home(l.project || '') || l.id;
                  const up = age(l.uptime_s ?? 0);
                  return (
                    <tr key={l.id} aria-selected={logs?.id === l.id || undefined}>
                      <td>
                        <div className="owner">
                          {(APPS as readonly string[]).includes(app) && <AppMark app={app as (typeof APPS)[number]} size={20} idle />}
                          <span title={`${l.owner}\n${folder || l.id}`}>
                            <b>{app || l.owner}</b>
                            <small>
                              {folder && <span>{folder}</span>}
                              <time>{folder ? `\u00a0· ${up}` : up}</time>
                            </small>
                          </span>
                        </div>
                      </td>
                      <td className="mono">
                        {l.mode === 'session' ? (
                          <span title="A kernel: it keeps your variables">session</span>
                        ) : l.mode === 'exec' ? (
                          'command'
                        ) : (
                          l.mode
                        )}
                      </td>
                      <td>
                        <span className={`app-${app}`}>
                          <Pill
                            state={l.state === 'running' ? 'live' : l.state === 'starting' || l.state === 'building' ? 'working' : 'idle'}
                            label={l.state}
                          />
                        </span>
                      </td>
                      <td className="mono">
                        {remote ? (
                          '–'
                        ) : st ? (
                          st.cpu_percent < 0 ? (
                            '–'
                          ) : (
                            `${Math.round(st.cpu_percent)} %`
                          )
                        ) : (
                          <Spinner size={12} label="reading CPU" />
                        )}
                      </td>
                      <td className="mono">
                        {remote ? '–' : st ? formatBytes(st.memory_bytes) : <Spinner size={12} label="reading memory" />}
                      </td>
                      <td className="mono">
                        {remote ? '–' : st ? st.pids < 0 ? '–' : st.pids : <Spinner size={12} label="reading processes" />}
                      </td>
                      <td>
                        <Isolation lease={l} />
                      </td>
                      <td>
                        {!remote && (
                          <div className="acts">
                            {l.mode === 'session' && (
                              <Key
                                size="sm"
                                round
                                icon="debug-pause"
                                label="Interrupt"
                                busy={working(`interrupt ${l.id}`)}
                                disabled={working(`interrupt ${l.id}`)}
                                onClick={() =>
                                  void work(`interrupt ${l.id}`, () => act(`runtime interrupt ${l.id}`, `Interrupting ${l.id}`))
                                }
                              />
                            )}
                            <Key
                              size="sm"
                              kind="quiet"
                              round
                              icon="output"
                              label="Logs"
                              busy={working(`logs ${l.id}`)}
                              disabled={working(`logs ${l.id}`)}
                              onClick={() => showLogs(l.id)}
                            />
                          </div>
                        )}
                      </td>
                    </tr>
                  );
                })}
              </tbody>
            </table>
          </div>
        )}
      </div>
      {logs && (
        <div className="detail-card">
          <div className="detail-card-head">
            <b>Logs</b>
            <span className="label">{logs.id} · the last 200 lines</span>
            <span className="detail-end">
              <Key
                size="sm"
                kind="quiet"
                busy={working(`logs ${logs.id}`)}
                disabled={working(`logs ${logs.id}`)}
                onClick={() => showLogs(logs.id)}
              >
                Refresh
              </Key>
              <Key size="sm" kind="quiet" onClick={() => setLogs(null)}>
                Close
              </Key>
            </span>
          </div>
          <div className="pad">
            <pre className="screen">{plainText(logs.text) || 'No output yet.'}</pre>
          </div>
        </div>
      )}
    </>
  );
}

// The kit's PackagePanel: environment = `package list`, add = `package add`, remove = `package remove`; an add
// downloads and precompiles (minutes, at times): `act`'s toast turns into its end, so the view can change meanwhile.
// What it says of the registry comes from the runtime's [packages] (runtime.toml): its name, a shelf to start from,
// and whether the CLI searches it (`package search|info`, Julia's General, cached a day; Julix sends its users here);
// else packages add by name. A runtime without [packages] has no Packages tab.
type Pkgs = {kind: string; registry: string; source: string; search: boolean; note: string; shelf: RegistryItem[]};
const packagesOf = (rt: Runtime) => rt.packages as Pkgs | null | undefined;
/** What the registry's search field says; a registry the CLI doesn't search only takes a name. */
const searchWords = (rt: Runtime, p: Pkgs) => (p.search ? `Search ${labelOf(rt)} packages` : 'Type a package name');
/** `package info <runtime> <name> --json` */
interface Info {
  name: string;
  uuid: string;
  url: string;
  latest: string;
  versions: string[];
  version_count: number;
  description: string;
  stars: number | null;
  topics: string[];
}
type Late = Parameters<typeof lateWords>[0]; // `package search`'s `stale`, as `app list`'s
function Packages({
  client,
  show,
  rt,
  scopeKey,
  scopeEpoch,
}: {
  client: Client;
  show: Show;
  rt: Runtime;
  scopeKey: string;
  scopeEpoch: number;
}) {
  const [pkgs, setPkgs] = useState<InstalledPackage[] | null>(null);
  const [error, setError] = useState(''); // why the list can't be read
  const [refused, setRefused] = useState(''); // why the last add or remove was refused: the kit says it on its card or row
  const [busy, setBusy] = useState('');
  const [output, setOutput] = useState('');
  const [late, setLate] = useState(''); // why the search shows the last copy, or none
  // a package was updated or removed while this shows: a session may still use the old one. A new one needs no restart
  const [stale, setStale] = useState(false);
  const lastRef = useRef<InstalledPackage[]>([]);
  // Scoped registry lookup cache (never shared across HubScopes).
  const lookedRef = useRef(new Map<string, RegistryDetail | null>());
  const epochRef = useRef(scopeEpoch);
  epochRef.current = scopeEpoch;
  const reg = packagesOf(rt)!;
  // `keep`: the list stays while it is read again
  const load = useCallback(
    (keep = false) => {
      const myEpoch = scopeEpoch;
      const ac = new AbortController();
      if (!keep) {
        setPkgs(null);
        setRefused('');
      }
      setError('');
      void client.run(`package list ${rt.name}`, {signal: ac.signal}).then(j => {
        if (ac.signal.aborted || epochRef.current !== myEpoch) return;
        if (j.state === 'done') {
          const now = (j.result as {packages: InstalledPackage[]}).packages ?? [];
          if (lastRef.current.some(was => now.find(p => p.name === was.name)?.version !== was.version)) setStale(true);
          lastRef.current = now;
          return setPkgs(now);
        }
        setPkgs(null);
        setError(j.error ?? 'failed');
      });
      return () => ac.abort();
    },
    [client, rt.name, scopeEpoch],
  );
  useEffect(() => load(), [load]);
  const [offer, setOffer] = useState<{name: string; offers: Offer[]} | null>(null);
  // An add of an app package that packages of your indexes hold (paperboat#534): said when one has it installed, else
  // asked first. Anything else (a repository, a name no package holds) is added as before
  const add = async (pkg: string) => {
    const myEpoch = scopeEpoch;
    setBusy(`adding ${pkg}`);
    setRefused('');
    const kinds = await client.run('addon kinds');
    const kind = (kinds.result as {kind: string; by: string}[] | null | undefined)?.find(k => k.by === `runtime ${rt.name}`)?.kind;
    const looked = kind ? await client.run(`package offer ${kind} ${q(pkg)}`) : undefined;
    if (epochRef.current !== myEpoch) return;
    const found = looked?.state === 'done' ? (looked.result as PartOffers) : undefined;
    if (!found?.already_installed && !found?.offers.length) return void change('add', pkg);
    setBusy('');
    if (found.already_installed) show(toast('launcher.msg.package-has-it', {name: pkg, packages: found.installed_by.join(', ')}));
    else setOffer({name: pkg, offers: found.offers});
  };
  // `whole`: the packages that hold it, all of them, in the part's place (`--yes`)
  const change = async (op: 'add' | 'remove', pkg: string, whole?: Offer[]) => {
    const myEpoch = scopeEpoch;
    const names = whole?.map(o => o.package).join(' and ');
    const what = whole ? `installing ${names}` : `${op === 'add' ? 'adding' : 'removing'} ${pkg}`;
    setBusy(what);
    setRefused('');
    const line = `package ${op} ${rt.name} ${q(pkg)}${whole ? ' --yes' : ''}`,
      title = whole ? `Installing ${names}` : `${op === 'add' ? 'Adding' : 'Removing'} ${pkg}`;
    // one toast: what paperboatd says changed, in place of the command's own end
    const id = show({...toast('launcher.msg.command-running', {title, line}), state: 'working'});
    expectEvent(id, line, whole ? undefined : runtimePackage(op, title)); // a package's own words say what came
    const job = await client.run(line, {text: true});
    if (epochRef.current !== myEpoch) return;
    settle(id, job, show, title);
    const failed = job.state === 'failed',
      why = failed ? refusalReason(job.error ?? '') || 'failed' : '';
    // a failed command's error is all it printed; without the CLI's word on its newer form of the command: no one typed
    // one here
    const said = (failed ? (job.error ?? '').split('\n') : [...job.output, String(job.result ?? '')]).filter(
      l => !/^(paperboat: )?the new form is /.test(l),
    );
    setOutput(failed && said.length === 1 ? '' : said.join('\n').trim()); // one line is whole on its row
    setBusy('');
    setRefused(why);
    load(failed); // a refusal stands on its row, which stays
  };
  // General's names (a name@version adds as typed); the others: the typed name, then the shelf's matches. Kept
  // across renders: the panel searches again when it changes, and a search's job re-renders this.
  const search = useCallback(
    async (q: string) => {
      const myEpoch = scopeEpoch;
      // what one would type in a terminal; a runtime that names no kind has only `package add`
      const command = reg.kind ? `paperboat addon add ${reg.kind}` : `paperboat package add ${rt.name}`;
      const typed = (q: string, note = `${command} ${q}`) => ({name: q, latest: q.split('@')[1] ?? 'newest', note});
      if (reg.search && /^[\w.+-]+$/.test(q)) {
        const j = await client.run(`package search ${rt.name} ${q}`);
        if (epochRef.current !== myEpoch) return {results: []};
        if (j.state === 'done') {
          const r = j.result as {total: number; results: {name: string}[]; stale: Late};
          setLate(r.stale ? `${lateWords(r.stale)}: this is the last copy of the list` : '');
          return {results: r.results, total: r.total};
        }
        // no copy of the list here at all: a whole name can still be added
        const why = lateWords(j.extra?.stale as Late);
        setLate(why ? `${why}: type a package's whole name to add it` : (j.error ?? 'failed'));
        return {results: [typed(q, 'not looked up: this adds it by name')]};
      }
      const results = [typed(q), ...reg.shelf.filter(i => i.name !== q && `${i.name} ${i.note}`.toLowerCase().includes(q.toLowerCase()))];
      return {results}; // the typed name, not looked up: nothing is said to be found
    },
    [client, rt.name, scopeEpoch],
  ); // not reg: each runtimes poll brings a new copy of the same [packages]
  // An installed package's information is the registry's (`package info`), read when it is chosen. Kept per scope:
  // what was found, and that the registry has no such package; not a failure to reach it (asked again next time).
  const info = async (name: string) => {
    const key = `${scopeKey}:${rt.name}/${name}`;
    if (lookedRef.current.has(key)) return lookedRef.current.get(key)!;
    const myEpoch = scopeEpoch;
    try {
      const d = await detail(name);
      if (epochRef.current === myEpoch) lookedRef.current.set(key, d);
      return d;
    } catch (e) {
      if (epochRef.current === myEpoch && String((e as Error).message).startsWith('no package named')) {
        lookedRef.current.set(key, null);
      }
      throw e;
    }
  };
  const detail = async (name: string) => {
    const j = await client.run(`package info ${rt.name} ${q(name)}`);
    if (j.state !== 'done') throw new Error(j.error ?? 'failed');
    const p = j.result as Info;
    return {
      name: p.name,
      latest: p.latest,
      description: p.description,
      repo: p.url,
      versions: p.versions,
      id: p.uuid,
      facts: [
        p.stars !== null ? `${p.stars} stars` : '',
        `${p.version_count} versions`,
        p.topics.length ? `topics: ${p.topics.join(', ')}` : '',
      ].filter(Boolean),
    };
  };
  return (
    <div className="detail-card">
      {offer && (
        <PartOfferDialog
          {...offer}
          onClose={() => setOffer(null)}
          onInstall={() => {
            setOffer(null);
            void change('add', offer.name, offer.offers);
          }}
        />
      )}
      <PackagePanel
        runtime={null}
        busy={busy}
        error={error || refused}
        output={output}
        loading={error ? undefined : 'reading the packages'}
        environment={
          pkgs && {
            packages: pkgs,
            empty: 'No packages yet. A package you add works in all your projects.',
            actions: [{label: 'Reload', run: () => load()}],
            remove: name => void change('remove', name),
            info: reg.search ? info : async () => null, // a runtime with no lookup (Python, OpenModelica): what is known, and no more
          }
        }
        registry={{
          from: reg.registry,
          source: reg.source || undefined,
          placeholder: searchWords(rt, reg),
          notice: late || undefined,
          items: reg.shelf,
          search,
          detail: reg.search ? detail : undefined,
          add: name => void add(name),
          typeVersion: true,
        }}
      />
      {pkgs && (stale || reg.note) && (
        <div className="detail-card-foot">
          <div>
            {stale && <div>Restart a running app or notebook that still uses an old or removed package.</div>}
            {reg.note}
          </div>
        </div>
      )}
    </div>
  );
}

function Isolation({lease}: {lease: Lease}) {
  const {text, title, ask} = isolationTag(lease);
  return (
    <Tag ask={ask} title={title}>
      {text}
    </Tag>
  );
}

function Image({
  act,
  rt,
  runs,
  work,
  working,
  remote,
}: {
  act: Act;
  rt: Runtime;
  runs: RuntimeList;
  work: ReturnType<typeof useWorking>['work'];
  working: (id: string) => boolean;
  remote?: boolean;
}) {
  const on = runsOn(rt, runs.order);
  const engine = runs.backends.find(b => b.name === on);
  const img = image(rt);
  const limits = (rt.limits ?? {}) as {memory?: string; cpus?: number | string; pids?: number};
  const backends = Object.entries(rt.backends ?? {})
    .map(
      ([n, b]) =>
        `${n === 'native' ? (remote ? "the hub's server" : 'this computer') : n} ${b.ready ? 'ready' : b.usable ? 'usable' : "can't run"}`,
    )
    .join(' · ');
  return (
    <>
      <div className="pair">
        <div className="detail-card">
          <div className="detail-card-head">
            <b>Image</b>
          </div>
          <dl className="facts2">
            <dt>Reference</dt>
            <dd>{img.ref ?? '–'}</dd>
            <dt>Runs</dt>
            <dd title={img.digest}>{img.digest || 'unpinned'}</dd>
            <dt>Signature</dt>
            <dd title={img.signer ? undefined : UNSIGNED}>{img.signer ? `signed by ${img.signer}` : 'unsigned'}</dd>
            <dt>Protocol</dt>
            <dd>{String(rt.protocol ?? '')}</dd>
            <dt>Modes</dt>
            <dd title={rt.modes.join(', ')}>{modeWords(rt.modes)}</dd>
            <dt>Limits</dt>
            <dd>
              {[limits.memory, limits.cpus && `${limits.cpus} CPUs`, limits.pids && `${limits.pids} processes`]
                .filter(Boolean)
                .join(' · ') || '–'}
            </dd>
            <dt>Runs with</dt>
            <dd>{backends}</dd>
          </dl>
        </div>
        <div className="detail-card">
          <div className="detail-card-head">
            <b>Sandbox</b>
            {on && on !== 'native' && <span className="label">in a {on === 'docker' ? 'Docker' : 'Podman'} container</span>}
          </div>
          <div className="checks">
            {on === 'native' ? (
              <div>
                <Icon name="warning" />
                Runs on {remote ? "the hub's server" : 'this computer'} without a sandbox
              </div>
            ) : on ? (
              <>
                {containerChecks(!!engine?.rootless, !!packagesOf(rt), remote).map(([t, c]) => (
                  <div key={t}>
                    <Icon name="check" />
                    <span className="check">
                      <span>{t}</span>
                      {c && <code>{c}</code>}
                    </span>
                  </div>
                ))}
                <div className="muted">
                  <Icon name="shield" />
                  An app can also ask for devices or the GPU
                </div>
              </>
            ) : (
              <div className="muted">
                <Icon name="warning" />
                Nothing {remote ? "on the hub's server" : 'on this computer'} can run it yet
              </div>
            )}
          </div>
        </div>
      </div>
      {!remote && (
        <div className="detail-card">
          <div className="detail-card-head">
            <b>Packages kept for folders that are gone</b>
            <span className="detail-end">
              <Key
                size="sm"
                busy={working('prune')}
                disabled={working('prune')}
                onClick={() => void work('prune', () => act('runtime prune', 'Removing unused package volumes'))}
              >
                {working('prune') ? 'Removing…' : 'Remove unused'}
              </Key>
            </span>
          </div>
        </div>
      )}
    </>
  );
}

const EVENT: Record<string, [string, 'play' | 'debug-stop' | 'cloud-download' | 'error' | 'trash' | 'shield' | 'check']> = {
  'runtime.started': ['Started', 'play'],
  'runtime.stopped': ['Stopped', 'debug-stop'],
  'runtime.exited': ['Ended', 'debug-stop'],
  'runtime.failed': ['Failed to start', 'error'],
  'runtime.pulling': ['Downloading', 'cloud-download'],
  'runtime.pulled': ['Downloaded', 'cloud-download'],
  'runtime.pull_failed': ['Download failed', 'error'],
  'runtime.reaped': ['Cleaned up', 'trash'],
  'precompile.started': ['Building the precompiled image of', 'play'],
  'precompile.done': ['Built the precompiled image of', 'check'],
  'precompile.failed': ['Could not build the precompiled image of', 'error'],
  'precompile.skipped': ['Not building the precompiled image of', 'debug-stop'],
  'policy.weakened': ['Allowed', 'shield'],
  'lease.acquired': ['Acquired', 'play'],
  'lease.released': ['Released', 'debug-stop'],
};

function Events({events, remote}: {events: {event: string; [k: string]: unknown}[]; remote?: boolean}) {
  return (
    <div className="detail-card">
      <div className="detail-card-head">
        <b>Events</b>
        <span className="label">{remote ? 'on remote hub' : 'since this window opened'}</span>
      </div>
      {remote ? (
        <div className="empty-note">Live daemon event streaming is only available for local hubs.</div>
      ) : events.length === 0 ? (
        <div className="empty-note">No events yet.</div>
      ) : (
        [...events].reverse().map((e, i) => {
          const [word, icon] = EVENT[e.event] ?? [e.event, 'check'];
          const bad = e.event.includes('fail') || (e.event === 'runtime.exited' && Number(e.exit_code) !== 0);
          return (
            <div key={i} className={`ev${bad ? ' bad' : ''}`}>
              <Icon name={icon} />
              <span>
                <b>
                  {word}
                  {e.event === 'runtime.exited' ? ` with ${String(e.exit_code)}` : ''}
                </b>{' '}
                {String(e.runtime ?? '')} <small>{String(e.owner ?? e.what ?? e.reason ?? e.error ?? '')}</small>
              </span>
              <small>{String(e.lease ?? e.backend ?? '')}</small>
            </div>
          );
        })
      )}
    </div>
  );
}
