// Package changes in the bell (pb#258): paperboatd's packages.changed and packages.failed, from anywhere, as toasts the
// bar's Notifications keep. A change the Launcher started shows one toast: the working one its key opened turns into
// the event's words when the event comes back (from = launcher), a refusal included. A refusal says the resolver's
// words, and its Details open the whole of what the CLI said.

import {packageNote, refusalReason, type Job, type RuntimeEvent} from '@paperboat/client/browser';
import type {Show} from './act.ts';

const pending: number[] = [];  // working toasts waiting for their event, oldest first

export const expectEvent = (id: number) => void pending.push(id);

/** The whole of a refusal, for its Details: the App shows it in a dialog. */
export type Details = {title: string; text: string};
let openDetails: (d: Details) => void = () => {};
export const onDetails = (f: (d: Details) => void) => {
  openDetails = f;
  return () => void (openDetails = () => {});
};
const detailsAction = (d: Details) => [{label: 'Details', run: () => openDetails(d)}];

/** The job ended: it waits a moment for its event, whose words say how it ended (a refusal too); a job with no event
 *  (refused before it changed anything to tell) says its own. */
export function settle(id: number, job: Job, show: Show, title: string) {
  const mine = () => pending.indexOf(id) >= 0 && (pending.splice(pending.indexOf(id), 1), true);
  setTimeout(() => {
    if (!mine()) return;
    if (job.state === 'failed') {
      const why = job.error ?? '';
      show({id, title: `${title}: failed`, detail: refusalReason(why) || 'failed', state: 'failed', actions: why ? detailsAction({title, text: why}) : undefined});
    } else show({id, title, detail: String(job.result ?? '').trim() || 'done', state: 'done'});
  }, 3000);
}

/** One packages event as a toast; nothing when it isn't one. */
export function noteEvent(e: RuntimeEvent, show: Show, label?: (app: string) => string | undefined) {
  const note = packageNote(e, label);
  if (!note) return;
  const id = e.from === 'launcher' ? pending.shift() : undefined;
  show({id, title: note.title, detail: note.detail, state: note.failed ? 'failed' : 'done',
    actions: note.why ? detailsAction({title: note.title, text: note.why}) : undefined});
}
