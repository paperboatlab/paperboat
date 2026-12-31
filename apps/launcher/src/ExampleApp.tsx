// An example can name the versions of its app it opens with (paperboat#1254). Opening it where that app isn't there, or
// is older, fails with what gets it (`needs_app`): asked here with one key, then the app is installed or updated and the
// example opens. Where that version of the app wants a newer Paperboat, Paperboat's update is offered first.

import {useEffect, useState} from 'react';
import {Dialog, Key} from '@paperboatlab/ui';
import type {App, Client, Job} from '@paperboat/client/browser';
import {useStore} from '@paperboat/client/react';
import type {Show} from './act.ts';
import {toast} from './docs.ts';
import {expectEvent, settle} from './notes.ts';

/** `example open --json`'s `needs_app`; `paperboat`: the version Paperboat has to be updated to first. */
export type NeedsApp = {
  app: string;
  label: string;
  needed: string;
  have: string;
  action: 'install' | 'update';
  example: string;
  paperboat?: string;
};

type Asked = {needs: NeedsApp; again: () => void; working?: number};
let ask: ((asked: Asked) => void) | undefined;

/** A job that failed for want of an example's app is asked about, and `again` opens the example once it is got. True
 *  when it was asked, so the caller says nothing of the failure; `working`, a toast for the job, goes. */
export function askForApp(job: Job, again: () => void, working?: number): boolean {
  const needs = job.state === 'failed' ? (job.extra?.needs_app as NeedsApp | undefined) : undefined;
  if (needs) ask?.({needs, again, working});
  return !!needs;
}

export function ExampleApp({
  client,
  show,
  dismiss,
  updatePaperboat,
}: {
  client: Client;
  show: Show;
  dismiss: (id: number) => void;
  /** updates this computer's Paperboat; none where the example is a remote hub's */
  updatePaperboat?: (needed: string) => void;
}) {
  const [asked, setAsked] = useState<Asked | null>(null);
  const apps = useStore(client, s => s.apps);
  useEffect(() => {
    ask = a => {
      if (a.working !== undefined) dismiss(a.working);
      setAsked(a);
    };
    return () => void (ask = undefined);
  }, [dismiss]);
  if (!asked) return null;
  const {needs, again} = asked;
  const install = needs.action === 'install';
  const wanted = [needs.label, needs.needed].filter(Boolean).join(' ');
  if (needs.paperboat) {
    const newer = needs.paperboat;
    return (
      <Dialog
        type="question"
        title="Update Paperboat first"
        onClose={() => setAsked(null)}
        actions={
          <>
            <Key shortcut="Esc" onClick={() => setAsked(null)}>
              {updatePaperboat ? 'Cancel' : 'Close'}
            </Key>
            {updatePaperboat && (
              <Key
                kind="primary"
                onClick={() => {
                  setAsked(null);
                  updatePaperboat(newer);
                }}
              >
                Update Paperboat
              </Key>
            )}
          </>
        }
      >
        <p>
          {needs.example} opens with {wanted}, which needs Paperboat {newer}.
        </p>
        {!updatePaperboat && <p>Update Paperboat on the hub’s server.</p>}
      </Dialog>
    );
  }
  // what the update would switch off is part of what is decided (`app list`'s `leaves`)
  const leaves = install ? undefined : apps.find((a: App) => a.name === needs.app)?.leaves?.words;
  const get = async () => {
    const line = `app ${needs.action} ${needs.app}`,
      title = `${install ? 'Installing' : 'Updating'} ${needs.label}`;
    const id = show({...toast('launcher.msg.command-running', {title, line}), state: 'working'});
    expectEvent(id, line);
    const job = await client.run(line, {text: true});
    settle(id, job, show, title);
    if (job.state === 'done') again();
  };
  return (
    <Dialog
      type="question"
      title={`${install ? 'Install' : 'Update'} ${needs.label}?`}
      onClose={() => setAsked(null)}
      actions={
        <>
          <Key shortcut="Esc" onClick={() => setAsked(null)}>
            Cancel
          </Key>
          <Key
            kind="primary"
            onClick={() => {
              setAsked(null);
              void get();
            }}
          >
            {install ? 'Install and open' : 'Update and open'}
          </Key>
        </>
      }
    >
      <p>
        {needs.example} opens with {wanted}
        {install ? ', which you don’t have.' : `; you have ${needs.have}.`}
      </p>
      {leaves?.split('\n').map(line => (
        <p key={line}>{line}</p>
      ))}
    </Dialog>
  );
}
