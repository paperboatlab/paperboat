// Running a command from a key: the job, a toast while it works, the CLI's words when it is done.
import type {Client, Job} from '@paperboat/client/browser';
import type {Toast} from '@paperboatlab/ui';
import {cliHelp, toast} from './docs.ts';

export type Show = (t: Omit<Toast, 'id'> & {id?: number}) => number;
/** `onDone`: the command answered; the promise waits for the lists read after it too (client.run). */
export type Act = (line: string, title: string, opts?: {quiet?: boolean; onDone?: () => void}) => Promise<Job>;

const PAST: Record<string, string> = {
  Installing: 'Installed',
  Updating: 'Updated',
  Removing: 'Removed',
  Stopping: 'Stopped',
  Restarting: 'Restarted',
  Downloading: 'Downloaded',
  Adding: 'Added',
  Interrupting: 'Interrupted',
  Saving: 'Saved',
  Packing: 'Packed',
  Checking: 'Checked',
  Building: 'Built',
  Running: 'Ran',
};

/** A key's title when its command is done: "Updating Julix" said while it works, "Updated Julix" after (it was still
 *  "Updating …" on the toast that said it was done). A title that doesn't start with a known verb stays as it is. */
export const doneTitle = (title: string) => title.replace(/^[A-Z][a-z]+/, w => PAST[w] ?? w);

export function makeAct(client: Client, show: Show): Act {
  return async (line, title, opts = {}) => {
    const id = opts.quiet ? undefined : show({...toast('launcher.msg.command-running', {title, line}), state: 'working'});
    const job = await client.run(line, {text: true, onDone: opts.onDone});
    const said = String(job.result ?? '').trim();
    if (job.state === 'failed') show({id, ...toast('launcher.msg.command-failed', {title, error: job.error ?? ''}), ...cliHelp(job)});
    else if (!opts.quiet) show({id, ...toast('launcher.msg.command-done', {title: doneTitle(title), said: said || 'done'})});
    return job;
  };
}
