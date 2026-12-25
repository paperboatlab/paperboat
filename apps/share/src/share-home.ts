// A share's own folder in Paperboat's cache. The apps of a shared hub keep what is the share's alone there, apart from the
// host's own, and their runs with the results service, in spools named after it (docs/pbr/api.md 2.3): a guest saves only
// from those, and the number of runs kept is counted in them. It is named after the gateway's process, so the next share
// removes what a crash left.
import {readdirSync, rmSync} from 'node:fs';
import {mkdir, mkdtemp, readdir} from 'node:fs/promises';
import {basename, dirname, join} from 'node:path';

function running(pid: number) {
  try {
    process.kill(pid, 0);
    return true;
  } catch (error) {
    return (error as NodeJS.ErrnoException).code !== 'ESRCH';
  }
}

/** The share's folder, and the runs of each app that are in a spool of its name. */
export function removeShareHome(shareHome: string) {
  const spools = join(dirname(dirname(shareHome)), 'pbr', 'spool');
  let kept: string[] = [];
  try {
    kept = readdirSync(spools);
  } catch {} // no app has kept a run yet
  for (const spool of kept)
    if (spool.endsWith('-' + basename(shareHome).toLowerCase()))
      rmSync(join(spools, spool), {recursive: true, force: true});
  rmSync(shareHome, {recursive: true, force: true});
}

export async function makeShareHome(paperboatHome: string) {
  const shares = join(paperboatHome, 'cache', 'shares');
  await mkdir(shares, {recursive: true});
  for (const name of await readdir(shares)) {
    const pid = Number(/^(\d+)-/.exec(name)?.[1]);
    if (pid && !running(pid)) removeShareHome(join(shares, name));
  }
  return mkdtemp(join(shares, process.pid + '-'));
}
