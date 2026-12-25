// The apps whose server does not know what each person may do: what they were started with holds for everybody at once.
// So they have the right to run code only while everybody in People may run it, and are started again when that changes.
// Nothing reaches such an app while it starts, or while it has the right and somebody without it is in.

export type AppName = 'malachite' | 'simplicial' | 'julix' | 'articula';
export type Older = {
  name: AppName;
  /** It was started with the right to run code. */
  execute: boolean;
  /** Stops it and starts it again, with the right or without. */
  restart: (execute: boolean) => Promise<void>;
};

const label = (name: AppName) => name[0].toUpperCase() + name.slice(1);

/**
 * `wanted`: whether everybody may run code. `cut` ends what is open to an app before it is stopped; `back` is told when it
 * runs again. `shared`: the share gives the right at all, so that there is something to say when it is held back.
 */
export function olderApps(
  apps: Older[],
  {shared, wanted, cut, back}: {shared: boolean; wanted: () => boolean; cut: (name: AppName) => void; back: (name: AppName) => void},
) {
  const all = new Map(apps.map(app => [app.name, {app, execute: app.execute, starting: false}]));
  const withheld = (name: AppName) =>
    console.error(
      `paperboat share: ${label(name)} doesn't know who may run code, so nobody runs code in it while somebody who may only edit is in the hub. Update ${label(name)}.`,
    );
  if (shared) for (const one of all.values()) if (!one.execute) withheld(one.app.name);
  function settle() {
    for (const one of all.values()) {
      const want = wanted();
      if (one.starting || one.execute === want) continue;
      one.starting = true;
      const {name} = one.app;
      cut(name);
      if (!want) withheld(name);
      // one that does not come back stays closed
      Promise.resolve()
        .then(() => one.app.restart(want))
        .then(
          () => {
            one.execute = want;
            one.starting = false;
            back(name);
            settle();
          },
          error => console.error(`paperboat share: ${label(name)} did not start again:`, (error as Error).message),
        );
    }
  }
  return {
    settle,
    /** Whether requests may go to the app now. */
    open(name: AppName) {
      const one = all.get(name);
      return !one || (!one.starting && (!one.execute || wanted()));
    },
  };
}
