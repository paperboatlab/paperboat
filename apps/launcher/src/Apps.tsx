// Apps: the registry's apps as cards in their own accent, and the sessions running now.
// Open runs `app open <app> --start --no-open` and shows the app's page in a window of its own.
// Apps as packages (P9, pb#261; mockup M1): the apps of the indexes and those installed (`app list`), each card saying
// where its app came from (its index, signed or not; your checkout; a file) and its package, which opens on the
// Packages page. An app the kit has no mark for shows its own icon, with a generic fallback (the kit's AppMark).

import {Fragment, useEffect, useRef, useState} from 'react';
import {AppMark, Dialog, Icon, Key, MenuKey, Pill, Tag, type MenuEntry} from '@paperboatlab/ui';
import {
  plural,
  quoteWord as q,
  type App,
  type Client,
  type IndexPackage,
  type PackageStatusItem,
  type Runtime,
  type Session,
} from '@paperboat/client/browser';
import {useStore} from '@paperboat/client/react';
import type {Act, Show} from './act.ts';
import type {Goto} from '../electron/bridge.ts';
import {bridge} from './bridge.ts';
import {HELP, cliHelp, toast} from './docs.ts';
import {appIcon} from './Packages.tsx';
import {hasNoBuild, offerOf, pickOf, shortVersion} from './channel.ts';
import {ago} from './indexes.ts';
import {lateWords, updateLabel} from './update.ts';
import {noteRows} from './releasePage.ts';
import {runtimeTag} from './runsAs.ts';
import {remoteHostLabel, useHubScope} from './hubScope.tsx';
import {Failure, RemoteGate} from './RemoteGate.tsx';

const home = (p: string) => p.replace(/^\/(home|Users)\/[^/]+/, '~');
/** The second part of a card's Package line (M1): what the app brings (its pins), else how many app packages when its
 *  package has more than the app and its examples, else its examples; from a file, the file's name. */
export function packageMore(a: Pick<App, 'source' | 'packages'>, addons: {kind: string}[] = [], source = ''): string {
  if (a.source === 'file' && source) return source.split('/').pop() ?? '';
  const pins = Object.keys(a.packages ?? {});
  if (pins.length) return `brings ${pins.join(', ')}`;
  if (addons.some(x => x.kind !== 'app' && x.kind !== 'example')) return plural(addons.length, 'app package');
  const n = addons.filter(x => x.kind === 'example').length;
  return n ? `${n} example${n === 1 ? '' : 's'}` : '';
}

const since = (t: number) => {
  const m = Math.floor((Date.now() / 1000 - t) / 60);
  return m < 1 ? 'just now' : m < 60 ? `${m} m` : `${Math.floor(m / 60)} h ${m % 60} m`;
};

/** A session's page in a window, asked of the CLI every time: never the last poll's url, whose server may be stopping
 *  as its window just closed (pb#99). The CLI reuses a live session, else starts one; main waits out a stop first. */
export async function reopen(client: Client, s: Pick<Session, 'app' | 'project' | 'example'>, title: string) {
  // the window opens as the job ends, not after the lists it re-reads: `app list` may wait on GitHub for a minute (pb#648)
  return client.run(
    s.example
      ? `example open ${s.example} --no-open`
      : s.project
        ? `app open ${s.app} ${q(s.project)} --no-open`
        : `app open ${s.app} --start --no-open`,
    {onDone: job => job.state === 'done' && bridge().openWindow((job.result as {url: string}).url, title)},
  );
}

