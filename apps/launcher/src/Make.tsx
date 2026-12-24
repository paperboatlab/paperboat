// Make a package… in the Launcher: source selection and host commands live here; the kit owns the
// file list, dry-run preview, package lifecycle and its result actions (paperboat#259, UI issue #222).

import {useCallback, useEffect, useMemo, useRef, useState, type ReactNode} from 'react';
import {quoteWord as q, type Client, type Job} from '@paperboat/client/browser';
import {HelpScope, Key, Select, kitToast} from '@paperboatlab/ui';
import {MakePackage, type MakeCalls, type MakePackageShow} from '@paperboatlab/ui/packages';
import {useStore} from '@paperboat/client/react';
import type {Show} from './act.ts';
import {bridge} from './bridge.ts';
import {detailsAction, expectEvent, forgetEvent} from './notes.ts';
import {HELP, cliHelp, toast} from './docs.ts';
import {makeFeedback, type MakeFeedbackFailure, type MakeFeedbackPackage} from './makeFeedback.ts';
import {ignorePackageFromSelectedHub, makeCommand, sourcePaths} from './makePackage.ts';
import {useHubScope} from './hubScope.tsx';
import {HUB_LIST} from './hubScopeModel.ts';

/** `hub list` (Malachite's): the hubs this computer knows. */
type Hub = {id: string; name: string; path: string; missing?: boolean};
/** `package make --dry-run --json`. */
type Dry = {
  name: string;
  folder: string;
  files: {file: string; kind: string | null; label: string | null; by: string | null}[];
  addons: {kind: string; name: string; files: string[]}[];
  version?: string;
  installed?: {hub?: string | null} | null;
};
type Source = {root: string; paths: string[]; hub: Hub | null};
type OperationFailure = MakeFeedbackFailure & {job: Job};
type OperationFailureInput = Omit<MakeFeedbackFailure, 'error'>;

const FOLDER_KEY = 'paperboat.make.folder'; // the last folder made into: a convenience of this computer only

