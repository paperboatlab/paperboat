// Make a package… (paperboat#259, P7): the Packages bar's key opens the kit's MakePackageDialog. The files come from a
// hub (`hub list`, when Malachite is installed) or a folder you choose, each with what takes it, as
// `paperboat package make --dry-run` says: Paperboat knows no file types, every app and runtime declares its own. Make
// runs `package make`, then `package install` when Install it for me now is on; one toast says how it went, with Show in
// Packages and Save as .pbpkg… (`package pack`).

import {useEffect, useMemo, useState} from 'react';
import {HelpScope, Key, Select, kitToast} from '@paperboatlab/ui';
import {MakePackageDialog, defaultLicence, type MakeBecomes, type MakeFile} from '@paperboatlab/ui/packages';
import {quoteWord as q, type Client, type PackageStatus} from '@paperboat/client/browser';
import {useStore} from '@paperboat/client/react';
import type {Act, Show} from './act.ts';
import {bridge} from './bridge.ts';
import {detailsAction, expectEvent, settle} from './notes.ts';
import {HELP, cliHelp, toast} from './docs.ts';
import {useHubScope} from './hubScope.tsx';

/** `hub list --json` (Malachite's): the hubs this computer knows. */
type Hub = {id: string; name: string; path: string; missing?: boolean};
/** `package make --dry-run --json` */
type Dry = {
  name: string;
  folder: string;
  files: {file: string; kind: string | null; label: string | null; by: string | null}[];
  addons: {kind: string; name: string; files: string[]}[];
};
type File = MakeFile & {abs: string; kind: string | null; by: string | null};

const FOLDER_KEY = 'paperboat.make.folder'; // the last folder made into: a convenience of this computer only
const remembered = () => {
  try {
    return localStorage.getItem(FOLDER_KEY) || undefined;
  } catch {
    return undefined;
  }
};
const remember = (f: string) => {
  try {
    localStorage.setItem(FOLDER_KEY, f);
  } catch {}
};
const base = (p: string) => p.slice(p.lastIndexOf('/') + 1);
const ext = (p: string) => /\.[^./]+$/.exec(p)?.[0] ?? '';
/** A name the CLI takes for a package (a-z, 0-9 and -): what the preview is asked with until yours is one. */
const packageName = (n: string) => (/^[a-z0-9][a-z0-9-]*$/.test(n) ? n : 'package');
const fromIndex = (source: string) =>
  source.startsWith('index:') ? source.slice(6, source.indexOf(' ') < 0 ? undefined : source.indexOf(' ')) : '';

