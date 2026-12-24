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
  Search,
  Segmented,
  SettingRow,
  Settings,
  SettingsSection,
  ShortcutList,
  Toasts,
  WindowKeys,
  chordMatches,
  dialogOpen,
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
import {HubButton} from '@paperboatlab/ui/hub';
import {useStore} from '@paperboat/client/react';
import {runtimeRows} from './runtimesKey.ts';
import type {Goto} from '../electron/bridge.ts';
import {makeAct} from './act.ts';
import {bridge} from './bridge.ts';
import {Apps} from './Apps.tsx';
import {useUpdates} from './Updates.tsx';
import {VersionButton} from './VersionButton.tsx';
import {PAPERBOAT_REPO, releasePage} from './releasePage.ts';
import {lateWords, type AutoUpdate} from './update.ts';
import {useSettings, type LoadedSettings} from '@paperboatlab/ui/workspace';
import {useScreenshot} from '@paperboatlab/ui/annotate';
import {settingsIO} from './bridge.ts';
import {Console} from './Console.tsx';
import {Hubs, HUBS_FOCUS} from './Hubs.tsx';
import {toKitHub, toRecentHubItems, useHubScope} from './hubScope.tsx';
import {Runtimes} from './Runtimes.tsx';
import {Stations} from './Stations.tsx';
import {Packages} from './Packages.tsx';
import {noteEvent, onDetails, type Details} from './notes.ts';
import {HELP, docsAt, f1, toast} from './docs.ts';
import type {MessageId} from './messages.ts';
import {KEYS, MENUS, SEARCH_KEY, SETTINGS_KEY} from './keys.ts';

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
/** What each page is for, as Ctrl K says it. */
const SAYS: Record<Page, string> = {
  apps: 'The apps you have and can install, what is running, and their updates',
  stations: 'The stations on this computer and in your hub, and what each one can do',
  packages: 'The packages you have and can install, and the indexes they come from',
  runtimes: 'The languages apps run code in: where each one runs, what is running, its packages',
  console: 'Type any Paperboat command and read what it answers',
};
// Packages took Toolkits' place (pb#258): an old `--page toolkits` lands there
const pageOf = (v: string | undefined) => (v === 'toolkits' ? 'packages' : v);
// `paperboat launcher --page <page> [--runtime <name>] [--hubs]`: the query of a new window (electron/main.ts)
const query = new URLSearchParams(location.search);
const first: Goto = {
  page: pageOf(query.get('page') ?? 'apps')!,
  runtime: query.get('runtime') ?? undefined,
  hubs: query.get('hubs') === '1' || undefined,
};
const isBool = (v: unknown): v is boolean => typeof v === 'boolean';
const UNSEEN = {visibility: 'hidden'} as const;