export function MakeDialog({
  client,
  show,
  onShow,
  onClose,
}: {
  client: Client;
  show: Show;
  onShow: (name: string) => void;
  onClose: () => void;
}) {
  const {scope, localClient} = useHubScope();
  const apps = useStore(client, s => s.apps);
  const [hubs, setHubs] = useState<Hub[]>([]);
  const [source, setSource] = useState<Source | null>(null);
  const pendingFailure = useRef<OperationFailure | null>(null);
  const outputHub = useRef<string | undefined>(undefined);
  const lastDry = useRef<Dry | null>(null);
  const packageInfo = useRef<MakeFeedbackPackage | undefined>(undefined);
  const lastProgress = useRef('');
  const lastInstalledCount = useRef<number | undefined>(undefined);
  const lastPackLine = useRef('');
  const installToast = useRef<number | undefined>(undefined);

  const read = useCallback(
    async (dir: string, from: Hub | null) => {
      const j = await client.run(`package make ${q('package')} ${q(dir)} --dry-run`);
      if (j.state !== 'done')
        return void show({...toast('launcher.msg.folder-unreadable', {folder: dir, error: j.error ?? ''}), ...cliHelp(j)});
      const dry = j.result as Dry;
      setSource({root: dir, paths: sourcePaths(dry, dir, !!from), hub: from});
    },
    [client, show],
  );

  useEffect(() => {
    void localClient.run(HUB_LIST).then(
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
  }, [localClient, scope, read]);

  const run = useCallback(
    async (line: string, onLine?: (line: string) => void, text = false) => {
      if (!onLine) return client.run(line, {text});
      const previous = client.getState().jobs.reduce((last, job) => Math.max(last, job.id), 0);
      let id = 0;
      let seen = 0;
      const pump = () => {
        if (!id) return;
        const job = client.getState().jobs.find(x => x.id === id);
        while (job && seen < job.output.length) onLine(job.output[seen++]);
      };
      const stop = client.subscribe(pump);
      const pending = client.run(line, {text});
      id =
        client
          .getState()
          .jobs.filter(job => job.id > previous && job.line === line)
          .at(-1)?.id ?? 0;
      pump();
      try {
        return await pending;
      } finally {
        stop();
      }
    },
    [client],
  );

  const showKit = useCallback<MakePackageShow>(
    item => {
      const notice = makeFeedback(item, {
        package: packageInfo.current,
        failure: pendingFailure.current ?? undefined,
        progress: lastProgress.current,
        installedCount: lastInstalledCount.current,
        packLine: lastPackLine.current,
      });
      const failure = notice.failure ? pendingFailure.current : null;
      const details = failure?.job.error ? detailsAction({title: failure.title, text: failure.job.error}) : [];
      const shown = show({
        ...kitToast(notice.id, notice.params),
        ...notice.metadata,
        ...(failure ? cliHelp(failure.job) : {}),
        ...(details.length ? {actions: [...(notice.metadata.actions ?? []), ...details]} : {}),
      });
      if (failure) pendingFailure.current = null;
      if (notice.id === 'kit.msg.package-making' && item.state === 'working') installToast.current = shown;
      if (
        notice.id === 'kit.msg.package-installed' ||
        notice.id === 'kit.msg.package-not-installed' ||
        notice.id === 'kit.msg.package-no-addon'
      )
        installToast.current = undefined;
      return shown;
    },
    [show],
  );

  const calls = useMemo<MakeCalls>(() => {
    const fail = (job: Job, failure?: OperationFailureInput) => {
      if (job.state === 'failed') {
        if (failure) pendingFailure.current = {job, ...failure, error: job.error ?? 'failed'};
        throw new Error(job.error ?? 'failed');
      }
      return job;
    };
    return {
      make: async request => {
        const job = fail(
          await run(makeCommand(request, source?.root ?? '', source?.hub?.path)),
          request.dry ? undefined : {kind: 'make', title: `${request.name} can't be made`, name: request.name},
        );
        const dry = job.result as Dry;
        if (!request.dry) {
          outputHub.current = request.to ? undefined : source?.hub?.path;
          const addons = dry.addons ?? lastDry.current?.addons ?? [];
          const kinds = new Set((lastDry.current?.addons ?? []).map(addon => addon.kind)).size;
          const count = addons.length || kinds;
          packageInfo.current = {
            name: request.name,
            version: dry.version,
            place: request.to ? dry.folder : source?.hub ? `${source.hub.name}/packages/${request.name}` : dry.folder,
            file: `${request.name}${dry.version ? `-${dry.version}` : ''}.pbpkg`,
            count: `${count} app package${count === 1 ? '' : 's'}`,
          };
        }
        if (request.dry) lastDry.current = dry;
        return ignorePackageFromSelectedHub(dry, request.dry ? source?.hub?.name : undefined) as Awaited<ReturnType<MakeCalls['make']>>;
      },
      install: async (folder, onLine) => {
        const hub = outputHub.current;
        const line = `package install --from ${q(folder)}${hub ? ` --hub ${q(hub)}` : ''}`;
        const toastId = installToast.current;
        if (toastId !== undefined) {
          expectEvent(toastId, line);
          setTimeout(() => forgetEvent(toastId), 3000);
        }
        lastProgress.current = '';
        lastInstalledCount.current = undefined;
        const job = fail(
          await run(line, line => {
            lastProgress.current = line;
            onLine(line);
          }),
          {
            kind: 'install',
            title: `${packageInfo.current?.name ?? folder} couldn't be installed`,
            name: packageInfo.current?.name ?? folder,
          },
        );
        const result = job.result as {installed?: unknown[]} | null;
        lastInstalledCount.current = Array.isArray(result?.installed) ? result.installed.length : undefined;
        return lastInstalledCount.current;
      },
      pack: async (folder, to) => {
        const line = `package pack ${q(folder)} --to ${q(to)}`;
        lastPackLine.current = '';
        const job = fail(await run(line, undefined, true), {
          kind: 'pack',
          title: `Saving ${packageInfo.current?.file ?? folder}`,
          name: packageInfo.current?.name ?? folder,
        });
        lastPackLine.current = String(job.result ?? '').trim();
        return lastPackLine.current;
      },
      openPackages: async () => onShow(packageInfo.current?.name ?? ''),
    };
  }, [onShow, run, source]);

  const labels = useMemo(() => Object.fromEntries(apps.map(app => [app.name, app.label])), [apps]);
  const pickFiles = async () => {
    const dir = await bridge().pickFolder('A folder with your files');
    if (dir) await read(dir, null);
  };
  const sourceSlot: ReactNode = (
    <>
      {hubs.length > 0 && (
        <Select
          label="Hub"
          size="sm"
          value={source?.hub?.id ?? ''}
          options={[{value: '', label: source?.hub ? 'A folder' : 'A hub…'}, ...hubs.map(h => ({value: h.id, label: h.name}))]}
          onChange={v => {
            const hub = hubs.find(h => h.id === v);
            if (hub) void read(hub.path, hub);
            else setSource(null);
          }}
        />
      )}
      <Key size="sm" kind="quiet" onClick={() => void pickFiles()}>
        Choose a folder…
      </Key>
      {source && !source.hub && <small className="make-source">{source.root}</small>}
    </>
  );

  return (
    <HelpScope id={HELP['make-package']}>
      <MakePackage
        paths={source?.paths ?? []}
        root={source?.root ?? ''}
        hub={source?.hub?.name}
        source={sourceSlot}
        lead="Pick files from a hub or a folder. Your apps say which files they can use."
        apps={labels}
        calls={calls}
        show={showKit}
        pickFolder={title => bridge().pickFolder(title)}
        folderKey={FOLDER_KEY}
        onClose={onClose}
      />
    </HelpScope>
  );
}
