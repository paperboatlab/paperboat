// Paperboat's own updates in the Launcher (pb#94, pb#61, pb#63). Check for updates (and Settings' "Check and ask")
// shows the check in words; Update now, the only consent, runs `update --install --yes` (the CLI downloads, checks
// the SHA-256 and installs behind the system's password prompt) with its progress in the same toast; then the
// restart prompt. A restart that ends running work (paperboatd's instances, the apps' windows) says what first.
import {useCallback, useEffect, useRef, useState} from 'react';
import {Dialog, Key, readStored, writeStored} from '@paperboatlab/ui';
import type {Client} from '@paperboat/client/browser';
import {useStore} from '@paperboat/client/react';
import type {Show} from './act.ts';
import {bridge} from './bridge.ts';
import {
  CHECK_EVERY_MS,
  checkError,
  checkOffer,
  checkWords,
  cliBehind,
  endsWords,
  progressWords,
  restartNeeds,
  running,
  type AutoUpdate,
  type Check,
  type Installed,
  type Needs,
  updateLabel,
} from './update.ts';
import {HELP, cliHelp, news, toast} from './docs.ts';
import {PAPERBOAT_REPO, releasePage} from './releasePage.ts';

const INSTALL = 'update --install --yes';
const ASKED = 'paperboat.launcher.updates.later'; // the version "Check and ask" offered: it doesn't ask again
const isString = (v: unknown): v is string => typeof v === 'string';

interface Ask {
  version: string;
  needs: Needs;
}