export function Apps({
  client,
  act,
  show,
  want,
  channel,
  onPackage,
  onOpenHubs,
}: {
  client: Client;
  act: Act;
  show: Show;
  want?: Goto;
  /** the selected update channel, from the Launcher's `about`: the cards follow a change in Settings at once (P4) */
  channel: string;
  onPackage: (name: string) => void;
  onOpenHubs?: () => void;
}) {
  const {scope, scopeKey, scopeEpoch, connectivity, localHubMissing} = useHubScope();
  const isRemote = scope.kind === 'remote';
  const epochRef = useRef(scopeEpoch);
  epochRef.current = scopeEpoch;
  const {apps, sessions, jobs, packages, runtimes, errors} = useStore(client, s => s);
  // what the cards' Package lines say (M1): an installed package's add-ons, an index's for one not installed; and when
  // each index was read, for the head
  const [index, setIndex] = useState<IndexPackage[]>([]);
  const [read, setRead] = useState<{name: string; fetched?: string | null}[]>([]);
  const [logs, setLogs] = useState<{id: string; text: string} | null>(null);
  useEffect(() => {
    setIndex([]);
    setRead([]);
    if (isRemote && connectivity !== 'available') return;
    const myEpoch = scopeEpoch;
    const ac = new AbortController();
    void client.refresh({packages: true});
    if (isRemote) return () => ac.abort();
    void client.query('package search', {signal: ac.signal}).then(
      j => {
        if (!ac.signal.aborted && epochRef.current === myEpoch) setIndex(j as IndexPackage[]);
      },
      () => {},
    );
    void client.query('index list', {signal: ac.signal}).then(
      j => {
        if (!ac.signal.aborted && epochRef.current === myEpoch) setRead(j as typeof read);
      },
      () => {},
    );
    return () => ac.abort();
  }, [client, scopeKey, scopeEpoch, isRemote, connectivity]);

  if (isRemote && connectivity !== 'available') {
    return <RemoteGate pageLabel="Apps" onOpenHubs={onOpenHubs} />;
  }
  if (errors.apps && !apps.length) {
    return (
      <div className="bay">
        <section className="panel page" aria-label="Apps">
          <div className="empty-state">
            <Failure error={errors.apps} />
          </div>
        </section>
      </div>
    );
  }
  const more = (a: App) => {
    const p: PackageStatusItem | undefined = packages?.packages.find(x => x.name === a.package);
    return packageMore(a, p?.addons ?? index.find(x => x.name === a.package && x.index === a.index)?.addons, p?.source);
  };
  const working = (app: string) => jobs.find(j => j.state === 'running' && j.line.split(' ').includes(app));
  const late = lateWords(apps.find(a => a.stale)?.stale);
  const installed = apps.filter(a => a.installed).length,
    absent = apps.filter(a => !a.installed && a.available === false).length;
  const inIndex = apps.filter(a => !a.installed && a.source === 'index').length,
    available = apps.length - installed - absent - inIndex;
  const oldest = read.filter(r => r.fetched).sort((x, y) => Date.parse(x.fetched!) - Date.parse(y.fetched!))[0];

  async function open(a: App) {
    if (scope.kind === 'remote') {
      if (!a.launchUrl) {
        show({...toast('launcher.msg.remote-open-failed', {app: a.label, error: `${a.label} is not mounted on this remote hub`})});
        return;
      }
      const target = new URL(a.launchUrl, new URL(scope.hub.url).origin).href;
      bridge().openWindow(target, `${a.label} · ${scope.hub.name}`);
      return;
    }
    if (scope.kind === 'local' && localHubMissing) {
      show({...toast('launcher.msg.app-not-started', {app: a.label, error: `Hub folder not found: ${scope.hub.path}`})});
      return;
    }
    // In local hub scope: launch directly on the active hub folder; in user scope: open Start page.
    const id = show({...toast('launcher.msg.app-starting', {app: a.label}), state: 'working'});
    const targetProject = scope.kind === 'local' ? scope.hub.path : '';
    const title = scope.kind === 'local' ? `${a.label} · ${scope.hub.name}` : a.label;
    const job = await reopen(client, {app: a.name, project: targetProject}, title);
    if (job.state === 'failed')
      return show({id, ...toast('launcher.msg.app-not-started', {app: a.label, error: job.error ?? ''}), ...cliHelp(job)});
    show({id, ...toast('launcher.msg.app-started', {app: a.label, url: (job.result as Session).url})});
  }
  async function again(s: Session) {
    if (scope.kind === 'remote') {
      const target = new URL(s.url, new URL(scope.hub.url).origin).href;
      bridge().openWindow(target, `${s.app} · ${scope.hub.name}`);
      return;
    }
    const job = await reopen(client, s, s.app);
    if (job.state === 'failed')
      show({...toast('launcher.msg.session-not-opened', {session: s.id, error: job.error ?? ''}), ...cliHelp(job)});
  }
  async function from(a: App) {
    const folder = await bridge().pickFolder(`A checkout of ${a.label}`);
    if (folder) await act(`app install ${a.name} --from ${q(folder)}`, `Installing ${a.label} from ${home(folder)}`);
  }
  async function showLogs(id: string) {
    const job = await client.run(`session logs ${id}`);
    if (job.state === 'done') setLogs(job.result as {id: string; text: string});
    else show({...toast('launcher.msg.no-logs', {error: job.error ?? ''}), ...cliHelp(job)});
  }

  return (
    <div className="bay">
      <section className="panel page" aria-label="Apps">
        <div className="phead">
          {scope.kind !== 'none' && (
            <Tag title={scope.hub.name}>
              <Icon name="hub" />
              <span>
                {scope.hub.name} · {scope.kind === 'local' ? 'local' : remoteHostLabel(scope.hub.url)}
              </span>
            </Tag>
          )}
          <span className="count">
            {plural(apps.length, 'app')} · {installed} installed{inIndex ? ` · ${inIndex} in the index` : ''}
            {available ? ` · ${available} available` : ''}
            {oldest ? ` · ${oldest.name} read ${ago(oldest.fetched!)}` : ''}
            {absent ? ` · ${absent} with no release yet` : ''}
            {late ? ` · ${late}` : ''}
          </span>
        </div>
        <div className="scroll">
          <div className="dbody">
            <div className="agrid">
              {apps.map(a => (
                <AppCard
                  key={a.name}
                  a={a}
                  more={more(a)}
                  channel={channel}
                  remote={isRemote}
                  runtimes={runtimes?.runtimes}
                  order={runtimes?.order}
                  picked={want?.app === a.name}
                  onPackage={onPackage}
                  session={sessions.find(s => s.app === a.name)}
                  job={working(a.name)?.output.at(-1) ?? (working(a.name) ? 'working' : undefined)}
                  onInstall={() => void act(`app install ${a.name}`, `Installing ${a.label}`)}
                  onFrom={() => void from(a)}
                  onOpen={() => void open(a)}
                  onStop={() => void act(`app stop ${a.name}`, `Stopping ${a.label}`)}
                  onUpdate={() => void act(`app update ${a.name}`, `Updating ${a.label}`)}
                  onUninstall={() => void act(`app uninstall ${a.name}`, `Removing ${a.label}`)}
                />
              ))}
            </div>
            <div className="detail-card">
              <div className="detail-card-head">
                <b>Active sessions</b>
                <span className="label">
                  {scope.kind === 'local' ? `in ${scope.hub.name}` : scope.kind === 'remote' ? `on ${scope.hub.name}` : 'apps running now'}
                </span>
                <span className="detail-end">
                  {!isRemote && sessions.length > 0 && (
                    <Key size="sm" kind="quiet" onClick={() => void act('session stop --all', 'Stopping every session')}>
                      Stop all
                    </Key>
                  )}
                </span>
              </div>
              {sessions.length === 0 ? (
                <div className="empty-note">Nothing is running. Open an app to start it.</div>
              ) : (
                <table className="table">
                  <thead>
                    <tr>
                      <th>Session</th>
                      <th>Folder</th>
                      <th>Address</th>
                      <th>State</th>
                      <th></th>
                    </tr>
                  </thead>
                  <tbody>
                    {sessions.map(s => (
                      <tr key={s.id}>
                        <td>
                          <div className="owner">
                            <AppMark app={s.app} icon={appIcon(apps.find(a => a.name === s.app))} size={20} idle />
                            <span>
                              <b>{s.id}</b>
                              <small>{since(s.started)}</small>
                            </span>
                          </div>
                        </td>
                        <td className="mono">{home(s.project)}</td>
                        <td className="mono">{s.url}</td>
                        <td>
                          <span className={`app-${s.app}`}>
                            <Pill state="live" label="running" />
                          </span>
                        </td>
                        <td>
                          <div className="acts">
                            <Key size="sm" onClick={() => void again(s)}>
                              Open
                            </Key>
                            {!isRemote && (
                              <>
                                <Key
                                  size="sm"
                                  kind="quiet"
                                  round
                                  icon="debug-restart"
                                  label="Restart"
                                  onClick={() => void act(`session restart ${s.id}`, `Restarting ${s.id}`)}
                                />
                                <Key size="sm" kind="quiet" round icon="output" label="Logs" onClick={() => void showLogs(s.id)} />
                                <Key
                                  size="sm"
                                  kind="quiet"
                                  round
                                  icon="debug-stop"
                                  label="Stop"
                                  onClick={() => void act(`session stop ${s.id}`, `Stopping ${s.id}`)}
                                />
                              </>
                            )}
                          </div>
                        </td>
                      </tr>
                    ))}
                  </tbody>
                </table>
              )}
            </div>
          </div>
        </div>
        {logs && (
          <Dialog
            help={HELP.logs}
            title={`Logs · ${logs.id}`}
            tags={['the last 200 lines']}
            wide
            onClose={() => setLogs(null)}
            actions={
              <>
                <Key kind="quiet" onClick={() => void showLogs(logs.id)}>
                  Refresh
                </Key>
                <Key onClick={() => setLogs(null)}>Close</Key>
              </>
            }
          >
            <pre className="screen tall">{logs.text || 'No output yet.'}</pre>
          </Dialog>
        )}
      </section>
    </div>
  );
}