export function App({settings: loaded}: {settings: LoadedSettings}) {
  const {scope, scopeKey, recentHubs, client, localClient, connectivity, authRequired, localHubMissing, localHubNotHub, connectRecent} =
    useHubScope();
  const state = useStore(client, s => s);
  // every app's settings ($PAPERBOAT_HOME/settings.json through the kit's schema), live: a change anywhere shows here
  const [shared, set] = useSettings(settingsIO, loaded);
  useTheme(shared.theme);
  useScale(shared.scale);
  // out of room, the version goes, then the words on the bar's keys (the kit's bar fit, as in the apps)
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

  useEffect(() => {
    if (scope.kind === 'none') return;
    void localClient.refresh({runtimes: true});
    const stop = localClient.watch();
    return () => stop();
  }, [localClient, scope.kind]);

  useEffect(() => {
    if (scope.kind === 'remote') {
      if (connectivity !== 'available') return;
      void client.refresh({runtimes: true});
      const t = setInterval(() => void client.refresh({instances: true}), 30_000);
      return () => clearInterval(t);
    }
    // the cards at once from what was kept, then the apps' releases asked of GitHub again: a release since the last ask shows (pb#599)
    void client.refresh({runtimes: true}).then(() => client.refresh({check: true}));
    const stop = client.watch();
    // instances follow the events, every list a job's end; sessions end on their own (an app's last window closed), so
    // the lists are read again now and then besides (pb#172)
    const t = setInterval(() => void client.refresh({instances: true}), 30_000);
    return () => (stop(), clearInterval(t));
  }, [client, scope.kind, connectivity]);

  // paperboatd: a failure when it stops answering, the same toast turns done when it answers again (local/none only, not missing hub)
  const daemon =
    scope.kind === 'remote' || (scope.kind === 'local' && localHubMissing) ? undefined : (state.errors.runtimes ?? state.errors.instances);
  const daemonNote = useRef<number | undefined>(undefined);
  useEffect(() => {
    if (daemon) daemonNote.current = show({id: daemonNote.current, ...toast('launcher.msg.daemon-silent', {error: daemon})});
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
    void localClient.run('about', {
      onDone: j => {
        if (j.state !== 'done' || n < abouts.current.taken) return;
        abouts.current.taken = n;
        setAbout(j.result as typeof about);
      },
    });
  }, [localClient]);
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
    cli: about?.paperboat,
    shown,
    onAbout: loadAbout,
  });

  // packages.changed and packages.failed, from anywhere, to the bell (pb#258)
  const seen = useRef(new WeakSet<object>());
  const [details, setDetails] = useState<Details | null>(null); // a refusal's whole words, from its toast's Details
  useEffect(() => onDetails(setDetails), []);
  useEffect(() => {
    for (const e of state.events)
      if (!seen.current.has(e)) seen.current.add(e), noteEvent(e, show, a => state.apps.find(x => x.name === a)?.label);
  }, [state.events, show, state.apps]);

  // GitHub not answering the apps' release check goes to the bell, once until a check works (the cards keep what was read)
  const late = lateWords(state.apps.find(a => a.stale)?.stale);
  // a check of this computer's worked: another hub starts from an empty list, and a remote one lists its own apps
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
  useEffect(() => bridge().onSay((id, values) => void show(toast(id as MessageId, values))), [show]);
  // a second `paperboat launcher --page …` or `--hubs`: the running Launcher goes there
  useEffect(() => bridge().onSessions(() => void client.refresh()), [client]);
  useEffect(
    () =>
      bridge().onGoto(to => {
        if (to.hubs) setHubManagerOpen(true);
        if (!to.page) return;
        const p = pageOf(to.page);
        if (isPage(p)) setPage(p), setWant(to);
      }),
    [],
  );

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

  // Ctrl+K: every command of the registry. One with nothing to fill in runs; else the Console gets it.
  const items: SearchItem[] = useMemo(
    () => [
      ...pages.map(p => ({
        id: `go:${p.id}`,
        label: `Go to ${p.label}`,
        alias: [p.label], // its name typed whole: the page first, before the commands that begin with that word
        description: SAYS[p.id as Page],
        group: 'Pages',
        shortcut: p.keys,
        icon: p.icon,
        run: () => setPage(p.id as Page),
      })),
      {
        id: 'go:hubs',
        label: 'Hubs (connect or manage)',
        description: 'Connect to a shared hub, or make and manage the hubs on this computer',
        group: 'Pages',
        icon: 'hub',
        run: () => setHubManagerOpen(true),
      },
      ...state.commands
        .filter(c => !c.tui)
        .map(
          (c): SearchItem => ({
            id: c.id,
            label: c.name,
            detail: c.args,
            alias: c.name.startsWith('package ') ? [c.name.replace('package', 'pkg')] : undefined,
            description: c.desc, // found by what it does too (memory: `runtime stats`)
            group: c.group,
            action: /</.test(c.args) ? 'fill in' : 'run',
            run: () => {
              if (/</.test(c.args)) {
                setLine(c.name + ' ');
                setPage('console');
              } else void act(c.name, c.desc);
            },
          }),
        ),
      {
        id: 'docs',
        label: 'Documentation',
        description: 'The manual on the site, for this version',
        group: 'Paperboat',
        shortcut: 'F1',
        icon: 'question',
        run: openDocs,
      },
      {
        id: 'about',
        label: 'About Paperboat',
        description: 'The version, what it is made with, and the licences',
        group: 'Paperboat',
        icon: 'mark-paperboat',
        run: openAbout,
      },
      ...shot.commands.map(
        (c): SearchItem => ({
          id: c.id,
          label: c.label,
          group: 'Paperboat',
          shortcut: c.shortcut,
          icon: c.icon,
          disabled: c.enabled === false,
          run: () => c.run(),
        }),
      ),
    ],
    [state.commands, pages.length, act, about, shot.commands],
  );

  useEffect(() => {
    const onKey = (e: KeyboardEvent) => {
      if (chordMatches(SEARCH_KEY, e)) {
        e.preventDefault();
        setSearch(s => !s);
      } else if (chordMatches(SETTINGS_KEY, e)) {
        e.preventDefault();
        setSettings('general');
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
  }, [pages, about]);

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
          <div className="launcher-hub-slot">
            <HubButton
              hub={toKitHub(scope, connectivity, localHubMissing, localHubNotHub, authRequired)}
              recentHubs={toRecentHubItems(recentHubs)}
              managerOpen={hubManagerOpen}
              expanded={hubManagerOpen}
              missing={scope.kind === 'local' && (localHubMissing || localHubNotHub)}
              onClick={() => setHubManagerOpen(o => !o)}
              onSelectRecent={item => {
                const entry = recentHubs.find(r =>
                  r.kind === 'local' ? `local:${r.id}:${r.path}` === item.id : `remote:${r.url}` === item.id,
                );
                if (entry) void connectRecent(entry);
              }}
            />
          </div>
          <span className="bend">
            {page === 'apps' && <VersionButton about={about} looked={updates.looked} onChannel={openChannel} onCheck={checkUpdates} />}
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
              onOpenHubs={() => setHubManagerOpen(true)}
            />
          )}
          {page === 'runtimes' && <Runtimes client={client} act={act} show={show} want={want} onOpenHubs={() => setHubManagerOpen(true)} />}
          {page === 'console' && <Console client={client} line={line} onLine={setLine} onOpenHubs={() => setHubManagerOpen(true)} />}
        </main>

        {hubManagerOpen && (
          <HelpScope id={HELP.hubs}>
            <Dialog
              help={HELP.hubs}
              title="Hubs"
              className="tall hubs-dialog frame"
              focus={HUBS_FOCUS}
              onClose={() => setHubManagerOpen(false)}
            >
              <Hubs show={show} onClose={() => setHubManagerOpen(false)} />
            </Dialog>
          </HelpScope>
        )}

        {search && (
          <HelpScope id={HELP.search}>
            <Search items={items} placeholder="Run a command or go to a page" onClose={() => setSearch(false)} />
          </HelpScope>
        )}
        {aboutOpen && (
          <HelpScope id={HELP.about}>
            <About
              app="paperboat"
              role="Apps, runtimes and every command, on your computer"
              version={about?.paperboat ?? '…'}
              info={
                about
                  ? `Launcher ${PAPERBOAT_VERSION} · CLI ${about.paperboat} · paperboatd ${about.daemon?.version ?? 'not running'}`
                  : `Launcher ${PAPERBOAT_VERSION}`
              }
              repo="paperboatlab/paperboat"
              credits={OWN}
              kit={KIT}
              onCheckUpdates={checkUpdates}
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
                {id: 'general', label: 'General', icon: 'settings-gear', body: <GeneralSettings settings={shared} set={set} />},
                {
                  id: 'launcher',
                  label: 'Launcher',
                  icon: 'mark-paperboat',
                  body: (
                    <>
                      <AppSettings app="launcher" settings={shared} set={set} />
                      <SettingsSection title="Updates">
                        <SettingRow
                          label="Update channel"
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
        {details && (
          <Dialog
            help={HELP.details}
            title={details.title}
            tags={['nothing was changed']}
            wide
            onClose={() => setDetails(null)}
            actions={<Key onClick={() => setDetails(null)}>Close</Key>}
          >
            <pre className="screen">{details.text}</pre>
          </Dialog>
        )}
        {shot.element}
        <Toasts toasts={toasts} onDismiss={dismiss} />
      </div>
    </DocsScope>
  );
}
