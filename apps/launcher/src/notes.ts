// Package changes in the bell (pb#258): paperboatd's packages.changed and packages.failed, from anywhere, as toasts the
// bar's Notifications keep. A change the Launcher started shows one toast: the working one its key opened turns into
// the event's words when the event comes back (from = launcher), a refusal included. A refusal says the resolver's
// words, and its Details open the whole of what the CLI said.

import {
  packageNote,
  refusalReason,
  type Job,
  type PackagesChanged,
  type PackagesFailed,
  type RuntimeEvent,
} from '@paperboat/client/browser';
import type {Show} from './act.ts';
import {cliHelp, toast} from './docs.ts';

/** How a job words its own end, in place of the event's words (Make: "mytools 0.1.0 made"): the event's note, or
 *  the job's own words when no event came; `failed` when it was refused, `version` what the event says it added or removed. */
export type Word = (end: {title: string; detail: string; failed: boolean; why: string; version?: string}) => Parameters<Show>[0];
type Wait = {id: number; line: string; word?: Word};
const pending: Wait[] = []; // working toasts waiting for their event, oldest first

/** A runtime's package added or removed from its Packages tab, in one toast: "DataFrames added", its version under it. */
export const runtimePackage =
  (op: 'add' | 'remove', title: string): Word =>
  end =>
    end.failed
      ? {
          ...toast('launcher.msg.command-failed', {title, error: end.detail}),
          actions: end.why ? detailsAction({title, text: end.why}) : undefined,
        }
      : end.version
        ? toast('launcher.msg.command-done', {title: end.title, said: end.version})
        : toast('launcher.msg.command-done', {title: `${title.replace(/^\w+ /, '')} ${op === 'add' ? 'added' : 'removed'}`, said: 'done'});

/** `line`: the command the toast works for, which a refusal finds it by. */
export const expectEvent = (id: number, line: string, word?: Word) => void pending.push({id, line, word});

/** The toast an event of the Launcher's ends: the oldest, as one command changes packages at a time. A refusal's is the
 *  last whose command names its package: one refused because another is running comes back before that one's end. */
function takeWait(e: RuntimeEvent): Wait | undefined {
  const at = e.event === 'packages.failed' ? pending.findLastIndex(w => w.line.includes((e as PackagesFailed).package)) : 0;
  return pending.splice(Math.max(at, 0), 1)[0];
}

/** Forget a command whose kit-owned result toast already settled before its package event arrived. */
export const forgetEvent = (id: number) => {
  const index = pending.findIndex(w => w.id === id);
  if (index >= 0) pending.splice(index, 1);
};

/** The whole of a refusal, for its Details: the App shows it in a dialog. */
export type Details = {title: string; text: string};
let openDetails: (d: Details) => void = () => {};
export const onDetails = (f: (d: Details) => void) => {
  openDetails = f;
  return () => void (openDetails = () => {});
};
export const detailsAction = (d: Details) => [{label: 'Details', run: () => openDetails(d)}];

/** The job ended: it waits a moment for its event, whose words say how it ended (a refusal too); a job with no event
 *  (refused before it changed anything to tell) says its own. */
export function settle(id: number, job: Job, show: Show, title: string) {
  const at = () => pending.findIndex(w => w.id === id);
  setTimeout(() => {
    if (at() < 0) return;
    const [{word}] = pending.splice(at(), 1);
    if (word) {
      const why = job.state === 'failed' ? (job.error ?? '') : '';
      return void show({
        ...word({title, detail: why ? refusalReason(why) || 'failed' : String(job.result ?? '').trim(), failed: !!why, why}),
        ...cliHelp(job),
        id,
      });
    }
    if (job.state === 'failed') {
      const why = job.error ?? '';
      show({
        id,
        ...toast('launcher.msg.command-failed', {title, error: refusalReason(why) || 'failed'}),
        ...cliHelp(job),
        actions: why ? detailsAction({title, text: why}) : undefined,
      });
    } else show({id, ...toast('launcher.msg.command-done', {title, said: String(job.result ?? '').trim() || 'done'})});
  }, 3000);
}

/** One packages event as a toast; nothing when it isn't one. */
export function noteEvent(e: RuntimeEvent, show: Show, label?: (app: string) => string | undefined) {
  const note = packageNote(e, label);
  if (!note) return;
  const wait = e.from === 'launcher' ? takeWait(e) : undefined,
    id = wait?.id;
  if (wait?.word) {
    const changed = e.event === 'packages.changed' ? (e as PackagesChanged) : undefined;
    const version = (changed?.added[0] ?? changed?.removed[0])?.version;
    return void show({
      ...wait.word({title: note.title, detail: note.detail ?? '', failed: !!note.failed, why: note.why ?? '', version}),
      id,
    });
  }
  show({
    id,
    ...toast(note.failed ? 'launcher.msg.packages-refused' : 'launcher.msg.packages-changed', {title: note.title, detail: note.detail}),
    actions: note.why ? detailsAction({title: note.title, text: note.why}) : undefined,
  });
}
