// Ctrl K: the Launcher's own rows (searchItems.ts) and, from Paperboat's list, the apps, the examples and what is not
// installed, with the window that installs it (the kit's usePaperboatRows). It is there while the search is closed too:
// the list is read once and then follows paperboatd. App.tsx keys it by the hub, so no hub shows another's list.
import {useCallback, useState} from 'react';
import {
  ExampleOffer,
  HelpScope,
  Search,
  offeredAddons,
  offeredVersion,
  usePaperboatRows,
  type OfferedAddon,
  type SearchItem,
} from '@paperboatlab/ui';
import {quoteWord as q, type IndexPackage, type Job} from '@paperboat/client/browser';
import {useStore} from '@paperboat/client/react';
import {openApp, reopen, start} from './Apps.tsx';
import {askForApp} from './ExampleApp.tsx';
import type {Show} from './act.ts';
import {HELP, toast} from './docs.ts';
import {listen} from './listen.ts';
import {expectEvent, settle} from './notes.ts';
import {useHubScope} from './hubScope.tsx';
import {FIRST_STEPS} from './searchItems.ts';

const opened = (example: string) => ({app: '', project: '', example});

export function LauncherSearch({
  open,
  items,
  show,
  onApps,
  onClose,
}: {
  open: boolean;
  items: SearchItem[];
  show: Show;
  /** The Apps page, at that app's card. */
  onApps: (app: string) => void;
  onClose: () => void;
}) {
  const {client, scope, localHubMissing, connectivity} = useHubScope();
  const apps = useStore(client, s => s.apps);
  const remote = scope.kind === 'remote';
  const [example, setExample] = useState<{id: string; name: string; pkg: string; version?: string; adds?: OfferedAddon[]}>();

  const plan = (pkg: string) => client.query(`package install ${q(pkg)} --dry-run`);
  // as the Packages page installs: the toast ends as paperboatd's event says
  const install = async (pkg: string, version = '') => {
    // by its label, as the copies of the indexes here say it
    const label = await client.query('package search --kept').then(
      rows => (rows as IndexPackage[]).find(r => r.name === pkg && !r.shadowed)?.label,
      () => '',
    );
    const line = `package install ${q(version ? `${pkg}@${version}` : pkg)}`,
      title = `Installing ${label || pkg}`;
    const id = show({...toast('launcher.msg.command-running', {title, line}), state: 'working'});
    expectEvent(id, line);
    const job = await new Promise<Job>(onDone => void client.run(line, {text: true, onDone})); // not the lists read after it
    settle(id, job, show, title);
    if (job.state === 'failed') throw new Error(job.error || 'failed');
  };
  const more = usePaperboatRows({
    app: 'launcher',
    launcher: true,
    guest: remote ? {apps: apps.map(a => a.name)} : undefined,
    read: () => (remote && connectivity !== 'available' ? Promise.reject(new Error('not connected')) : client.query('list')),
    listen: useCallback(on => listen(client, on), [client]),
    searching: open,
    plan,
    install,
    show: () => {}, // the toast of the install says it
    openApp: name => void openApp(apps.find(a => a.name === name) ?? {name, label: name}, {client, scope, localHubMissing, show}),
    showApps: onApps,
    openExample: id => void start(client, show, opened(id), id),
    offerExample: ({id, name, package: pkg}) => {
      setExample({id, name, pkg});
      const said = (p: unknown) => setExample(x => (x?.id === id ? {...x, version: offeredVersion(p), adds: offeredAddons(p)} : x));
      plan(pkg).then(said, () => said(undefined));
    },
  });

  return (
    <>
      {open && (
        <HelpScope id={HELP.search}>
          <Search items={[...items, ...more.items]} app="launcher" start={FIRST_STEPS} onClose={onClose} />
        </HelpScope>
      )}
      {more.offer}
      {example && (
        <ExampleOffer
          {...example}
          adapter={{
            install: () => install(example.pkg, example.version),
            open: async () => {
              const job = await reopen(client, opened(example.id), example.name, show);
              if (askForApp(job, () => void start(client, show, opened(example.id), example.name))) return; // it asks next
              if (job.state === 'failed') throw new Error(job.error || 'failed');
            },
          }}
          onClose={() => setExample(undefined)}
        />
      )}
    </>
  );
}