/** A repository's address without the scheme. A `repo` with no scheme is GitHub's `owner/name`, as the CLI reads it. */
const address = (repo: string) => (repo.includes('://') ? repo.slice(repo.indexOf('://') + 3) : `github.com/${repo}`);

/** Where an app came from: its index (signed or not), your checkout, a file or folder (M1's words), else its
 *  repository, a link that opens in the browser. */
function From({a}: {a: App}) {
  if (a.source === 'index')
    return (
      <span className="from">
        <Icon name="shield" />
        {a.index} · {a.signed ? 'signed' : 'unsigned'}
      </span>
    );
  if (a.source === 'checkout')
    return (
      <span className="from">
        <Icon name="folder" />
        your checkout · {home(a.installed?.from ?? '')}
      </span>
    );
  if (a.source === 'file' || a.source === 'folder')
    return (
      <span className="from">
        <Icon name="warning" />
        from a {a.source} · unverified
      </span>
    );
  if (a.repo) {
    const at = address(a.repo);
    // each part with its slash in a box of its own: a line breaks only between them
    return (
      <a className="plink repo" href={`https://${at}`} title={at} target="_blank" rel="noreferrer">
        {at.split(/(?<=\/)/).map(part => (
          <span key={part}>{part}</span>
        ))}
      </a>
    );
  }
  // no repo: an app installed from its release that the built-in list no longer names (its app.toml has none)
  return <span className="from">{a.source === 'release' ? 'its GitHub release' : 'its GitHub releases'}</span>;
}

