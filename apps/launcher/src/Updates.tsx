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
  checkError,
  checkOffer,
  checkWords,
  cliBehind,
  endsWords,
  lateWords,
  lookDue,
  progressWords,
  restartNeeds,
  running,
  type AutoUpdate,
  type Check,
  type Installed,
  type Needs,
  updateLabel,
} from './update.ts';
import {HELP, jobFailed, news, toast} from './docs.ts';
import type {Looked, Seen} from './versionState.ts';
import {PAPERBOAT_REPO, releasePage} from './releasePage.ts';

const INSTALL = 'update --install --yes';
const ASKED = 'paperboat.launcher.updates.later'; // the version "Check and ask" offered: it doesn't ask again
const isString = (v: unknown): v is string => typeof v === 'string';
const SEEN = 'paperboat.launcher.updates.seen'; // the last answer: what was last seen, when a check fails after a restart
const isSeen = (v: unknown): v is Seen => {
  const s = v as Seen | null;
  return typeof s?.at === 'number' && typeof s.check?.channel === 'string' && typeof s.check.current === 'string';
};
/** Who asked for a check: somebody (Check for updates: it says what it finds), "Check and ask", or nobody (only the top
 *  bar's button shows what it found: no toast, nothing asked or installed). */
export type Mode = 'asked' | 'ask' | 'quiet';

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
  off,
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
  /** nothing of Paperboat's own to update: a shared hub's page in a browser. Nothing is checked. */
  off?: boolean;
}) {
  const {instances, sessions} = useStore(client, s => s);
  const note = useRef<number | undefined>(undefined);
  const offered = useRef(''); // the version whose restart was offered, so focus doesn't offer it again
  const offerNote = useRef<number | undefined>(undefined); // the toast offering an update, its key bound to one channel's offer
  const [ask, setAsk] = useState<Ask | null>(null);
  const [waiting, setWaiting] = useState<Ask | null>(null);

  // what the checks found, for the top bar's button (versionState.ts)
  const [looked, setLooked] = useState<Looked>(() => ({asked: 0, failed: '', seen: readStored(SEEN, isSeen) ?? null, fresh: false}));
  const known = useRef({cli, channel});
  known.current = {cli, channel};
  const checks = useRef({begun: 0, heard: 0, tried: 0, answered: 0});

  // `update --check`, its answer or why it failed kept for the button. `asked`: somebody asked, so the button turns
  const look = useCallback(
    async (asked = false) => {
      const n = ++checks.current.begun,
        turns = asked ? 1 : 0;
      if (asked) setLooked(l => ({...l, asked: l.asked + 1}));
      checks.current.tried = Date.now();
      const job = await client.run('update --check');
      const late = n < checks.current.heard; // a check begun later has answered: this one is the older word
      if (!late) checks.current.heard = n;
      let found: Partial<Looked>;
      if (job.state === 'failed') {
        const stale = job.extra?.stale as Parameters<typeof lateWords>[0];
        found = {failed: lateWords(stale) || checkError(job.error)};
      } else {
        const c = job.result as Check,
          seen = {at: (checks.current.answered = Date.now()), check: c};
        if (!late) writeStored(SEEN, seen);
        found = {failed: '', seen, fresh: true};
        // read about again, once it has been read: it names this version's release page from the list just read (#750),
        // and a version or channel changed outside the Launcher (a terminal)
        if (known.current.cli) onAbout();
      }
      setLooked(l => ({...l, ...(late ? {} : found), asked: l.asked - turns}));
      return job;
    },
    [client, onAbout],
  );

  // what the restart ends: paperboatd's running instances, and the apps' windows when the Launcher restarts
  const ends = (needs: Needs) => {
    const {instances, sessions} = client.getState();
    return [
      // `daemon stop` ends the Launcher's runs too; a restart of the Launcher alone leaves them
      ...(needs.daemon ? [...endsWords(instances, sessions), ...sessions.filter(s => s.run).map(s => `the run of ${s.run}`)] : []),
      // an app on its Start page has no folder
      ...(needs.launcher ? sessions.filter(s => !s.run).map(s => `the ${s.app} window${s.project ? ` on ${s.project}` : ''}`) : []),
    ];
  };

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
      // installed meanwhile: the bar's button says a restart waits
      if (known.current.cli && about.paperboat !== known.current.cli) onAbout();
      const needs = restartNeeds(about.paperboat, launcher, about.daemon?.version);
      if (!(needs.launcher || needs.daemon) || (!again && offered.current === about.paperboat)) return false;
      offerRestart({version: about.paperboat, needs});
      return true;
    },
    [client, launcher, offerRestart, onAbout],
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
        return void show({id, ...jobFailed('launcher.msg.update-failed', job)});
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
    const job = await look();
    if (job.state === 'failed')
      return void show({...jobFailed('launcher.msg.update-check-failed', {...job, error: checkError(job.error)})});
    const c = job.result as Check;
    if (checkOffer(c) && c.installable) void install(c);
    else
      show({
        ...news(checkWords(c)),
        actions: c.newest?.url ? [{label: 'Open the release', run: () => void window.open(c.newest!.url)}] : [],
      });
  }, [look, show, install]);
  useEffect(() => {
    if (!cli || behind.current === cli || !cliBehind(cli, launcher)) return;
    behind.current = cli;
    show({
      ...toast('launcher.msg.cli-older', {cli, launcher}),
      actions: [{label: 'Update the CLI', primary: true, run: () => void updateCli()}],
    });
  }, [cli, launcher, show, updateCli]);

  /** `asked`: Check for updates (always says); `ask`: "Check and ask" (says once of each version); `quiet`: says
   *  nothing, the button shows what was found. The first two offer an
   *  update only when the selected channel has one (channel.ts, the rule the app cards follow), with one key, as an
   *  app's card has: Update to <version>. It installs a release; on dev it opens main's newest commit on GitHub, as
   *  Paperboat has no nightly; a build from source opens the release's page. `again`: the toast to check in (an
   *  offer the channel changed under). */
  const checkPaperboat = useCallback(
    async (mode: Mode, again?: number) => {
      const manual = mode === 'asked';
      const id = manual ? (note.current = show({id: again, ...toast('launcher.msg.update-checking'), state: 'working'})) : undefined;
      if (again !== undefined) offerNote.current = undefined;
      const job = await look(manual);
      if (mode === 'quiet') return;
      if (job.state === 'failed') {
        if (!manual) return;
        show({id, ...jobFailed('launcher.msg.update-check-failed', {...job, error: checkError(job.error)})});
        // a restart that waits needs no network: offered beside the failure, in a toast of its own (pb#687)
        note.current = undefined;
        return void (await noticeInstalled(true));
      }
      const c = job.result as Check,
        offer = checkOffer(c),
        words = checkWords(c, offer);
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
    [look, show, install, noticeInstalled],
  );
  // Check for updates asks GitHub for the apps' releases again too, so a card shows a release published since the last
  // ask at once (pb#599); "Check and ask" and a channel change in Settings leave the cards to their polls
  const check = useCallback(
    async (mode: Mode, again?: number) => {
      await checkPaperboat(mode, again);
      if (mode === 'asked' && again === undefined) await client.refresh({check: true});
    },
    [client, checkPaperboat],
  );

  // the channel changed in Settings: the button is checked again; an offer still on screen is the old channel's, so
  // that check is said in its place
  const was = useRef(channel);
  useEffect(() => {
    if (was.current === channel) return;
    const prev = was.current;
    was.current = channel;
    if (prev === undefined) return;
    if (offerNote.current !== undefined && shown(offerNote.current)) void check('asked', offerNote.current);
    else void check('quiet');
  }, [channel, check, shown]);

  // shortly after start, then when the window is brought to the front and when the last answer is six hours old, which is
  // asked every minute (lookDue): for the button, and with "Check and ask" the offer too, in one check
  useEffect(() => {
    if (off) return;
    const tick = () => void check(auto === 'ask' ? 'ask' : 'quiet');
    const when = (front: boolean) => () => void (lookDue(Date.now(), checks.current, front) && tick());
    const front = when(true),
      first = setTimeout(tick, 10_000),
      minute = setInterval(when(false), 60_000);
    addEventListener('focus', front);
    return () => (clearTimeout(first), clearInterval(minute), removeEventListener('focus', front));
  }, [auto, check, off]);
  // back to the window: was Paperboat installed meanwhile? (at most once a minute)
  useEffect(() => {
    if (off) return;
    let at = 0;
    const onFocus = () => Date.now() - at > 60_000 && ((at = Date.now()), void noticeInstalled());
    addEventListener('focus', onFocus);
    return () => removeEventListener('focus', onFocus);
  }, [noticeInstalled, off]);
  // "When none run": the restart waits for the last of what it would end
  useEffect(() => {
    if (waiting && !ends(waiting.needs).length) void restartNow(waiting);
  }, [waiting, instances, sessions, restartNow]);

  const dialog = ask && (
    <Dialog
      type="question"
      help={HELP.restart}
      title={`Restart for Paperboat ${ask.version}`}
      onClose={() => setAsk(null)}
      actions={
        <>
          <Key shortcut="Esc" onClick={() => setAsk(null)}>
            Cancel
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
          <Key kind="danger" onClick={() => void restartNow(ask)}>
            Restart now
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
  // the key that updates Paperboat while the last check offers a release, for a card that waits for one (`waits`): the
  // toast's Update key, without the toast first
  const seen = off ? null : looked.seen;
  const next = seen ? checkOffer(seen.check) : null;
  const paperboat =
    seen && next && !next.commit
      ? {
          version: next.version,
          run: () => void (seen.check.installable ? install(seen.check) : window.open(next.url ?? seen.check.newest?.url ?? '')),
        }
      : null;
  return {check, dialog, looked, paperboat};
}
