// The Launcher (agent-docs/rebrand/apps/launcher): the bar (with centered Hub pill), the rail (Apps, Stations,
// Packages, Runtimes, Console), the Hub Manager modal dialog, and Ctrl+K over the whole registry.

import {useCallback, useEffect, useMemo, useRef, useState} from 'react';
import {
  About,
  AppSettings,
  Dialog,
  DocsScope,
  HelpScope,
  GeneralSettings,
  Icon,
  Key,
  Notifications,
  PaperboatLogo,
  Rail,
  RuntimesKey,
  Segmented,
  SettingRow,
  ScaleSetting,
  Settings,
  SettingsSection,
  ShortcutList,
  ThemeSetting,
  Toasts,
  WindowKeys,
  chordMatches,
  dialogOpen,
  settingItems,
  useShortcuts,
  useBarFit,
  readStored,
  useScale,
  useTheme,
  useToasts,
  writeStored,
  type RailItem,
  type Credit,
  type SearchItem,
  KIT_CREDITS,
} from '@paperboatlab/ui';
import {HubButton, useHubPeople} from '@paperboatlab/ui/hub';
import {compareVersions} from '@paperboatlab/ui/versions';
import {useStore} from '@paperboat/client/react';
import {quoteWord} from '@paperboat/client/browser';
import {runtimeRows} from './runtimesKey.ts';
import type {Goto} from '../electron/bridge.ts';
import {doneTitle, makeAct} from './act.ts';
import {bridge, isBrowser} from './bridge.ts';
import {PageHub} from './PageHub.tsx';
import {Apps, start} from './Apps.tsx';
import {ExampleApp} from './ExampleApp.tsx';
import {useUpdates} from './Updates.tsx';
import {VersionButton} from './VersionButton.tsx';
import {PAPERBOAT_REPO, releasePage} from './releasePage.ts';
import {lateWords, type AutoUpdate} from './update.ts';
import {HubPeople, useSettings, useSharedHub, type LoadedSettings} from '@paperboatlab/ui/workspace';
import {useScreenshot} from '@paperboatlab/ui/annotate';
import {settingsIO} from './bridge.ts';
import {Console} from './Console.tsx';
import {Hubs, HUBS_FOCUS} from './Hubs.tsx';
import {JoinWindow} from './JoinWindow.tsx';
import type {Invitation} from '../electron/join.ts';
import {toKitHub, toRecentHubItems, useHubScope} from './hubScope.tsx';
import {Runtimes} from './Runtimes.tsx';
import {Stations} from './Stations.tsx';
import {Packages} from './Packages.tsx';
import {noteEvent} from './notes.ts';
import {GUIDE_ITEMS, HELP, docsAt, f1, failed, jobFailed, toast} from './docs.ts';
import type {MessageId} from './messages.ts';
import {KEYS, MENUS, SEARCH_KEY, SETTINGS_KEY} from './keys.ts';
import {LauncherSearch} from './LauncherSearch.tsx';
import {searchItems} from './searchItems.ts';
import {CHANNEL_SETTING} from './searchWords.ts';

// what the Launcher ships beyond the kit (About lists the kit's after these)
const OWN: Credit[] = [
  ['Electron', 'the window', 'MIT', 'https://www.electronjs.org'],
  ['Chromium', 'the page, inside Electron', 'BSD-3-Clause', 'https://www.chromium.org'],
  ['Node.js', 'running the CLI, inside Electron', 'MIT', 'https://nodejs.org'],
];
// of the kit's libraries, the ones this build ships: it draws no canvas, editor, plot or maths
const KIT = KIT_CREDITS.filter(([name]) => name === 'React' || name === 'smol-toml');

