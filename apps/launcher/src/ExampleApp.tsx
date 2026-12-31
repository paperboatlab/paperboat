// An example can name the versions of its app it opens with (paperboat#1254). Opening it where that app isn't there, or
// is older, fails with what gets it (`needs_app`): asked here with one key, by the kit's AppOffer, then the app is
// installed or updated and the example opens. Where that version of the app wants a newer Paperboat, Paperboat's update
// is offered first.

import {useEffect, useState} from 'react';
import {appOffer, AppOffer, type NeedsApp} from '@paperboatlab/ui';
import type {App, Client, Job} from '@paperboat/client/browser';
import {useStore} from '@paperboat/client/react';
import type {Show} from './act.ts';
import {toast} from './docs.ts';
import {expectEvent, settle} from './notes.ts';

type Asked = {needs: NeedsApp; again: () => void; working?: number};
let ask: ((asked: Asked) => void) | undefined;

/** A job that failed for want of an example's app is asked about, and `again` opens the example once it is got. True
 *  when it was asked, so the caller says nothing of the failure; `working`, a toast for the job, goes. */
export function askForApp(job: Job, again: () => void, working?: number): boolean {
  const needs = job.state === 'failed' ? appOffer(job.extra) : undefined;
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
    <AppOffer
      needs={needs}
      leaves={leaves}
      paperboatKey={updatePaperboat ? 'Update Paperboat' : undefined}
      onOk={() => {
        setAsked(null);
        if (needs.paperboat) updatePaperboat?.(needs.paperboat);
        else void get();
      }}
      onClose={() => setAsked(null)}
    />
  );
}
