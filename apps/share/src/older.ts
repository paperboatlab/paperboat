// The apps whose server does not know what each person may do: what they were started with holds for everybody at once.
// So they have the right to run code only while everybody in People may run it, and are started again when that changes.
// Nothing reaches such an app while it starts, or while it has the right and somebody without it is in; a request waits
// for one that starts. The right goes at once. It comes back once nobody without it has been in People for ten minutes:
// who joins and leaves again and again would otherwise keep the app starting, for the host too. One that does not start
// is tried again for as long as the hub is shared.
import {say} from './say.ts';

export type AppName = 'malachite' | 'simplicial' | 'julix' | 'articula';
export type Older = {
  name: AppName;
  /** It was started with the right to run code. */
  execute: boolean;
  /** Stops it and starts it again, with the right or without. Rejects when it does not come back. */
  restart: (execute: boolean) => Promise<void>;
};
type Kept = {
  app: Older;
  execute: boolean;
  starting: boolean;
  /** The requests that wait for it. */
  waiting: Set<(open: boolean) => void>;
  retry?: NodeJS.Timeout;
};

const label = (name: AppName) => name[0].toUpperCase() + name.slice(1);
/** For how long nobody without the right has to have been in People before the apps get it again. */
const CALM = 10 * 60_000;
/** How long after a start that failed the next one is made, and after each further one. */
const RETRY = {first: 5000, later: 30_000};

/**
 * `wanted`: whether everybody in People may run code now. `cut` ends what is open to an app before it is stopped; `back` is
 * told when it runs again. `shared`: the share gives the right at all, so that there is something to say when it is held
 * back.
 */
export function olderApps(
  apps: Older[],
  {shared, wanted, cut, back}: {shared: boolean; wanted: () => boolean; cut: (name: AppName) => void; back: (name: AppName) => void},
) {
  const all = new Map<AppName, Kept>(
    apps.map(app => [app.name, {app, execute: app.execute, starting: false, waiting: new Set<(open: boolean) => void>()}]),
  );
  const withheld = (name: AppName) =>
    say.error(
      `paperboat share: ${label(name)} doesn't know who may run code, so nobody runs code in it while somebody who may only edit is in the hub, or was in the last ten minutes. Update ${label(name)}.`,
    );
  if (shared) for (const one of all.values()) if (!one.execute) withheld(one.app.name);
  // somebody without the right is in People, or was in the last ten minutes; and since when nobody is
  let held = !wanted(),
    since: number | undefined;
  let over = false;
  /** Whether the apps are to have the right now. */
  function may() {
    if (!wanted()) {
      held = true;
      since = undefined;
    } else if (held) held = Date.now() - (since ??= Date.now()) < CALM;
    return !held;
  }
  /** Whether requests may go to the app now. */
  function open(name: AppName) {
    const one = all.get(name);
    return !one || (!one.starting && (!one.execute || may()));
  }
  function settle() {
    const want = may();
    for (const one of all.values()) if (!over && !one.starting && one.execute !== want) void start(one);
  }
  /** Stops an app and starts it with what holds by then, until it runs. */
  async function start(one: Kept) {
    const {name} = one.app;
    one.starting = true;
    cut(name);
    if (!may()) withheld(name);
    for (let failed = false; ; failed = true) {
      const execute = may();
      try {
        await one.app.restart(execute);
        one.execute = execute;
        if (failed && !over) say.error(`paperboat share: ${label(name)} runs again.`);
        break;
      } catch (error) {
        if (over) return;
        if (!failed)
          say.error(
            `paperboat share: ${label(name)} did not start again: ${(error as Error).message}. It is tried again while the hub is shared.`,
          );
        await new Promise<void>(again => (one.retry = setTimeout(again, failed ? RETRY.later : RETRY.first)));
      }
    }
    if (over) return;
    one.starting = false;
    back(name);
    settle();
    if (open(name)) for (const done of [...one.waiting]) done(true);
  }
  return {
    settle,
    open,
    /** True once requests may go to the app; false when that takes longer than `ms`, or the hub is no longer shared. */
    ready(name: AppName, ms: number) {
      settle();
      const one = all.get(name);
      if (!one || open(name)) return Promise.resolve(true);
      if (over) return Promise.resolve(false);
      return new Promise<boolean>(resolve => {
        const done = (is: boolean) => {
          clearTimeout(late);
          one.waiting.delete(done);
          resolve(is);
        };
        const late = setTimeout(done, ms, false);
        one.waiting.add(done);
      });
    },
    /** The hub is no longer shared. */
    stop() {
      over = true;
      for (const one of all.values()) {
        clearTimeout(one.retry);
        for (const done of [...one.waiting]) done(false);
      }
    },
  };
}
