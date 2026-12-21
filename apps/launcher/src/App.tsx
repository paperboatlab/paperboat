// The Launcher (agent-docs/rebrand/apps/launcher): the bar, the rail (Apps, Stations when an app adds
// them, Packages, Runtimes, Hubs when Malachite adds them, Console), the pages, Ctrl+K over the whole registry. A view of
// @paperboat/client: every key runs a command line, the CLI's own words.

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
  Pill,
  Rail,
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
  readStored,
  useScale,
  useTheme,
  useToasts,
  writeStored,
  type RailItem,
  type Credit,
  type SearchItem,
} from '@paperboatlab/ui';
import type {Client} from '@paperboat/client/browser';
import {useStore} from '@paperboat/client/react';
import type {Goto} from '../electron/bridge.ts';
import {makeAct} from './act.ts';
import {bridge} from './bridge.ts';
import {Apps} from './Apps.tsx';
import {useUpdates} from './Updates.tsx';
import type {AutoUpdate} from './update.ts';
import {useSettings, type LoadedSettings} from '@paperboatlab/ui/workspace';
import {useScreenshot} from '@paperboatlab/ui/annotate';
import {settingsIO} from './bridge.ts';
import {Console} from './Console.tsx';
import {Hubs} from './Hubs.tsx';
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

type Page = 'apps' | 'stations' | 'packages' | 'runtimes' | 'hubs' | 'console';
const isPage = (v: unknown): v is Page => ['apps', 'stations', 'packages', 'runtimes', 'hubs', 'console'].includes(v as string);
// Packages took Toolkits' place (pb#258): an old `--page toolkits` lands there
const pageOf = (v: string | undefined) => (v === 'toolkits' ? 'packages' : v);
// `paperboat launcher --page <page> [--runtime <name>]`: the query of a new window (electron/main.ts)
const query = new URLSearchParams(location.search);
const first: Goto = {page: pageOf(query.get('page') ?? 'apps')!, runtime: query.get('runtime') ?? undefined};
const isBool = (v: unknown): v is boolean => typeof v === 'boolean';