function AppCard({
  a,
  more,
  channel,
  remote,
  runtimes,
  order,
  session,
  job,
  picked,
  onPackage,
  onInstall,
  onFrom,
  onOpen,
  onStop,
  onUpdate,
  onUninstall,
}: {
  a: App;
  more: string;
  channel: string;
  remote?: boolean;
  runtimes?: Runtime[];
  order?: string[];
  session?: Session;
  job?: string;
  picked?: boolean;
  onPackage: (name: string) => void;
  onInstall: () => void;
  onFrom: () => void;
  onOpen: () => void;
  onStop: () => void;
  onUpdate: () => void;
  onUninstall: () => void;
}) {
  const card = useRef<HTMLElement>(null);
  useEffect(() => void (picked && card.current?.scrollIntoView({block: 'nearest'})), [picked]);
  const linked = Boolean(a.installed?.from);
  // what the selected channel offers, by the rule Check for updates follows too (channel.ts; the owner, 2026-12-13),
  // from each channel's newest, so a channel changed in Settings shows here at once
  const newest = a.newest ?? (typeof a.available === 'string' ? {[channel]: a.available} : null);
  const offered = a.installed && !linked ? offerOf(channel, a.installed, newest) : null;
  // the channel's newest has no archive for this computer: no update to click, said so (#624)
  const noUpdateBuild = hasNoBuild(a.no_build, offered);
  const offer = noUpdateBuild ? null : offered;
  const newer = offer?.version ?? '';
  // what installing takes on this channel; an index's app on release: its package's version (`available`)
  const available =
    a.source === 'index' && channel === 'release' ? a.available : a.newest ? (pickOf(channel, a.newest)?.version ?? false) : a.available;
  const absent = !a.installed && available === false; // no release of any kind yet: greyed, a checkout still installs
  // its newest has no archive for this computer: no Install that can succeed, a checkout still installs (#637)
  const noBuild = !a.installed && typeof available === 'string' && hasNoBuild(a.no_build, {version: available});
  const platform = a.platform_name ?? a.platform ?? 'this computer';
  // the release notes on GitHub, the offered version's first (#750)
  const items: MenuEntry[] = noteRows(a, offer).map(n => ({
    id: n.url,
    label: n.label,
    icon: 'link-external',
    run: () => void window.open(n.url, '_blank', 'noreferrer'),
  }));
  if (items.length) items.push('-');
  items.push({id: 'from', label: linked ? 'Link another checkout…' : 'Install from a folder…', icon: 'folder-opened', run: onFrom});
  if (a.installed) items.push('-', {id: 'rm', label: `Uninstall ${a.label} (your projects stay)`, icon: 'trash', run: onUninstall});
  return (
    <article ref={card} className={`acard app-${a.name}${absent || noBuild ? ' absent' : ''}${picked ? ' picked' : ''}`}>
      <div className="ahead">
        <AppMark app={a.name} icon={appIcon(a)} size={56} idle={!session} label={a.label} />
        {job ? (
          <Pill state="working" label={job} />
        ) : session ? (
          <Pill state="live" label={`running · :${session.port}`} />
        ) : (
          <Pill
            state={a.installed ? 'idle' : 'plain'}
            label={
              a.installed
                ? 'installed'
                : absent
                  ? 'no release yet'
                  : noBuild
                    ? 'no build'
                    : a.source === 'index'
                      ? 'in the index'
                      : 'available'
            }
          />
        )}
      </div>
      <div>
        <b className="an">{a.label}</b>
        <p>{a.description}</p>
      </div>
      <dl className="af">
        <dt>From</dt>
        <dd>
          <From a={a} />
        </dd>
        {a.package ? (
          <>
            <dt>Package</dt>
            <dd>
              <button
                type="button"
                className="plink mono"
                title={`${a.package} on the Packages page`}
                onClick={() => onPackage(a.package!)}
              >
                {a.package} {a.installed?.version ?? available}
              </button>
              {offer && <span className="newer mono">→ {shortVersion(offer)}</span>}
              {more && <span className="more">· {more}</span>}
            </dd>
          </>
        ) : (
          <>
            <dt>Version</dt>
            <dd>
              {a.installed ? (
                <span className="mono">{linked ? 'your checkout' : a.installed.version}</span>
              ) : absent ? (
                <span className="muted">no release yet</span>
              ) : noBuild ? (
                <span className="muted">no build for {platform} yet</span>
              ) : (
                <span className="muted">{available ? <span className="mono">{available}</span> : 'from the newest release'}</span>
              )}
            </dd>
          </>
        )}
        <dt>Runtimes</dt>
        <dd>
          {a.runtimes.map(r => (
            <Tag key={r}>
              {/* in a narrow card the chip wraps between the runtime and what runs it */}
              {runtimeTag(r, runtimes, order, remote ? "the server's" : undefined)
                .split(/(?<=·) /)
                .map((part, i) => (
                  <Fragment key={part}>
                    {i > 0 && ' '}
                    <span>{part}</span>
                  </Fragment>
                ))}
            </Tag>
          ))}
        </dd>
      </dl>
      <div className="afoot">
        {a.installed ? (
          <>
            <Key
              size="sm"
              kind={session ? undefined : 'primary'}
              disabled={remote && !a.launchUrl}
              title={remote && !a.launchUrl ? `${a.label} is not mounted on this remote hub` : undefined}
              onClick={onOpen}
            >
              Open
            </Key>
            {!remote && session && (
              <Key size="sm" kind="quiet" onClick={onStop}>
                Stop
              </Key>
            )}
            {!remote &&
              (linked ? (
                <span className="muted small">updates with git, not the index</span>
              ) : // only when there is one (M1; QA of 0.6.0, N6: Update on the newest did nothing)
              newer ? (
                <Key size="sm" kind="primary" icon="cloud-download" title={newer} onClick={onUpdate}>
                  {updateLabel(offer!)}
                </Key>
              ) : (
                noUpdateBuild && (
                  <span className="muted small">
                    {offered!.version} has no build for {platform} yet
                  </span>
                )
              ))}
          </>
        ) : (
          <Key
            size="sm"
            kind="primary"
            busy={Boolean(job)}
            disabled={remote || absent || noBuild}
            title={
              remote
                ? 'Install apps on the remote hub server'
                : absent
                  ? `${a.label} has no release yet`
                  : noBuild
                    ? `${a.label} has no release for ${platform} yet`
                    : undefined
            }
            onClick={onInstall}
          >
            Install
          </Key>
        )}
        <span className="grow" />
        {!remote && (
          <MenuKey
            size="sm"
            kind="quiet"
            round
            icon="kebab-vertical"
            label="More"
            menu={`${a.label}: more`}
            items={items}
            side="above"
            align="end"
          />
        )}
      </div>
    </article>
  );
}
