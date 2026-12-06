// Package changes in the bell (pb#258): paperboatd's packages.changed and packages.failed, from anywhere, as toasts the
// bar's Notifications keep. A change the Launcher started shows one toast: the working one its key opened turns into
// the event's words when the event comes back (from = launcher); a refusal it started is said by the job's own failure.

import {packageNote, type Job, type RuntimeEvent} from '@paperboat/client/browser';
import type {Show} from './act.ts';

const pending: number[] = [];  // working toasts waiting for their event, oldest first

export const expectEvent = (id: number) => void pending.push(id);

/** The job ended: a failure says why at once; a success waits a moment for its event, then says the CLI's words. */
export function settle(id: number, job: Job, show: Show, title: string) {
  const mine = () => pending.indexOf(id) >= 0 && (pending.splice(pending.indexOf(id), 1), true);
  if (job.state === 'failed') {
    if (mine()) show({id, title: `${title}: failed`, detail: job.error, state: 'failed'});
    return;
  }
  setTimeout(() => void (mine() && show({id, title, detail: String(job.result ?? '').trim() || 'done', state: 'done'})), 3000);
}

/** One packages event as a toast; null when it isn't one, or is the Launcher's own refusal (its job says it). */
export function noteEvent(e: RuntimeEvent, show: Show) {
  const note = packageNote(e);
  if (!note) return;
  const own = e.from === 'launcher';
  if (own && note.failed) return;
  const id = own ? pending.shift() : undefined;
  show({id, title: note.title, detail: note.detail, state: note.failed ? 'failed' : 'done'});
}