export function useUpdates({
  client,
  show,
  launcher,
  auto,
  channel,
  cli,
  shown,
  onAbout,
}: {
  client: Client;
  show: Show;
  launcher: string;
  auto: AutoUpdate;
  /** the selected update channel: a change re-checks an offer still on screen (P5) */
  channel?: string;
  /** the version of the CLI on disk, from `about` once it is read (#544) */
  cli?: string;
  /** whether the toast with this id is still on screen */
  shown: (id: number) => boolean;
  onAbout: () => void;
}) {
  const {instances, sessions} = useStore(client, s => s);
  const note = useRef<number | undefined>(undefined);
  const offered = useRef(''); // the version whose restart was offered, so focus doesn't offer it again
  const offerNote = useRef<number | undefined>(undefined); // the toast offering an update, its key bound to one channel's offer
  const [ask, setAsk] = useState<Ask | null>(null);
  const [waiting, setWaiting] = useState<Ask | null>(null);

  // what the restart ends: paperboatd's running instances, and the apps' windows when the Launcher restarts
  const ends = (needs: Needs) => [
    ...(needs.daemon ? endsWords(client.getState().instances, client.getState().sessions) : []),
    ...(needs.launcher ? client.getState().sessions.map(s => `the ${s.app} window on ${s.project}`) : []),
  ];

  const restartNow = useCallback(
    async ({version, needs}: Ask) => {
      setAsk(null);
      setWaiting(null);
      if (needs.daemon) {
        note.current = show({id: note.current, ...toast('launcher.msg.daemon-restarting', {version}), state: 'working'});
        await client.run('daemon stop');
      }
      if (needs.launcher) return bridge().relaunch();
      await client.refresh({runtimes: true}); // starts the new paperboatd
      onAbout();
      note.current = show({id: note.current, ...toast('launcher.msg.daemon-restarted', {version})});
    },
    [client, show, onAbout],
  );

  const restart = useCallback((a: Ask) => (ends(a.needs).length ? setAsk(a) : void restartNow(a)), [restartNow]);

  const offerRestart = useCallback(
    (a: Ask) => {
      offered.current = a.version;
      if (!a.needs.launcher && !a.needs.daemon)
        return void (note.current = show({
          id: note.current,
          ...toast('launcher.msg.update-installed', {version: a.version, restart: null}),
        }));
      note.current = show({
        id: note.current,
        ...toast('launcher.msg.update-installed', {
          version: a.version,
          restart: a.needs.launcher ? 'restart to use it' : 'restart paperboatd to use it',
        }),
        actions: [{label: 'Restart', primary: true, run: () => restart(a)}],
      });
    },
    [show, restart],
  );

  // installed but not running (the terminal's `paperboat update --install`, dnf upgrade): the CLI on disk is newer
  // `again`: Check for updates asked, so it is said though it was offered before (the first offer goes after ten
  // seconds); returns whether it offered
  const noticeInstalled = useCallback(
    async (again = false) => {
      const j = await client.run('about');
      if (j.state !== 'done') return false;
      const about = j.result as {paperboat: string; daemon: {version: string} | null};
      const needs = restartNeeds(about.paperboat, launcher, about.daemon?.version);
      if (!(needs.launcher || needs.daemon) || (!again && offered.current === about.paperboat)) return false;
      offerRestart({version: about.paperboat, needs});
      return true;
    },
    [client, launcher, offerRestart],
  );

  const install = useCallback(
    async (c: Check) => {
      const version = c.newest!.version;
      // a new toast: the one whose Update now was pressed is on its way out
      const id = (note.current = show({...toast('launcher.msg.updating', {version, step: 'Downloading'}), state: 'working'}));
      let said = '';
      const stop = client.subscribe(() => {
        const job = client.getState().jobs.findLast(x => x.line === INSTALL && x.state === 'running');
        const words = job?.output.map(progressWords).filter(Boolean).at(-1);
        if (words && words !== said) show({id, ...toast('launcher.msg.updating', {version, step: (said = words)}), state: 'working'});
      });
      const job = await client.run(INSTALL);
      stop();
      if (job.state === 'failed') {
        // a refused or dismissed password prompt changed nothing: a warning, not a failure
        if (job.extra?.cancelled) return void show({id, ...toast('launcher.msg.update-cancelled', {version: c.current})});
        return void show({id, ...toast('launcher.msg.update-failed', {error: job.error ?? ''}), ...cliHelp(job)});
      }
      const r = job.result as Installed;
      if (!r.installed) return void show({id, ...news(checkWords(r))});
      onAbout();
      // macOS replaced this app's own bundle (pb#116): restart now, asking first only when that ends running work
      const replaced = !!r.files?.some(f => f.endsWith('.dmg')),
        needs = restartNeeds(r.installed, launcher, r.daemon?.restarted ? null : r.daemon?.version);
      const a = {version: r.installed, needs: {...needs, launcher: needs.launcher || replaced}};
      offerRestart(a);
      if (replaced) restart(a);
    },
    [client, show, launcher, onAbout, offerRestart, restart],
  );

  // a CLI older than this Launcher (#544): said once per version of it, with the one key that installs (the same
  // `update --install` the updates use, from the check's newest)
  const behind = useRef('');
  const updateCli = useCallback(async () => {
    const job = await client.run('update --check');
    if (job.state === 'failed')
      return void show({...toast('launcher.msg.update-check-failed', {error: checkError(job.error)}), ...cliHelp(job)});
    const c = job.result as Check;
    if (checkOffer(c) && c.installable) void install(c);
    else
      show({
        ...news(checkWords(c)),
        actions: c.newest?.url ? [{label: 'Open the release', run: () => void window.open(c.newest!.url)}] : [],
      });
  }, [client, show, install]);
  useEffect(() => {
    if (!cli || behind.current === cli || !cliBehind(cli, launcher)) return;
    behind.current = cli;
    show({
      ...toast('launcher.msg.cli-older', {cli, launcher}),
      actions: [{label: 'Update the CLI', primary: true, run: () => void updateCli()}],
    });
  }, [cli, launcher, show, updateCli]);

  /** `manual`: Check for updates (always says); else "Check and ask" (says once of each version). Either offers an
   *  update only when the selected channel has one (channel.ts, the rule the app cards follow), with one key, as an
   *  app's card has: Update to <version>. It installs a release; on dev it opens main's newest commit on GitHub, as
   *  Paperboat has no nightly; a build from source opens the release's page. `again`: the toast to check in (an
   *  offer the channel changed under). */
  const checkPaperboat = useCallback(
    async (manual: boolean, again?: number) => {
      const id = manual ? (note.current = show({id: again, ...toast('launcher.msg.update-checking'), state: 'working'})) : undefined;
      if (again !== undefined) offerNote.current = undefined;
      const job = await client.run('update --check');
      if (job.state === 'failed') {
        if (!manual) return;
        show({id, ...toast('launcher.msg.update-check-failed', {error: checkError(job.error)}), ...cliHelp(job)});
        // a restart that waits needs no network: offered beside the failure, in a toast of its own (pb#687)
        note.current = undefined;
        return void (await noticeInstalled(true));
      }
      const c = job.result as Check,
        offer = checkOffer(c),
        words = checkWords(c, offer);
      onAbout(); // the release list is as GitHub last gave it: about names this version's page (#750)
      if (!offer) {
        // installed but not running (the terminal's update, dnf upgrade): the CLI on disk is newer than this Launcher,
        // so "up to date" with the new version beside a bar with the old one would be wrong: offer the restart again
        if (manual && (await noticeInstalled(true))) return; // it replaces the checking toast: note.current
        if (manual) show({id, ...news(words)});
        return void (manual || noticeInstalled());
      }
      if (!manual) {
        if (readStored(ASKED, isString) === offer.version) return;
        writeStored(ASKED, offer.version);
      }
      const url = offer.url ?? c.newest?.url ?? '';
      // the offered release's page on GitHub (#750); main's commit on dev has none, its Update key opens GitHub itself
      const notes = !offer.commit && c.newest?.version === offer.version ? releasePage(c.newest.url, PAPERBOAT_REPO) : null;
      note.current = offerNote.current = show({
        id,
        ...news(words),
        actions: [
          {
            label: updateLabel(offer),
            primary: true,
            run: () => (offer.commit || !c.installable ? void window.open(url) : void install(c)),
          },
          ...(notes ? [{label: 'Release notes', run: () => void window.open(notes, '_blank', 'noreferrer')}] : []),
        ],
      });
    },
    [client, show, install, noticeInstalled, onAbout],
  );
  // Check for updates asks GitHub for the apps' releases again too, so a card shows a release published since the last
  // ask at once (pb#599); "Check and ask" and a channel change in Settings leave the cards to their polls
  const check = useCallback(
    async (manual: boolean, again?: number) => {
      await checkPaperboat(manual, again);
      if (manual && again === undefined) await client.refresh({check: true});
    },
    [client, checkPaperboat],
  );

  // the channel changed in Settings: an offer still on screen is the old channel's, so it is checked again in place
  const was = useRef(channel);
  useEffect(() => {
    if (was.current === channel) return;
    const prev = was.current;
    was.current = channel;
    if (prev !== undefined && offerNote.current !== undefined && shown(offerNote.current)) void check(true, offerNote.current);
  }, [channel, check, shown]);

  // "Check and ask": shortly after start, then every six hours
  useEffect(() => {
    if (auto !== 'ask') return;
    const first = setTimeout(() => void check(false), 10_000),
      every = setInterval(() => void check(false), CHECK_EVERY_MS);
    return () => (clearTimeout(first), clearInterval(every));
  }, [auto, check]);
  // back to the window: was Paperboat installed meanwhile? (at most once a minute)
  useEffect(() => {
    let at = 0;
    const onFocus = () => Date.now() - at > 60_000 && ((at = Date.now()), void noticeInstalled());
    addEventListener('focus', onFocus);
    return () => removeEventListener('focus', onFocus);
  }, [noticeInstalled]);
  // "When none run": the restart waits for the last of what it would end
  useEffect(() => {
    if (waiting && !ends(waiting.needs).length) void restartNow(waiting);
  }, [waiting, instances, sessions, restartNow]);

  const dialog = ask && (
    <Dialog
      help={HELP.restart}
      title={`Restart for Paperboat ${ask.version}`}
      focus=".dialog-actions > :last-child" // Cancel: Enter ends nothing and changes nothing
      onClose={() => setAsk(null)}
      actions={
        <>
          <Key kind="danger" onClick={() => void restartNow(ask)}>
            Restart now
          </Key>
          <Key
            onClick={() => {
              setWaiting(ask);
              setAsk(null);
              note.current = show({
                id: note.current,
                ...toast('launcher.msg.restart-waiting', {version: ask.version, running: running(instances)}),
                state: 'working',
              });
            }}
          >
            When none run
          </Key>
          <Key shortcut="Esc" onClick={() => setAsk(null)}>
            Cancel
          </Key>
        </>
      }
    >
      <p>{ask.needs.daemon && 'paperboatd still runs the version before, and restarting it ends its runtimes. '}Restarting now ends:</p>
      <ul className="restart-ends">
        {ends(ask.needs).map(w => (
          <li key={w}>{w}</li>
        ))}
      </ul>
    </Dialog>
  );
  return {check, dialog};
}