export function MakeDialog({
  client,
  status,
  act,
  show,
  onShow,
  onClose,
}: {
  client: Client;
  status: PackageStatus;
  act: Act;
  show: Show;
  onShow: (name: string) => void;
  onClose: () => void;
}) {
  const {scope, localClient} = useHubScope();
  const apps = useStore(client, s => s.apps);
  const [hubs, setHubs] = useState<Hub[]>([]);
  const [hub, setHub] = useState<Hub | null>(null); // the files are a hub's
  const [source, setSource] = useState(''); // the folder the files are in (a hub's, or one chosen)
  const [files, setFiles] = useState<File[]>([]);
  const [name, setName] = useState('');
  const [preview, setPreview] = useState<Dry | null>(null);
  const [licence, setLicence] = useState<string | null>(null); // null: what the kinds start with
  const [where, setWhere] = useState<'hub' | 'folder'>(scope.kind === 'local' ? 'hub' : 'folder');
  const [folder, setFolder] = useState(remembered);
  const [installNow, setInstallNow] = useState(true);
  const [busy, setBusy] = useState(false);

  useEffect(() => {
    void localClient.run('hub list').then(
      j => {
        if (j.state !== 'done') return;
        const rows = (j.result as Hub[]).filter(h => !h.missing);
        setHubs(rows);
        if (scope.kind === 'local') {
          const active = rows.find(r => r.id === scope.hub.id);
          if (active) void read(active.path, active);
        }
      },
      () => {},
    );
  }, [localClient, scope]);

  const read = async (dir: string, from: Hub | null) => {
    const j = await client.run(`package make ${q(packageName(name))} ${q(dir)} --dry-run`);
    if (j.state !== 'done')
      return void show({...toast('launcher.msg.folder-unreadable', {folder: dir, error: j.error ?? ''}), ...cliHelp(j)});
    const d = j.result as Dry;
    setHub(from), setSource(dir), setWhere(from ? 'hub' : 'folder');
    // a hub's own packages/ aren't files to make from again (review of #339)
    const mine = from ? d.files.filter(f => !f.file.startsWith(`${dir}/packages/`)) : d.files;
    setFiles(
      mine.map(f => ({
        path: f.file.startsWith(`${dir}/`) ? f.file.slice(dir.length + 1) : f.file,
        abs: f.file,
        takes: f.label,
        chosen: !!f.kind,
        kind: f.kind,
        by: f.by,
      })),
    );
  };
  /** Back to a folder of your own: nothing chosen yet. */
  const noHub = () => (setHub(null), setSource(''), setFiles([]), setWhere('folder'));
  const chosen = files.filter(f => f.chosen && f.takes);

  // what it becomes: the add-ons make would write, named as it names them (a runtime's: MyTools)
  useEffect(() => {
    if (!chosen.length) return void setPreview(null);
    const t = setTimeout(
      () =>
        void client
          .run(`package make ${q(packageName(name))} ${chosen.map(f => q(f.abs)).join(' ')} --dry-run`)
          .then(j => j.state === 'done' && setPreview(j.result as Dry)),
      250,
    );
    return () => clearTimeout(t);
  }, [client, name, chosen.map(f => f.abs).join('\n')]);

  const label = (by: string | null) => {
    if (!by) return '';
    const [what, who] = by.split(' ');
    return what === 'app' ? (apps.find(a => a.name === who)?.label ?? who) : (who ?? by);
  };
  const becomes: MakeBecomes[] = useMemo(
    () =>
      (preview?.addons ?? []).map(x => {
        const of = files.filter(f => x.files.includes(f.abs)),
          first = of[0];
        const exts = new Set(of.map(f => ext(f.path)));
        return {
          goesTo: `${first?.takes ?? x.kind}${first?.by ? ` · ${label(first.by)}` : ''}`,
          name: x.name || x.files.map(base).join(', '),
          from: of.length > 1 && exts.size === 1 ? `${of.length} ${[...exts][0]}` : of.map(f => base(f.path)).join(', '),
        };
      }),
    [preview, files, apps],
  );
  const kinds = [...new Set(chosen.map(f => f.kind!).filter(Boolean))];
  const lic = licence ?? defaultLicence(kinds);
  const other = status.packages.find(p => p.name === name && !(hub && p.hub?.id === hub.id));
  const taken = other ? fromIndex(other.source) || (other.hub ? `hub ${other.hub.name}` : other.source) : undefined;

  const pickFiles = async () => {
    const dir = await bridge().pickFolder('A folder with your files');
    if (dir) await read(dir, null);
  };
  const pickOut = async () => {
    const dir = await bridge().pickFolder('Where to make the package');
    if (dir) setFolder(dir), setWhere('folder');
  };

  const make = async () => {
    const inHub = where === 'hub' && hub;
    const dir = inHub ? `${hub.path}/packages/${name}` : `${folder}/${name}`;
    const place = inHub ? `${hub.name}/packages/${name}` : dir;
    // one add-on per kind, as make writes them (not the preview's, which may not be back yet)
    const n = kinds.length,
      addons = `${n} app package${n === 1 ? '' : 's'}`;
    const line = `package make ${q(name)} ${chosen.map(f => q(f.abs)).join(' ')} ${inHub ? `--hub ${q(hub.path)}` : `--to ${q(folder!)}`} --license ${q(lic)}`;
    setBusy(true);
    const id = show({...toast('launcher.msg.command-running', {title: `Making ${name}`, line}), state: 'working'});
    const job = await client.run(line, {text: true});
    setBusy(false);
    if (job.state === 'failed') {
      const why = job.error ?? '';
      return void show({
        id,
        ...kitToast('kit.msg.package-not-made', {name, error: why.split('\n')[0]}),
        ...cliHelp(job),
        actions: detailsAction({title: `${name} can't be made`, text: why}),
      });
    }
    if (!inHub) remember(folder!);
    onClose();
    const save = async () => {
      const to = await bridge().pickFolder(`Save ${name}-0.1.0.pbpkg in…`);
      if (to) await act(`package pack ${q(dir)} --to ${q(to)}`, `Saving ${name}-0.1.0.pbpkg`);
    };
    const keys = [
      {label: 'Show in Packages', run: () => onShow(name)},
      {label: 'Save as .pbpkg…', run: () => void save()},
    ];
    if (!installNow)
      return void show({id, ...kitToast('kit.msg.package-made', {name: `${name} 0.1.0`, place, count: addons}), actions: keys});
    const install = `package install --from ${q(dir)}${inHub ? ` --hub ${q(hub.path)}` : ''}`;
    show({id, ...kitToast('kit.msg.package-making', {name, place}), state: 'working'});
    expectEvent(id, end =>
      end.failed
        ? {
            ...kitToast('kit.msg.package-not-installed', {name: `${name} 0.1.0`, place, error: end.detail}),
            actions: [...keys, ...(end.why ? detailsAction({title: end.title, text: end.why}) : [])],
          }
        : {...kitToast('kit.msg.package-installed', {name: `${name} 0.1.0`, place, count: addons}), actions: keys},
    );
    settle(id, await client.run(install, {text: true}), show, `Installing ${name}`);
  };

  return (
    <HelpScope id={HELP['make-package']}>
      <MakePackageDialog
        launcher
        files={files}
        onToggle={p => setFiles(fs => fs.map(f => (f.path === p ? {...f, chosen: !f.chosen} : f)))}
        from={
          <>
            {hubs.length > 0 && (
              <Select
                label="Hub"
                size="sm"
                value={hub?.id ?? ''}
                options={[{value: '', label: hub ? 'A folder' : 'A hub…'}, ...hubs.map(h => ({value: h.id, label: h.name}))]}
                onChange={v => {
                  const h = hubs.find(x => x.id === v);
                  if (h) void read(h.path, h);
                  else noHub();
                }}
              />
            )}
            <Key size="sm" kind="quiet" onClick={() => void pickFiles()}>
              Choose a folder…
            </Key>
            {source && !hub && <small className="make-source">{source}</small>}
          </>
        }
        name={name}
        onName={setName}
        taken={taken}
        becomes={becomes}
        licence={lic}
        onLicence={setLicence}
        hub={hub?.name}
        where={where}
        onWhere={setWhere}
        folder={folder}
        onPickFolder={() => void pickOut()}
        installNow={installNow}
        onInstallNow={setInstallNow}
        busy={busy}
        onMake={() => void make()}
        onClose={onClose}
      />
    </HelpScope>
  );
}