export function App({client, settings: loaded}: {client: Client; settings: LoadedSettings}) {
  const state = useStore(client, s => s);
  // every app's settings ($PAPERBOAT_HOME/settings.json through the kit's schema), live: a change anywhere shows here
  const [shared, set] = useSettings(settingsIO, loaded);
  useTheme(shared.theme);
  useScale(shared.scale);
  const auto = shared['launcher.updates'] as AutoUpdate;
  const [wide, setWide] = useState(() => readStored('paperboat.launcher.rail.wide', isBool) ?? false);
  const [page, setPage] = useState<Page>(isPage(first.page) ? first.page : 'apps');
  const [want, setWant] = useState<Goto>(first); // the runtime Runtimes opens on, from the same command line
  const [search, setSearch] = useState(false);
  const [line, setLine] = useState<string | null>(null); // a command for the Console to fill in
  const [about, setAbout] = useState<{paperboat: string; channel: string; daemon: {version: string} | null} | null>(null);
  const [aboutOpen, setAboutOpen] = useState(false);
  const [settings, setSettings] = useState<string | null>(null); // the page Settings is open on
  const notes = useToasts();
  const {toasts, show, dismiss} = notes;
  const act = useMemo(() => makeAct(client, show), [client, show]);
  useEffect(() => writeStored('paperboat.launcher.rail.wide', wide), [wide]);

  useEffect(() => {
    // the cards at once from what was kept, then the apps' releases asked of GitHub again: a release since the last ask shows (pb#599)
    void client.refresh({runtimes: true}).then(() => client.refresh({check: true}));
    const stop = client.watch();
    // instances follow the events, every list a job's end; sessions end on their own (an app's last window closed), so
    // the lists are read again now and then besides (pb#172)
    const t = setInterval(() => void client.refresh({instances: true}), 30_000);
    return () => (stop(), clearInterval(t));
  }, [client]);
  // paperboatd: a failure when it stops answering, the same toast turns done when it answers again
  const daemon = state.errors.runtimes ?? state.errors.instances;
  const daemonNote = useRef<number | undefined>(undefined);
  useEffect(() => {
    if (daemon) daemonNote.current = show({id: daemonNote.current, ...toast('launcher.msg.daemon-silent', {error: daemon})});
    else if (daemonNote.current !== undefined) {
      show({id: daemonNote.current, ...toast('launcher.msg.daemon-back')});
      daemonNote.current = undefined;
    }
  }, [daemon, show]);
  const loadAbout = useCallback(
    () => void client.run('about').then(j => j.state === 'done' && setAbout(j.result as typeof about)),
    [client],
  );
  useEffect(loadAbout, [loadAbout]);
  const shownNow = useRef(toasts);
  shownNow.current = toasts;
  const shown = useCallback((id: number) => shownNow.current.some(t => t.id === id), []);
  const updates = useUpdates({
    client,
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
  }, [state.events, show]);
  // what the main process says: a results file it couldn't open (electron/results.ts)
  useEffect(() => bridge().onSay((id, values) => void show(toast(id as MessageId, values))), [show]);
  // a second `paperboat launcher --page …`: the running Launcher goes there
  useEffect(() => bridge().onSessions(() => void client.refresh()), [client]);
  useEffect(
    () =>
      bridge().onGoto(to => {
        if (!to.page) return;
        const p = pageOf(to.page);
        if (isPage(p)) setPage(p), setWant(to);
      }),
    [],
  );

  const stations = state.commands.some(c => c.group === 'Stations');
  const hubs = state.commands.some(c => c.group === 'Hubs'); // no Malachite, no hub
  const base: RailItem[] = [
    {id: 'apps', label: 'Apps', icon: 'a-apps', count: state.sessions.length ? 'live' : undefined},
    ...(stations ? [{id: 'stations', label: 'Stations', icon: 'a-stations'} as RailItem] : []),
    {id: 'packages', label: 'Packages', icon: 'a-toolkits'},
    {id: 'runtimes', label: 'Runtimes', icon: 'a-runtimes', count: state.instances.length || undefined},
    ...(hubs ? [{id: 'hubs', label: 'Hubs', icon: 'mark-malachite'} as RailItem] : []),
    {id: 'console', label: 'Console', icon: 'a-console'},
  ];
  const pages = base.map((p, i) => ({...p, keys: `Alt ${i + 1}`}));
  const checkUpdates = () => void updates.check(true);
  const openAbout = () => (loadAbout(), setAboutOpen(true));
  const openDocs = () => bridge().openDocs(about?.paperboat ?? PAPERBOAT_VERSION);

  // Screenshot and annotate (the kit's, in Ctrl K): the window to the clipboard or annotated; no folder to save into. It
  // never asks: main grants this window its own capture with no picker (displayMedia.ts), and the dialog says so
  const shot = useScreenshot({app: 'paperboat', menu: 'launcher', group: 's', notify: notes.show, asks: false});
  useShortcuts(shot.commands);

  // Ctrl+K: every command of the registry. One with nothing to fill in runs; else the Console gets it.
  const items: SearchItem[] = useMemo(
    () => [
      ...pages.map(p => ({
        id: `go:${p.id}`,
        label: `Go to ${p.label}`,
        group: 'Pages',
        shortcut: p.keys,
        icon: p.icon,
        run: () => setPage(p.id as Page),
      })),
      ...state.commands
        .filter(c => !c.tui)
        .map(
          (c): SearchItem => ({
            id: c.id,
            label: c.name + (c.args ? ` ${c.args}` : ''),
            detail: c.desc,
            group: c.group,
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
        detail: 'The manual on the site, for this version',
        group: 'Paperboat',
        shortcut: 'F1',
        icon: 'question',
        run: openDocs,
      },
      {id: 'about', label: 'About Paperboat', group: 'Paperboat', icon: 'mark-paperboat', run: openAbout},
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
      } else if (e.altKey && /^[1-6]$/.test(e.key) && pages[+e.key - 1]) {
        if (dialogOpen()) return; // the page waits behind it, as the kit's own keys do
        e.preventDefault();
        setPage(pages[+e.key - 1].id as Page);
      }
    };
    addEventListener('keydown', onKey);
    return () => removeEventListener('keydown', onKey);
  }, [pages, about]);

  const running = state.instances.filter(l => l.state === 'running' || l.state === 'starting').length;
  return (
    <DocsScope docs={docsAt()}>
      <div className="win frame">
        <header className="bar">
          <span className="launcher-logo">
            <PaperboatLogo />
            <Icon name="mark-paperboat" className="launcher-logo-small" label="Paperboat" />
          </span>
          <span className="bend">
            {page === 'apps' && (
              <>
                {about && (
                  <span className="tag launcher-version">
                    paperboat {about.paperboat} · {about.channel}
                  </span>
                )}
                <Key
                  className="launcher-update"
                  icon="cloud-download"
                  title="Check for updates"
                  aria-label="Check for updates"
                  onClick={checkUpdates}
                >
                  <span>Check for updates</span>
                </Key>
              </>
            )}
            <span id="page-keys" className="page-keys" />
            {page === 'runtimes' && <Pill state={running ? 'live' : 'idle'} label={running ? `${running} running` : 'nothing running'} />}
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

        <main className="pages" data-help={HELP[page]}>
          {page === 'apps' && (
            <Apps
              client={client}
              act={act}
              show={show}
              want={want}
              channel={about?.channel ?? ''}
              onPackage={name => (setPage('packages'), setWant({page: 'packages', package: name}))}
            />
          )}
          {page === 'stations' && <Stations client={client} act={act} />}
          {page === 'packages' && (
            <Packages
              client={client}
              show={show}
              act={act}
              want={want}
              onApp={name => (setPage('apps'), setWant({page: 'apps', app: name}))}
            />
          )}
          {page === 'runtimes' && <Runtimes client={client} act={act} show={show} want={want} />}
          {page === 'hubs' && hubs && <Hubs client={client} act={act} show={show} />}
          {page === 'console' && <Console client={client} line={line} onLine={setLine} />}
        </main>

        {search && (
          <HelpScope id={HELP.search}>
            <Search
              items={items}
              scopes={['All', 'Pages', ...new Set(state.commands.filter(c => !c.tui).map(c => c.group))]}
              placeholder="Run a command or go to a page"
              onClose={() => setSearch(false)}
            />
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
                            onChange={ch => void act(`channel ${ch}`, `Channel ${ch}`, {quiet: true}).then(loadAbout)}
                          />
                        </SettingRow>
                        <SettingRow
                          label="Version"
                          hint={about ? `paperboat ${about.paperboat} · paperboatd ${about.daemon?.version ?? 'not running'}` : undefined}
                        >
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