type Page = 'apps' | 'stations' | 'packages' | 'runtimes' | 'console';
const isPage = (v: unknown): v is Page => ['apps', 'stations', 'packages', 'runtimes', 'console'].includes(v as string);
// Packages took Toolkits' place (pb#258): an old `--page toolkits` lands there
const pageOf = (v: string | undefined) => (v === 'toolkits' ? 'packages' : v);
// `paperboat launcher --page <page> [--runtime <name>] [--hubs] [--update]`: the query of a new window (electron/main.ts)
const query = new URLSearchParams(location.search);
const first: Goto = {
  page: pageOf(query.get('page') ?? 'apps')!,
  runtime: query.get('runtime') ?? undefined,
  hubs: query.get('hubs') === '1' || undefined,
  update: query.get('update') === '1' || undefined,
};
// Settings' pages with settings of their own to find
const GENERAL = {id: 'general', label: 'General', icon: 'settings-gear'} as const;
const LAUNCHER = {id: 'launcher', label: 'Launcher', icon: 'mark-paperboat'} as const;
const isBool = (v: unknown): v is boolean => typeof v === 'boolean';
const UNSEEN = {visibility: 'hidden'} as const;

export function App({settings: loaded, hubWhere = ''}: {settings: LoadedSettings; hubWhere?: string}) {
  const {
    scope,
    scopeKey,
    recentHubs,
    client,
    localClient,
    connectivity,
    authRequired,
    localHubMissing,
    localHubNotHub,
    connectRecent,
    connectRemote,
    remoteFetchFor,
  } = useHubScope();
  // a shared hub's page in a browser (webBridge.ts): this hub only, and nothing of this computer
  const web = isBrowser();
  const state = useStore(client, s => s);
  // every app's settings ($PAPERBOAT_HOME/settings.json through the kit's schema), live: a change anywhere shows here
  const [shared, set] = useSettings(settingsIO, loaded);
  useTheme(shared.theme);
  useScale(shared.scale);
  // out of room, the channel goes, then the hub pill's place and the end of its name, then the words on the bar's keys (the
  // kit's bar fit, as in the apps)
  const barFit = useBarFit();
  const auto = shared['launcher.updates'] as AutoUpdate;
  const [wide, setWide] = useState(() => readStored('paperboat.launcher.rail.wide', isBool) ?? false);
  const [page, setPage] = useState<Page>(isPage(first.page) ? first.page : 'apps');
  const [want, setWant] = useState<Goto>(first); // the runtime Runtimes opens on, from the same command line
  const [hubManagerOpen, setHubManagerOpen] = useState(() => Boolean(first.hubs));
  const [search, setSearch] = useState(false);
  const [line, setLine] = useState<string | null>(null); // a command for the Console to fill in
  const [about, setAbout] = useState<{
    paperboat: string;
    channel: string;
    daemon: {version: string} | null;
    release_page?: string | null;
  } | null>(null);
  const [aboutOpen, setAboutOpen] = useState(false);
  const [settings, setSettings] = useState<string | null>(null); // the page Settings is open on
  const toChannel = useRef(false); // Settings was opened by the channel part of the version button
  const notes = useToasts();
  const {toasts, show, dismiss} = notes;
  const act = useMemo(() => makeAct(client, show), [client, show]);
  const localAct = useMemo(() => makeAct(localClient, show), [localClient, show]);
  useEffect(() => writeStored('paperboat.launcher.rail.wide', wide), [wide]);

  // with a hub in use: this computer's lists, which the updates watch for what a restart would end. Sessions end on their
  // own, so they are read again now and then, as below
  useEffect(() => {
    if (web || scope.kind === 'none') return;
    void localClient.refresh({runtimes: true});
    const stop = localClient.watch();
    const t = setInterval(() => void localClient.refresh({instances: true}), 30_000);
    return () => (stop(), clearInterval(t));
  }, [localClient, scope.kind]);

  useEffect(() => {
    if (scope.kind === 'remote') {
      if (connectivity !== 'available') return;
      void client.refresh({runtimes: true});
      const t = setInterval(() => void client.refresh({instances: true}), 30_000);
      return () => clearInterval(t);
    }
    // the cards at once from what was kept, however old and never waiting on the network (paperboat#994), then the apps'
    // releases asked of GitHub again: a release since the last ask shows (pb#599)
    void client.refresh({runtimes: true, kept: true}).then(() => client.refresh({check: true}));
    const stop = client.watch();
    // instances follow the events, every list a job's end; sessions end on their own (an app's last window closed), so
    // the lists are read again now and then besides (pb#172)
    const t = setInterval(() => void client.refresh({instances: true}), 30_000);
    return () => (stop(), clearInterval(t));
  }, [client, scope.kind, connectivity]);

  // a run records itself as a session while its job goes on: the list is read once it has had time to
  const runs = state.jobs.filter(j => j.state === 'running' && /^run\s/.test(j.line)).length;
  useEffect(() => {
    if (!runs) return;
    const t = setTimeout(() => void client.refresh({instances: true}), 1000);
    return () => clearTimeout(t);
  }, [runs, client]);

  // a Runtimes page that couldn't be read asks again when it is opened
  useEffect(() => {
    if (page === 'runtimes' && client.getState().errors.runtimes) void client.refresh({runtimes: true});
  }, [client, page]);

  // paperboatd: a failure when it stops answering, the same toast turns done when it answers again (local/none only, not missing hub)
  const daemon =
    scope.kind === 'remote' || (scope.kind === 'local' && localHubMissing) ? undefined : (state.errors.runtimes ?? state.errors.instances);
  const daemonNote = useRef<number | undefined>(undefined);
  useEffect(() => {
    if (daemon) daemonNote.current = show({id: daemonNote.current, ...failed('launcher.msg.daemon-silent', daemon)});
    else if (daemonNote.current !== undefined) {
      show({id: daemonNote.current, ...toast('launcher.msg.daemon-back')});
      daemonNote.current = undefined;
    }
  }, [daemon, show]);

  // asked again after whatever can change it, the answers come in any order: an older one never replaces a newer one, and
  // each is taken as `about` says it, not after the lists `run` reads again (pb#788)
  const abouts = useRef({asked: 0, taken: 0});
  const loadAbout = useCallback(() => {
    const n = ++abouts.current.asked;
    // in a browser, the server's
    void (web ? client : localClient).run('about', {
      onDone: j => {
        if (j.state !== 'done' || n < abouts.current.taken) return;
        abouts.current.taken = n;
        setAbout(j.result as typeof about);
      },
    });
  }, [localClient, client, web]);
  useEffect(loadAbout, [loadAbout]);
  const shownNow = useRef(toasts);
  shownNow.current = toasts;
  const shown = useCallback((id: number) => shownNow.current.some(t => t.id === id), []);
  const updates = useUpdates({
    client: localClient,
    show,
    launcher: PAPERBOAT_VERSION,
    auto,
    channel: about?.channel,
    cli: web ? undefined : about?.paperboat,
    shown,
    onAbout: loadAbout,
    off: web,
  });
  // in a browser, the hub's people, read while the page is open: somebody who joins is said, as in the Launcher
  const people = useHubPeople(web && scope.kind === 'remote' ? `${scope.hub.url}/` : undefined, {
    fetch: web && scope.kind === 'remote' ? (remoteFetchFor(scope.hub.id) as typeof fetch) : undefined,
    show,
  });

  // in a browser, the page says that somebody is in the hub, and is told who else is
  const present = useSharedHub(web ? 'launcher' : undefined, null);

  // packages.changed and packages.failed, from anywhere, to the bell (pb#258)
  const seen = useRef(new WeakSet<object>());
  useEffect(() => {
    for (const e of state.events)
      if (!seen.current.has(e)) seen.current.add(e), noteEvent(e, show, a => state.apps.find(x => x.name === a)?.label);
  }, [state.events, show, state.apps]);

  // GitHub not answering the apps' release check goes to the bell, once until a check works (the cards keep what was read)
  const late = lateWords(state.apps.find(a => a.stale)?.stale);
  // a check of this computer's worked: a list not there yet is no check, and a remote hub lists its own apps
  const checked = scope.kind !== 'remote' && state.apps.length > 0 && !late;
  const toldLate = useRef(false);
  useEffect(() => {
    if (checked) toldLate.current = false;
    else if (late && !toldLate.current) {
      toldLate.current = true;
      show(toast('launcher.msg.app-releases-late', {why: late}));
    }
  }, [checked, late, show]);

  // what the main process says: a results file it couldn't open (electron/results.ts)
  useEffect(
    () =>
      bridge().onSay((id, values) => {
        if (values.error) show({...failed(id as MessageId, values.error, values)});
        else show({...toast(id as MessageId, values)});
      }),
    [show],
  );
  // an app's own update, asked for while it is open (--reopen): run here, in sight until its windows are open again
  useEffect(
    () =>
      bridge().onJob(words => {
        // the app's name on its card, or the package's, as the command says it (`julix`, `solver@2`)
        const name = words[2]?.split('@')[0] ?? '';
        const label = words[0] === 'app' ? localClient.getState().apps?.find(x => x.name === name)?.label : undefined;
        const title = `${words[1] === 'update' ? 'Updating' : 'Installing'} ${label ?? name}`;
        const id = show({...toast('launcher.msg.app-reopens', {title}), state: 'working'});
        void localClient.run(words.map(quoteWord).join(' '), {text: true}).then(job => {
          const said = String(job.result ?? '').trim() || 'done';
          if (job.state === 'failed') show({id, ...jobFailed('launcher.msg.command-failed', job, {title})});
          else show({id, ...toast('launcher.msg.command-done', {title: doneTitle(title), said})});
        });
      }),
    [localClient, show],
  );
  // a second `paperboat launcher --page …`, `--hubs` or `--update`: the running Launcher goes there
  useEffect(() => bridge().onSessions(() => void client.refresh()), [client]);
  useEffect(
    () =>
      bridge().onGoto(to => {
        if (to.hubs) setHubManagerOpen(true);
        if (to.update) void updates.check('asked');
        if (!to.page) return;
        const p = pageOf(to.page);
        if (isPage(p)) setPage(p), setWant(to);
      }),
    [updates.check],
  );
  // a new window opened with `--update` checks once: what it finds is offered with its key
  const checkedForLink = useRef(false);
  useEffect(() => {
    if (!first.update || checkedForLink.current) return;
    checkedForLink.current = true;
    void updates.check('asked');
  }, [updates.check]);

  // the invitation of a link being asked about (electron/join.ts), and the hub a link led to
  const [invitation, setInvitation] = useState<Invitation | null>(null);
  useEffect(() => {
    void bridge().invitationCurrent().then(setInvitation);
    return bridge().onInvitation(setInvitation);
  }, []);
  useEffect(() => bridge().onJoined(hub => void connectRemote(hub)), [connectRemote]);

  const stations = scope.kind !== 'none' || state.commands.some(c => c.group === 'Stations');
  useEffect(() => {
    if (page === 'stations' && !stations) setPage('apps');
  }, [page, stations]);

  const base: RailItem[] = [
    {id: 'apps', label: 'Apps', icon: 'a-apps', count: state.sessions.length ? 'live' : undefined},
    ...(stations ? [{id: 'stations', label: 'Stations', icon: 'a-stations'} as RailItem] : []),
    {id: 'packages', label: 'Packages', icon: 'a-toolkits'},
    {id: 'runtimes', label: 'Runtimes', icon: 'a-runtimes'},
    {id: 'console', label: 'Console', icon: 'a-console'},
  ];
  const pages = base.map((p, i) => ({...p, keys: `Alt ${i + 1}`}));
  const checkUpdates = () => void updates.check('asked');
  // Paperboat's own update, for what needs a newer one: the release the last check offers, else a check that says
  const updatePaperboat = (needed: string) => {
    const offered = updates.paperboat;
    if (offered && compareVersions(offered.version.split('-')[0], needed) >= 0) offered.run();
    else checkUpdates();
  };
  const openChannel = () => {
    toChannel.current = true;
    setSettings('launcher');
  };
  // the channel's selector, with its ring; after the window took its own first focus, as a parent's effect does
  useEffect(() => {
    if (!settings || !toChannel.current) return;
    toChannel.current = false;
    const picked = document.querySelector<HTMLElement>('[aria-label="Update channel"] [aria-checked="true"]');
    picked?.focus({focusVisible: true} as FocusOptions);
  }, [settings]);
  const openAbout = () => (loadAbout(), setAboutOpen(true));
  const releaseNotes = releasePage(about?.release_page, PAPERBOAT_REPO); // the installed version's page on GitHub (#750)
  const openDocs = () => bridge().openDocs(about?.paperboat ?? PAPERBOAT_VERSION);

  // Screenshot and annotate (the kit's, in Ctrl K): the window to the clipboard or annotated; no folder to save into.
  const shot = useScreenshot({app: 'paperboat', menu: 'launcher', group: 's', notify: notes.show, asks: false});
  useShortcuts(shot.commands);

  // Ctrl+K: the pages and every command of the registry (one with nothing to fill in runs; else the Console gets it), the
  // single settings and the manuals' pages. What Paperboat's list adds: LauncherSearch.
  const items: SearchItem[] = useMemo(
    () => [
      ...searchItems(
        pages,
        state.commands,
        shot.commands,
        {
          page: id => setPage(id as Page),
          hubs: () => setHubManagerOpen(true),
          settings: () => setSettings('general'),
          docs: openDocs,
          about: openAbout,
          run: c => void act(c.name, c.desc),
          fill: c => (setLine(c.name + ' '), setPage('console')),
        },
        web,
      ),
      // a browser has the look of the page to set, and no more
      ...(web
        ? settingItems([GENERAL], setSettings).filter(i => i.id === 'setting:theme' || i.id === 'setting:scale')
        : settingItems([GENERAL, LAUNCHER], setSettings, [CHANNEL_SETTING])),
      ...GUIDE_ITEMS,
    ],
    [state.commands, pages.length, act, about, shot.commands],
  );

  useEffect(() => {
    const onKey = (e: KeyboardEvent) => {
      // while a link's question is asked, nothing opens under it
      if (chordMatches(SEARCH_KEY, e)) {
        e.preventDefault();
        if (!invitation) setSearch(s => !s);
      } else if (chordMatches(SETTINGS_KEY, e)) {
        e.preventDefault();
        if (!invitation) setSettings('general');
      } else if (e.key === 'F1') {
        // the docs' page of the page or dialog with the focus, else the manual
        e.preventDefault();
        f1(openDocs);
      } else if (e.altKey && /^[1-5]$/.test(e.key) && pages[+e.key - 1]) {
        if (dialogOpen()) return; // the page waits behind it, as the kit's own keys do
        e.preventDefault();
        setPage(pages[+e.key - 1].id as Page);
      }
    };
    addEventListener('keydown', onKey);
    return () => removeEventListener('keydown', onKey);
  }, [pages, about, invitation]);

  const rows = runtimeRows(
    state.instances,
    state.runtimes?.runtimes ?? [],
    a => state.apps.find(x => x.name === a)?.label ?? a,
    scope.kind === 'remote' ? undefined : id => void act(`runtime interrupt ${id}`, `Interrupting ${id}`),
  );
  return (
    <DocsScope docs={docsAt()}>
      <div className="win frame">
        <header className="bar launcher-bar" ref={barFit}>
          <span className="launcher-logo">
            <PaperboatLogo />
            <Icon name="mark-paperboat" className="launcher-logo-small" label="Paperboat" />
          </span>
          <HubButton
            barFold={2}
            nameOnly={web}
            hub={toKitHub(scope, connectivity, localHubMissing, localHubNotHub, authRequired)}
            recentHubs={toRecentHubItems(recentHubs)}
            managerOpen={hubManagerOpen}
            missing={scope.kind === 'local' && (localHubMissing || localHubNotHub)}
            onClick={() => setHubManagerOpen(o => !o)}
            onSelectRecent={item => {
              const entry = recentHubs.find(r =>
                r.kind === 'local' ? `local:${r.id}:${r.path}` === item.id : `remote:${r.url}` === item.id,
              );
              if (entry) void connectRecent(entry);
            }}
          />
          <span className="bend">
            {!web && page === 'apps' && (
              <VersionButton about={about} looked={updates.looked} onChannel={openChannel} onCheck={checkUpdates} />
            )}
            {present && (
              <HubPeople
                hub={present}
                open={path => {
                  const url = present.destination(path);
                  if (url) window.location.assign(url);
                }}
              />
            )}
            <RuntimesKey
              name="Running runtimes" // the rail has the page called Runtimes
              runtimes={state.runtimes ? rows : undefined}
              scope={scope.kind === 'none' ? 'this computer' : 'this hub'}
              error={state.errors.runtimes ?? state.errors.instances}
              footer={state.runtimes && !rows.length ? <span>None running. An app starts one when it needs it.</span> : undefined}
              onOpenChange={open => void (open && client.refresh({instances: true}))}
            />
            <Notifications {...notes} />
            <WindowKeys />
          </span>
        </header>

        <Rail
          help={HELP.rail}
          label="Launcher pages"
          pages={pages}
          page={page}
          onPage={p => setPage(p as Page)}
          wide={wide}
          onWide={setWide}
          foot={[
            {id: 'search', label: 'Commands', icon: 'search', keys: 'Ctrl K'},
            {id: 'settings', label: 'Settings', icon: 'a-settings', keys: 'Ctrl ,'},
            {id: 'help', label: 'Help', icon: 'question', keys: 'F1'},
            {id: 'about', label: 'About', icon: 'mark-paperboat'},
          ]}
          onFoot={id =>
            id === 'about' ? openAbout() : id === 'help' ? openDocs() : id === 'settings' ? setSettings('general') : setSearch(true)
          }
        />

        <main className="pages" key={scopeKey} data-help={HELP[page]}>
          {page === 'apps' && (
            <Apps
              client={client}
              act={act}
              show={show}
              want={want}
              channel={about?.channel ?? ''}
              paperboat={updates.paperboat}
              onPackage={name => (setPage('packages'), setWant({page: 'packages', package: name}))}
              onOpenHubs={() => setHubManagerOpen(true)}
            />
          )}
          {page === 'stations' && stations && <Stations client={client} act={act} show={show} onOpenHubs={() => setHubManagerOpen(true)} />}
          {page === 'packages' && (
            <Packages
              client={client}
              show={show}
              want={want}
              onApp={name => (setPage('apps'), setWant({page: 'apps', app: name}))}
              onExample={(example, name) => void start(client, show, {app: '', project: '', example}, name)}
              onOpenHubs={() => setHubManagerOpen(true)}
            />
          )}
          {page === 'runtimes' && <Runtimes client={client} act={act} show={show} want={want} onOpenHubs={() => setHubManagerOpen(true)} />}
          {page === 'console' && <Console client={client} line={line} onLine={setLine} onOpenHubs={() => setHubManagerOpen(true)} />}
        </main>

        {hubManagerOpen && web && scope.kind === 'remote' && (
          <PageHub hub={scope.hub} where={hubWhere} people={people} onClose={() => setHubManagerOpen(false)} />
        )}
        {hubManagerOpen && !web && (
          <HelpScope id={HELP.hubs}>
            <Dialog
              help={HELP.hubs}
              title="Hubs"
              type="finder"
              className="hubs-dialog frame"
              focus={HUBS_FOCUS}
              onClose={() => setHubManagerOpen(false)}
            >
              <Hubs show={show} onClose={() => setHubManagerOpen(false)} />
            </Dialog>
          </HelpScope>
        )}

        <LauncherSearch
          key={`${scopeKey} ${connectivity === 'available'}`}
          open={search}
          items={items}
          show={show}
          onApps={name => (setPage('apps'), setWant({page: 'apps', app: name}))}
          onClose={() => setSearch(false)}
        />
        <ExampleApp client={client} show={show} dismiss={dismiss} updatePaperboat={scope.kind === 'remote' ? undefined : updatePaperboat} />
        {aboutOpen && (
          <HelpScope id={HELP.about}>
            <About
              app="paperboat"
              role={`Apps, runtimes and every command, on ${web ? 'this hub' : 'your computer'}`}
              version={about?.paperboat ?? '…'}
              info={
                web
                  ? `Paperboat ${about?.paperboat ?? '…'} on the server`
                  : about
                    ? `Launcher ${PAPERBOAT_VERSION} · CLI ${about.paperboat} · paperboatd ${about.daemon?.version ?? 'not running'}`
                    : `Launcher ${PAPERBOAT_VERSION}`
              }
              repo="paperboatlab/paperboat"
              credits={web ? [] : OWN}
              kit={KIT}
              onCheckUpdates={web ? undefined : checkUpdates}
              onClose={() => setAboutOpen(false)}
            />
          </HelpScope>
        )}
        {settings && (
          <HelpScope id={HELP.settings}>
            <Settings
              app="Launcher"
              page={settings}
              onClose={() => setSettings(null)}
              pages={[
                {
                  ...GENERAL,
                  body: web ? (
                    <>
                      <ThemeSetting theme={shared.theme} onTheme={t => set('theme', t)} />
                      <ScaleSetting scale={shared.scale} onScale={s => set('scale', s)} />
                    </>
                  ) : (
                    <GeneralSettings settings={shared} set={set} />
                  ),
                },
                ...(web
                  ? []
                  : [
                      {
                        ...LAUNCHER,
                        body: (
                          <>
                            <AppSettings app="launcher" settings={shared} set={set} />
                            <SettingsSection title="Channel and version">
                              <SettingRow
                                setting={CHANNEL_SETTING.key}
                                label={CHANNEL_SETTING.label}
                                hint="Release: tested versions. Beta: the next version early. Dev: every change on main"
                              >
                                <Segmented
                                  label="Update channel"
                                  value={(about?.channel ?? 'release') as 'release' | 'beta' | 'dev'}
                                  options={[
                                    {value: 'release', label: 'Release'},
                                    {value: 'beta', label: 'Beta'},
                                    {value: 'dev', label: 'Dev'},
                                  ]}
                                  onChange={ch => void localAct(`channel ${ch}`, `Channel ${ch}`, {quiet: true, onDone: loadAbout})}
                                />
                              </SettingRow>
                              {/* what no answer has said yet holds its room, unseen: nothing moves when it comes (pb#788) */}
                              <SettingRow
                                label="Version"
                                hint={
                                  <span style={about ? undefined : UNSEEN}>
                                    paperboat {about?.paperboat ?? PAPERBOAT_VERSION} · paperboatd{' '}
                                    {about ? (about.daemon?.version ?? 'not running') : PAPERBOAT_VERSION}
                                  </span>
                                }
                              >
                                <Key
                                  size="sm"
                                  kind="quiet"
                                  icon="link-external"
                                  style={releaseNotes ? undefined : UNSEEN}
                                  onClick={() => releaseNotes && void window.open(releaseNotes, '_blank', 'noreferrer')}
                                >
                                  Release notes
                                </Key>
                                <Key size="sm" icon="cloud-download" onClick={checkUpdates}>
                                  Check for updates
                                </Key>
                              </SettingRow>
                            </SettingsSection>
                          </>
                        ),
                      },
                    ]),
                {
                  id: 'shortcuts',
                  label: 'Shortcuts',
                  icon: 'keys',
                  body: <ShortcutList commands={[...KEYS(pages), ...shot.commands]} menus={MENUS} />,
                },
              ]}
            />
          </HelpScope>
        )}
        {updates.dialog}
        {shot.element}
        {invitation && (
          <JoinWindow
            key={invitation.id}
            invitation={invitation}
            onJoin={name => bridge().invitationJoin(invitation.id, name)}
            onRetry={() => bridge().invitationRetry(invitation.id)}
            onClose={() => bridge().invitationCancel(invitation.id)}
          />
        )}
        <Toasts toasts={toasts} onDismiss={dismiss} />
      </div>
    </DocsScope>
  );
}
